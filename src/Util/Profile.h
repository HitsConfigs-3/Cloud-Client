#pragma once

// ---------------------------------------------------------------------------
// PERFIL / ACCESO (2026-11-01)
// ---------------------------------------------------------------------------
// La autoridad es la web de Cloud Client. No hay OAuth propio del launcher.
//
//   CloudLoader.exe abre <sitio>/launcher en el navegador. La web
//   comprueba la sesion de Discord (gremio + rol) y, si todo cuadra, entrega un
//   LAUNCHER TOKEN al puente de loopback del propio launcher.
//
//   Con ese token, Refresh() llama a POST /api/launcher/verify: la web lo
//   revalida EN VIVO contra Discord y responde identidad + acceso. Un token
//   recordado no da acceso si el rol se perdio.
//
//   CloudLoader.exe -> recibe el token, lo guarda y valida antes de inyectar.
//   DLL                    -> lee el mismo archivo y muestra el perfil; revalida
//                             el acceso cada 10 min mientras se juega.
//
// El archivo vive en %LOCALAPPDATA%\CloudClient\session.dat y va cifrado con
// DPAPI (CryptProtectData), atado al usuario de Windows: no se puede copiar a
// otra maquina ni lo lee otro usuario.
//
// Los ayudantes puros (URL del avatar, nombre visible, handle) viven aqui en
// linea para poder probarlos sin enlazar el .cpp.
// ---------------------------------------------------------------------------

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include "Util/Json.h"

namespace Profile {

// --- Sitio / endpoints -----------------------------------------------------
// Solo URLs. La web es la que habla con Discord: aqui no hay client_secret,
// scopes ni endpoints de Discord (salvo el CDN del avatar).
inline const char* kSiteUrl() { return "https://hitsconfigs.thfndrdt.workers.dev/"; }
inline const char* kDiscordInvite() { return "https://discord.gg/xZuMUsBBWC"; }
inline const char* kCdnAvatars() { return "https://cdn.discordapp.com/avatars/"; }
inline const char* kCdnDefault() { return "https://cdn.discordapp.com/embed/avatars/"; }

// Puerto FIJO del puente de loopback: el sitio devuelve el token a
// http://127.0.0.1:<este>/token. Fijo para poder abrir una regla de firewall
// una sola vez. Si esta ocupado, el arranque lo dice.
inline int kBridgePort() { return 53821; }

// Escapa un valor para query string (RFC 3986: unreserved sin tocar).
inline std::string UrlEncode(const std::string& in) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(in.size() * 3);
  for (const unsigned char c : in) {
    const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                      (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
    if (safe) {
      out.push_back((char)c);
    } else {
      out.push_back('%');
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 0x0F]);
    }
  }
  return out;
}

// Base del sitio sin barra final (para concatenar rutas).
inline std::string SiteBase() {
  std::string base = kSiteUrl();
  while (!base.empty() && base.back() == '/') base.pop_back();
  return base;
}

// URL que se abre en el navegador. `state` es el nonce anti-CSRF que el
// puente verificara cuando el sitio devuelva el token.
inline std::string LauncherUrl(const std::string& state, int port) {
  std::string url = SiteBase() + "/launcher?state=";
  url += UrlEncode(state);
  url += "&port=";
  url += std::to_string(port);
  return url;
}

// Endpoint de validacion (POST) y cuerpo de la peticion.
inline std::string VerifyUrl() { return SiteBase() + "/api/launcher/verify"; }
inline std::string VerifyBody(const std::string& token) {
  return std::string("{\"token\":\"") + Json::Escape(token) + "\"}";
}

// Nonce hexadecimal (para `state`): reloj + contador + ASLR, sin dependencias.
inline std::string RandomHex(int chars = 16) {
  static const char* hex = "0123456789abcdef";
  static unsigned counter = 0;
  unsigned seed = (unsigned)(std::chrono::steady_clock::now().time_since_epoch().count() & 0xFFFFFFFFu);
  seed ^= (++counter) * 2654435761u;
  seed ^= (unsigned)(std::uintptr_t)&counter;
  std::string out;
  out.reserve((size_t)chars);
  for (int i = 0; i < chars; ++i) {
    seed = seed * 1103515245u + 12345u;
    out.push_back(hex[(seed >> 16) & 0x0Fu]);
  }
  return out;
}

