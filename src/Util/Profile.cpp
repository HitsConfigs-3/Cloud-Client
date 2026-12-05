#include "Util/Profile.h"
#include "Util/I18n.h"

#include <windows.h>
#include <wincrypt.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#include "Util/Http.h"
#include "Util/Json.h"

#pragma comment(lib, "crypt32.lib")

namespace Profile {
namespace {

Data g_data;
State g_state = State::None;
bool g_init = false;
std::mutex g_mtx;

// --- Gate (acceso) ---------------------------------------------------------
// La web responde las dos cosas a la vez (identidad + acceso) en un solo POST
// /api/launcher/verify. Aquí se guarda lo último que dijo.
Gate g_gate = Gate::Unknown;
bool g_gateRelogin = false;          // el "Denied" fue por TOKEN, no por el rol
std::atomic<bool> g_verifyInFlight{false};
std::string g_gateWhy;

long long NowUnix() {
  FILETIME ft{};
  GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER u;
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  return (long long)((u.QuadPart / 10000000ull) - 11644473600ull);   // 1601 -> 1970
}

std::string LocalAppDataDir() {
  wchar_t buf[MAX_PATH * 2] = L"";
  const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, (DWORD)(MAX_PATH * 2));
  if (!n || n >= MAX_PATH * 2) return std::string();
  return Http::Narrow(buf);
}

std::string JoinPath(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  std::string out = a;
  if (out.back() != '\\' && out.back() != '/') out += '\\';
  out += b;
  return out;
}

// Al rebrandear, la sesion DPAPI vivia en %LOCALAPPDATA%\HitsClient. Se copia
// una sola vez a %LOCALAPPDATA%\CloudClient para no forzar un re-login.
void MigrateLegacySession(const std::string& base, const char* name,
                          const std::string& path) {
  std::error_code ec;
  if (std::filesystem::exists(path, ec)) return;
  const std::string legacy = JoinPath(JoinPath(base, "HitsClient"), name);
  if (!std::filesystem::exists(legacy, ec)) return;
  std::filesystem::create_directories(JoinPath(base, "CloudClient"), ec);
  std::filesystem::copy_file(legacy, path,
                             std::filesystem::copy_options::overwrite_existing, ec);
}

bool ReadFileBytes(const std::string& path, std::string* out) {
  std::ifstream f(Http::Widen(path), std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  *out = ss.str();
  return !out->empty();
}

bool WriteFileBytes(const std::string& path, const std::string& bytes) {
  // Crea la carpeta si falta.
  const size_t slash = path.find_last_of("\\/");
  if (slash != std::string::npos) {
    const std::string dir = path.substr(0, slash);
    CreateDirectoryW(Http::Widen(dir).c_str(), nullptr);
  }
  std::ofstream f(Http::Widen(path), std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write(bytes.data(), (std::streamsize)bytes.size());
  return (bool)f;
}

// --- DPAPI: el mismo usuario/maquina descifra; otro no ---------------------
bool DpapiProtect(const std::string& plain, std::string* out) {
  DATA_BLOB in{ (DWORD)plain.size(), (BYTE*)plain.data() };
  DATA_BLOB enc{};
  if (!CryptProtectData(&in, L"Cloud Client", nullptr, nullptr, nullptr, 0, &enc)) return false;
  out->assign((const char*)enc.pbData, enc.cbData);
  LocalFree(enc.pbData);
  return true;
}

bool DpapiUnprotect(const std::string& enc, std::string* out) {
  if (enc.size() < 8) return false;
  DATA_BLOB in{ (DWORD)enc.size(), (BYTE*)enc.data() };
  DATA_BLOB dec{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &dec)) return false;
  out->assign((const char*)dec.pbData, dec.cbData);
  LocalFree(dec.pbData);
  return true;
}

// Rellena lo que traiga un JSON con nuestras claves (el archivo de sesion o la
// respuesta de /api/launcher/verify).
bool ApplyJson(const std::string& json) {
  bool any = false;
  std::string v;

  // El token de la web. En el disco v2 llega como "launcherToken". Un
  // session.dat v1 traia "token" (era el access_token de Discord): se IGNORA a
  // proposito, porque ese token no vale en la puerta nueva y no queremos
  // arrastrarlo al servidor.
  if (Json::StrAny(json, { "launcherToken" }, &v) && !v.empty()) {
    g_data.launcherToken = v;
    any = true;
  }

  // El objeto `user` manda si existe (respuesta de la API).
  std::string_view scope(json);
  const std::string_view nested = Json::Object(json, "user");
  if (!nested.empty()) scope = nested;

  if (Json::StrAny(scope, { "id", "discord_id", "discordId" }, &v) && !v.empty()) {
    g_data.id = v;
    any = true;
  }
  if (Json::StrAny(scope, { "username", "name" }, &v)) g_data.username = v;
  if (Json::StrAny(scope, { "globalName", "global_name", "display_name" }, &v)) g_data.globalName = v;
  if (Json::StrAny(scope, { "avatar", "avatar_hash" }, &v)) g_data.avatar = v;
  if (Json::StrAny(json, { "source" }, &v)) g_data.source = v;
  if (Json::StrAny(json, { "gate" }, &v)) g_data.gate = v;

  double d = 0;
  if (Json::Num(json, "fetchedAt", &d)) g_data.fetchedAt = (long long)d;
  if (Json::Num(json, "gateAt", &d)) g_data.gateAt = (long long)d;
  if (!g_data.id.empty() || !g_data.username.empty()) any = true;
  return any;
}

// Lectura del veredicto de /api/launcher/verify.
enum class Verdict {
  Ok,         // identidad + acceso concedido
  Token,      // token desconocido/caducado, o hace falta reautorizar
  NoAccess,   // sesion valida pero sin gremio/rol
  Network,    // no se pudo comprobar (no se cambia el veredicto)
  Bad,        // respuesta que no se entiende
};

Verdict ReadVerify(const std::string& body) {
  bool ok = false;
  if (body.empty() || !Json::Bool(body, "ok", &ok)) return Verdict::Bad;
  std::string reason;
  Json::Str(body, "reason", &reason);
  // La identidad (si viene) se aplica SIEMPRE, tambien en "sin acceso": sirve
  // para pintar el perfil correcto.
  ApplyJson(body);
  if (ok) return Verdict::Ok;
  if (reason == "no-access") return Verdict::NoAccess;
  if (reason == "network") return Verdict::Network;
  if (reason == "token" || reason == "re-login") return Verdict::Token;
  return Verdict::Token;   // motivo desconocido: pedir reautorizacion es lo seguro
}

}  // namespace

// ---------------------------------------------------------------------------
// API publica
// ---------------------------------------------------------------------------
std::string SessionFilePath() {
  const std::string base = LocalAppDataDir();
  if (base.empty()) return std::string("cloudclient_session.dat");
  const std::string path = JoinPath(JoinPath(base, "CloudClient"), "session.dat");
  MigrateLegacySession(base, "session.dat", path);
  return path;
}

std::string SessionJsonPath() {
  const std::string base = LocalAppDataDir();
  if (base.empty()) return std::string("cloudclient_session.json");
  const std::string path = JoinPath(JoinPath(base, "CloudClient"), "session.json");
  MigrateLegacySession(base, "session.json", path);
  return path;
}

State Get() { return g_state; }
Gate GetGate() { return g_gate; }
const char* GateWhy() { return g_gateWhy.c_str(); }
bool GateNeedsRelogin() { return g_gateRelogin; }
bool VerifyInFlight() { return g_verifyInFlight.load(); }
const char* GateText() {
  switch (g_gate) {
    case Gate::Allowed: return "acceso concedido";
    case Gate::Denied: return T("sin acceso");
    case Gate::Checking: return "comprobando el acceso";
    default: return "acceso sin comprobar";
  }
}
const Data& GetData() { return g_data; }
bool HasToken() { return !g_data.launcherToken.empty(); }
std::string DisplayName() { return DisplayNameOf(g_data); }
std::string Handle() { return HandleOf(g_data); }
std::string AvatarUrl(int size) { return AvatarUrlFor(g_data.id, g_data.avatar, size); }

bool LoadFromDisk() {
  g_init = true;
  std::string raw;
  bool loaded = false;

  // 1. Nuestro archivo cifrado con DPAPI.
  if (ReadFileBytes(SessionFilePath(), &raw)) {
    std::string plain;
    if (DpapiUnprotect(raw, &plain)) {
      loaded = ApplyJson(plain);
    } else if (ApplyJson(raw)) {
      // El archivo estaba en texto plano (soporte/pruebas): se acepta igual.
      loaded = true;
    }
  }

  // 2. Copia en texto plano (soporte manual).
  if (!loaded && ReadFileBytes(SessionJsonPath(), &raw)) {
    if (ApplyJson(raw)) {
      g_data.source = "manual";
      loaded = true;
    }
  }

  if (loaded && g_data.source.empty()) g_data.source = "cache";

  // LA PUERTA NO SE HEREDA DEL DISCO. Un token guardado solo sirve si la web
  // lo valida en esta sesion (Refresh): hasta entonces no hay veredicto.
  g_gate = Gate::Unknown;
  g_gateRelogin = false;
  g_gateWhy = g_data.launcherToken.empty() ? "esperando el inicio de sesión"
                                           : "acceso sin comprobar";

  // Con perfil cacheado se pinta ya; la validacion en vivo llega en el Tick.
  g_state = State::None;
  return loaded;
}

bool SaveToDisk() {
  std::string json;
  json.reserve(512);
  char buf[192];
  json += "{\"v\":2";
  json += ",\"launcherToken\":\"" + Json::Escape(g_data.launcherToken) + "\"";
  json += ",\"discordId\":\"" + Json::Escape(g_data.id) + "\"";
  json += ",\"username\":\"" + Json::Escape(g_data.username) + "\"";
  json += ",\"globalName\":\"" + Json::Escape(g_data.globalName) + "\"";
  json += ",\"avatar\":\"" + Json::Escape(g_data.avatar) + "\"";
  snprintf(buf, sizeof(buf), ",\"fetchedAt\":%lld,\"gateAt\":%lld",
           g_data.fetchedAt, g_data.gateAt);
  json += buf;
  json += ",\"source\":\"" + Json::Escape(g_data.source) + "\"";
  json += ",\"gate\":\"";
  json += (g_gate == Gate::Allowed) ? "allowed" : ((g_gate == Gate::Denied) ? "denied" : "");
  json += "\"";
  json += "}";

  std::string blob;
  if (!DpapiProtect(json, &blob)) return false;   // nunca en claro
  return WriteFileBytes(SessionFilePath(), blob);
}

void Init() {
  if (g_init) return;
  LoadFromDisk();
}

void Refresh(bool force) {
  if (g_data.launcherToken.empty()) {
    if (g_state != State::Checking) g_state = State::None;
    return;
  }
  if (g_verifyInFlight.load() || Http::Busy()) return;
  // Sin insistir: entre validaciones hay un minuto de cortesia (salvo forzar).
  if (!force && g_data.fetchedAt > 0 && NowUnix() - g_data.fetchedAt < 60) return;

  Http::Headers h;
  h.push_back("Content-Type: application/json");
  h.push_back("Accept: application/json");
  if (Http::Start("POST", VerifyUrl(), h, VerifyBody(g_data.launcherToken), 12000, 128u * 1024u)) {
    g_verifyInFlight.store(true);
    g_state = State::Checking;
    // Mientras se revalida NO se retira un acceso ya concedido: si la red falla,
    // el jugador no se queda fuera a mitad de partida.
    if (g_gate != Gate::Allowed) {
      g_gate = Gate::Checking;
      g_gateWhy = "comprobando el acceso";
    }
  }
}

void RefreshGate(bool force) {
  if (g_gate == Gate::Allowed && !force) return;
  if (g_data.launcherToken.empty()) {
    // Sin token la web no puede opinar: NO es un "sin acceso".
    g_gate = Gate::Unknown;
    g_gateWhy = "esperando el inicio de sesión";
    g_gateRelogin = false;
    return;
  }
  Refresh(force);
}

void Tick() {
  if (!g_init) Init();
  if (!g_verifyInFlight.load()) return;

  Http::Response r;
  if (!Http::Poll(&r)) return;                 // sigue en vuelo
  g_verifyInFlight.store(false);

  if (r.status == 0) {
    // Red o timeout: se mantiene el veredicto anterior.
    if (g_state != State::Valid) g_state = State::Error;
    g_data.error = r.error.empty() ? T("sin conexion") : r.error;
    return;
  }
  if (r.status != 200) {
    if (g_state != State::Valid) g_state = State::Error;
    g_data.error = "HTTP " + std::to_string(r.status);
    return;
  }

  switch (ReadVerify(r.body)) {
    case Verdict::Ok:
      g_data.fetchedAt = NowUnix();
      g_data.gateAt = g_data.fetchedAt;
      g_data.gate = "allowed";
      g_data.error.clear();
      if (g_data.source.empty() || g_data.source == "cache") g_data.source = "site";
      g_state = State::Valid;
      g_gate = Gate::Allowed;
      g_gateRelogin = false;
      g_gateWhy = "miembro verificado por Cloud Client";
      SaveToDisk();
      break;

    case Verdict::Token:
      // El token no vale (caducado/desconocido): la sesion del sitio sigue viva
      // y basta con volver a abrir la web para recibir uno nuevo.
      g_state = State::Unauthorized;
      g_data.error = "token caducado";
      g_gate = Gate::Denied;
      g_gateRelogin = true;
      g_gateWhy = "vuelve a iniciar sesión";
      break;

    case Verdict::NoAccess:
      g_state = State::Valid;
      g_data.fetchedAt = NowUnix();
      g_data.error.clear();
      g_gate = Gate::Denied;
      g_gateRelogin = false;
      g_gateWhy = "falta el rol en el servidor";
      break;

    case Verdict::Network:
      if (g_state != State::Valid) g_state = State::Error;
      g_data.error = r.error.empty() ? T("sin conexion") : r.error;
      break;

    case Verdict::Bad:
      if (g_state != State::Valid) g_state = State::Error;
      g_data.error = "respuesta inesperada";
      break;
  }
}

void SetToken(const std::string& token, const char* source) {
  g_init = true;
  // Token NUEVO = identidad nueva: se borra lo que hubiera de una cuenta
  // anterior para que la interfaz no enseñe el Discord VIEJO mientras llega la
  // respuesta de la web.
  g_data.id.clear();
  g_data.username.clear();
  g_data.globalName.clear();
  g_data.avatar.clear();
  g_data.fetchedAt = 0;
  g_data.gateAt = 0;
  g_data.gate.clear();
  g_data.error.clear();
  g_data.launcherToken = token;
  g_data.source = source ? source : "site";
  g_gate = Gate::Unknown;
  g_gateRelogin = false;
  g_gateWhy.clear();
  g_state = token.empty() ? State::None : State::Checking;
  if (!token.empty()) Refresh(true);
}

void Clear() {
  g_init = true;
  g_data = Data{};
  g_state = State::None;
  g_gate = Gate::Unknown;          // cerrar sesion invalida tambien el ACCESO
  g_gateRelogin = false;
  g_gateWhy.clear();
  DeleteFileW(Http::Widen(SessionFilePath()).c_str());
  DeleteFileW(Http::Widen(SessionJsonPath()).c_str());
}

void Shutdown() { Http::WaitIdle(1500); }

}  // namespace Profile