// --- Estado ----------------------------------------------------------------
enum class State {
  None,          // no hay token guardado
  Checking,      // validando contra la web
  Valid,         // identidad viva
  Unauthorized,  // token desconocido o caducado: hay que volver a la web
  Error,         // sin red / respuesta rara
};

// ACCESO (licencia). Independiente de la identidad: se puede tener un perfil
// perfecto y NO tener acceso (sin gremio o sin el rol).
enum class Gate {
  Unknown,    // no se ha podido comprobar todavia
  Checking,   // comprobando con la web
  Allowed,    // miembro verificado (gremio + rol)
  Denied,     // sin acceso: la web lo dijo
};

struct Data {
  std::string launcherToken;  // token opaco de la web (nunca se muestra)
  std::string id;             // snowflake de Discord
  std::string username;       // @usuario
  std::string globalName;     // nombre visible (puede venir vacio)
  std::string avatar;         // hash del avatar ("" = el por defecto)
  std::string source;         // "site" | "cache"
  std::string error;          // texto corto del ultimo fallo
  long long fetchedAt = 0;    // ultima validacion correcta
  long long gateAt = 0;       // ultima comprobacion de ACCESO correcta
  std::string gate;           // "allowed" | "denied" | "" (para el otro proceso)
};

// --- Ayudantes PUROS -------------------------------------------------------

// Nombre visible: global_name -> username -> etiqueta de respaldo.
inline std::string DisplayNameOf(const Data& d, const char* fallback = "Invitado") {
  if (!d.globalName.empty()) return d.globalName;
  if (!d.username.empty()) return d.username;
  return fallback;
}

// "@usuario" (vacio si no hay usuario).
inline std::string HandleOf(const Data& d) {
  return d.username.empty() ? std::string() : ("@" + d.username);
}

// URL del avatar. `size` debe ser potencia de 2 (64/128/256). Si no hay hash se
// usa el avatar por defecto, que Discord calcula del snowflake:
//   indice = (id >> 22) % 6
inline std::string AvatarUrlFor(const std::string& id, const std::string& hash, int size) {
  char buf[64];
  if (!hash.empty() && !id.empty()) {
    const bool animado = (hash.rfind("a_", 0) == 0);
    snprintf(buf, sizeof(buf), "?size=%d", size);
    return std::string(kCdnAvatars()) + id + "/" + hash + (animado ? ".gif" : ".png") + buf;
  }
  unsigned long long snow = 0;
  for (char c : id) {
    if (c < '0' || c > '9') { snow = 0; break; }
    snow = snow * 10ull + (unsigned long long)(c - '0');
  }
  const unsigned idx = (unsigned)((snow >> 22) % 6ull);
  snprintf(buf, sizeof(buf), "%u.png", idx);
  return std::string(kCdnDefault()) + buf;
}

// Version enmascarada del token para la interfaz: nunca se ensena entero.
inline std::string MaskToken(const std::string& t) {
  if (t.empty()) return std::string();
  if (t.size() <= 12) return std::string(4, '*');
  return t.substr(0, 6) + "..." + t.substr(t.size() - 4);
}

// --- Estado compartido (implementado en Profile.cpp) -----------------------

Gate GetGate();
const char* GateText();          // texto corto para la interfaz
const char* GateWhy();           // motivo corto del ultimo resultado
bool GateNeedsRelogin();         // el ultimo "Denied" fue por TOKEN: reautorizar lo arregla
bool VerifyInFlight();           // ¿hay un /api/launcher/verify en vuelo?

State Get();
const Data& GetData();
bool HasToken();

std::string DisplayName();
std::string Handle();
std::string AvatarUrl(int size = 128);

// Rutas (para la UI de soporte y para el launcher).
std::string SessionFilePath();      // %LOCALAPPDATA%\CloudClient\session.dat
std::string SessionJsonPath();      // %LOCALAPPDATA%\CloudClient\session.json

// Ciclo de vida.
void Init();                        // lee de disco (idempotente, barato)
void Tick();                        // bombea el HTTP en vuelo (llamar por frame)
void Refresh(bool force = false);   // valida el token contra la web (identidad + acceso)
void RefreshGate(bool force = false);   // pide un verify si el acceso sigue sin veredicto
void SetToken(const std::string& token, const char* source);   // puente del sitio
bool LoadFromDisk();
bool SaveToDisk();
void Clear();                       // cierra sesion (borra el archivo)
void Shutdown();                    // espera al HTTP en vuelo (al descargar la DLL)

}  // namespace Profile