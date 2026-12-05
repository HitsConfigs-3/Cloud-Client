#include "Util/Spotify.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <shellapi.h>

#include "Util/Http.h"
#include "Util/Json.h"
#include "Util/ImageDecode.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "shell32.lib")

namespace Spotify {
namespace {

// ---------------------------------------------------------------------------
// Constantes del flujo OAuth (app publica con PKCE; sin client secret)
// ---------------------------------------------------------------------------
constexpr unsigned short kPort = 8623;
const char* kRedirect = "http://127.0.0.1:8623/music";
const char* kScopes =
    "user-read-playback-state user-modify-playback-state user-read-currently-playing";
const char* kTokenUrl = "https://accounts.spotify.com/api/token";
const char* kApiBase = "https://api.spotify.com/v1";

// Client ID de la app integrada de Cloud Music. Vacio a proposito: el usuario
// NO pega ningun token ni Client ID. La app de escritorio se detecta en local
// y se muestra lo que suena; la Web API (control remoto, portada, contexto)
// solo se activa si este valor tiene un Client ID real de la casa.
const char* kEmbeddedClientId = "";

// ---------------------------------------------------------------------------
// Base64 (+ variante url-safe sin padding para el PKCE)
// ---------------------------------------------------------------------------
const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string B64Enc(const unsigned char* d, size_t n) {
  std::string out;
  out.reserve((n + 2) / 3 * 4);
  for (size_t i = 0; i < n; i += 3) {
    const unsigned v = ((unsigned)d[i] << 16) |
                       (i + 1 < n ? ((unsigned)d[i + 1] << 8) : 0u) |
                       (i + 2 < n ? (unsigned)d[i + 2] : 0u);
    out.push_back(kB64[(v >> 18) & 63]);
    out.push_back(kB64[(v >> 12) & 63]);
    out.push_back(i + 1 < n ? kB64[(v >> 6) & 63] : '=');
    out.push_back(i + 2 < n ? kB64[v & 63] : '=');
  }
  return out;
}

std::string B64Url(const unsigned char* d, size_t n) {
  std::string s = B64Enc(d, n);
  while (!s.empty() && s.back() == '=') s.pop_back();
  for (char& c : s) {
    if (c == '+') c = '-';
    else if (c == '/') c = '_';
  }
  return s;
}

std::vector<unsigned char> B64Dec(const std::string& s) {
  std::vector<unsigned char> out;
  int val = 0, bits = 0;
  for (char c : s) {
    if (c == '=') break;
    const char* p = strchr(kB64, (unsigned char)c);
    if (!p) {
      if (c == '-') p = strchr(kB64, '+');
      else if (c == '_') p = strchr(kB64, '/');
      if (!p) continue;
    }
    val = (val << 6) | (int)(p - kB64);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back((unsigned char)((val >> bits) & 0xFF));
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// DPAPI: el refresh token se guarda CIFRADO (mismo patron que Profile.cpp)
// ---------------------------------------------------------------------------
std::string ProtectB64(const std::string& plain) {
  if (plain.empty()) return {};
  DATA_BLOB in{};
  in.pbData = (BYTE*)plain.data();
  in.cbData = (DWORD)plain.size();
  DATA_BLOB out{};
  if (!CryptProtectData(&in, L"CloudMusic", nullptr, nullptr, nullptr, 0, &out)) return {};
  std::string b = B64Enc(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return b;
}

bool UnprotectB64(const std::string& b64, std::string* out) {
  if (!out || b64.empty()) return false;
  const std::vector<unsigned char> raw = B64Dec(b64);
  if (raw.empty()) return false;
  DATA_BLOB in{};
  in.pbData = (BYTE*)raw.data();
  in.cbData = (DWORD)raw.size();
  DATA_BLOB dec{};
  if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &dec)) return false;
  out->assign((const char*)dec.pbData, dec.cbData);
  LocalFree(dec.pbData);
  return true;
}

// ---------------------------------------------------------------------------
// Random criptografico (BCrypt) + PKCE (S256)
// ---------------------------------------------------------------------------
std::string RandomToken(size_t n) {
  static const char kChars[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
  const size_t count = sizeof(kChars) - 1;
  std::string s(n, kChars[0]);
  std::vector<unsigned char> buf(n, 0);
  if (BCryptGenRandom(nullptr, buf.data(), (ULONG)n, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    for (size_t i = 0; i < n; ++i) buf[i] = (unsigned char)(GetTickCount64() >> (i % 8));
  }
  for (size_t i = 0; i < n; ++i) s[i] = kChars[buf[i] % count];
  return s;
}

std::string Sha256B64Url(const std::string& in) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
  unsigned char hash[32] = { 0 };
  const NTSTATUS st = BCryptHash(alg, nullptr, 0, (PUCHAR)in.data(), (ULONG)in.size(), hash, 32);
  BCryptCloseAlgorithmProvider(alg, 0);
  if (st != 0) return {};
  return B64Url(hash, 32);
}

// ---------------------------------------------------------------------------
// Percent-encoding de query (URL_ENC / URL_DEC)
// ---------------------------------------------------------------------------
std::string UrlEnc(const std::string& s) {
  static const char* kHex = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back((char)c);
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 15]);
    }
  }
  return out;
}

std::string UrlDec(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  auto hex = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      const int h1 = hex(s[i + 1]);
      const int h2 = hex(s[i + 2]);
      if (h1 >= 0 && h2 >= 0) {
        out.push_back((char)(h1 * 16 + h2));
        i += 2;
        continue;
      }
    }
    out.push_back(s[i] == '+' ? ' ' : s[i]);
  }
  return out;
}

// ---------------------------------------------------------------------------
// Flujo de conexion: mini-servidor loopback + maquina de estados (Update)
// ---------------------------------------------------------------------------
std::mutex g_authMx;
std::string g_authCode;     // codigo recibido en el redirect
std::string g_authError;    // error/cancelacion del redirect
std::atomic<bool> g_serverStop{false};
std::atomic<SOCKET> g_listenSocket{INVALID_SOCKET};
std::thread g_serverThread;

enum class Link { None, Waiting, Exchanging, Linked, Failed };
Link g_link = Link::None;
std::string g_linkError;
std::string g_linkVerifier;
std::string g_linkClientId;
ULONGLONG g_linkSince = 0;

void ServerThreadFn() {
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    std::lock_guard<std::mutex> lk(g_authMx);
    g_authError = "Winsock no disponible";
    return;
  }
  SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (ls == INVALID_SOCKET) {
    std::lock_guard<std::mutex> lk(g_authMx);
    g_authError = "no se pudo crear el socket local";
    WSACleanup();
    return;
  }
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(kPort);
  if (bind(ls, (const sockaddr*)&addr, sizeof(addr)) != 0) {
    std::lock_guard<std::mutex> lk(g_authMx);
    g_authError = "El puerto 8623 esta ocupado; cierra otra instancia y reintenta";
    closesocket(ls);
    WSACleanup();
    return;
  }
  listen(ls, 1);
  g_listenSocket.store(ls);

  while (!g_serverStop.load()) {
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(ls, &fds);
    timeval tv{};
    tv.tv_usec = 250000;
    const int ready = select(0, &fds, nullptr, nullptr, &tv);
    if (g_serverStop.load()) break;
    if (ready <= 0) continue;
    SOCKET cs = accept(ls, nullptr, nullptr);
    if (cs == INVALID_SOCKET) continue;
    char buf[8192];
    const int n = recv(cs, buf, (int)sizeof(buf) - 1, 0);
    if (n > 0) {
      buf[n] = 0;
      const std::string req(buf, (size_t)n);
      const size_t sp1 = req.find(' ');
      const size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : req.find(' ', sp1 + 1);
      const std::string target = (sp1 != std::string::npos && sp2 != std::string::npos)
                                     ? req.substr(sp1 + 1, sp2 - sp1 - 1)
                                     : std::string();
      auto param = [&](const char* key) -> std::string {
        const std::string needle = std::string(key) + "=";
        const size_t at = target.find(needle);
        if (at == std::string::npos) return {};
        const size_t from = at + needle.size();
        size_t to = target.find('&', from);
        if (to == std::string::npos) to = target.size();
        return UrlDec(target.substr(from, to - from));
      };
      {
        std::lock_guard<std::mutex> lk(g_authMx);
        const std::string code = param("code");
        const std::string err = param("error");
        if (!code.empty()) g_authCode = code;
        else if (!err.empty()) g_authError = err;
        else g_authError = "respuesta sin codigo";
      }
    }
    static const char kPage[] =
        "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
        "Connection: close\r\n\r\n"
        "<html><body style=\"background:#0c0e12;color:#e6eaf2;font-family:sans-serif;"
        "display:flex;align-items:center;justify-content:center;height:100vh;margin:0\">"
        "<div style=\"text-align:center\"><h2>Cloud Music x Spotify</h2>"
        "<p>Listo. Ya puedes cerrar esta pestana y volver al juego.</p></div></body></html>";
    send(cs, kPage, (int)strlen(kPage), 0);
    closesocket(cs);
    break;  // una sola conexion: el flujo termina aqui
  }
  closesocket(ls);
  g_listenSocket.store(INVALID_SOCKET);
  WSACleanup();
}

void StopServer() {
  g_serverStop.store(true);
  const SOCKET ls = g_listenSocket.exchange(INVALID_SOCKET);
  if (ls != INVALID_SOCKET) closesocket(ls);
  if (g_serverThread.joinable()) g_serverThread.join();
}

// ---------------------------------------------------------------------------
// Estado compartido con la UI (siempre bajo mutex) + cola del worker de red
// ---------------------------------------------------------------------------
struct ThumbBuf {
  std::vector<unsigned char> rgba;
  int w = 0, h = 0;
};

struct Shared {
  bool hasAccess = false;
  std::string access;
  std::string refresh;        // en claro SOLO en memoria
  ULONGLONG expiresAt = 0;
  ULONGLONG progressStamp = 0;

  bool hasTrack = false;
  bool playing = false;
  bool localDetected = false;   // pista sacada de la app de escritorio (sin token)
  long long progressMs = 0;
  long long durationMs = 0;
  std::string title, artist, album, artUrl, device;
  bool shuffleOn = false;
  int repeatMode = 0;
  int volumePct = -1;
  bool premiumBlocked = false;
  std::string lastError;

  std::vector<unsigned char> coverRgba;   // portada pendiente (se consume una vez)
  int coverW = 0, coverH = 0;
  unsigned coverVersion = 0;

  std::string newRefreshEnc;              // token nuevo para persistir
  bool newRefreshPending = false;

  bool exchangeDone = false;              // resultado del canje inicial
  bool exchangeOk = false;
  std::string exchangeErr;

  int pendingVolume = -1;                 // volumen deseado (debounce de 250 ms)
  ULONGLONG lastVolumeSent = 0;
  int lastVolumeSentValue = -1;

  ContextList ctx;                        // lista del contexto (album/playlist/cola)
  std::map<std::string, ThumbBuf> thumbs; // miniaturas 64px por URL
  std::deque<std::string> thumbQ;         // urls pedidas por la UI (en orden)
  std::set<std::string> thumbQSet;        // dedupe de thumbQ
};
std::mutex g_mx;
Shared g_sh;

std::string g_clientId;        // ultimo client id configurado por la UI
std::string g_cfgRefreshEnc;   // ultimo cifrado visto en la config
std::string g_lyricsAskKey;    // ultima letra pedida (solo hilo del render)
std::string g_lyricsText;      // texto LRC recibido (protegido por g_mx)
std::string g_lyricsKey;       // clave de la pista del texto (protegida por g_mx)
bool g_lyricsReady = false;    // hay texto por recoger (protegido por g_mx)

// ---------------------------------------------------------------------------
// DETECCION LOCAL DE SPOTIFY (sin token ni Client ID): encuentra la ventana de
// la app de escritorio y saca "Titulo - Artista" de su titulo. Asi Cloud Music
// muestra lo que suena sin pedir credenciales; cuando hay sesion de Web API,
// esa manda (trae portada, posicion exacta, cola y control).
// ---------------------------------------------------------------------------
struct LocalFound { bool ok = false; std::string title, artist; };

std::string ToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s((size_t)(n > 0 ? n : 0), 0);
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}

std::string TrimWs(std::string s) {
  size_t a = 0, b = s.size();
  while (a < b && (unsigned char)s[a] <= ' ') ++a;
  while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
  return s.substr(a, b - a);
}

BOOL CALLBACK FindSpotifyWndProc(HWND h, LPARAM lp) {
  if (!IsWindowVisible(h)) return TRUE;
  DWORD pid = 0;
  GetWindowThreadProcessId(h, &pid);
  if (!pid) return TRUE;
  HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!p) return TRUE;
  wchar_t path[MAX_PATH] = L"";
  DWORD n = MAX_PATH;
  const bool isSpotify = QueryFullProcessImageNameW(p, 0, path, &n) &&
                         (wcsstr(path, L"Spotify.exe") != nullptr ||
                          wcsstr(path, L"spotify.exe") != nullptr);
  CloseHandle(p);
  if (!isSpotify) return TRUE;
  if (GetWindowTextLengthW(h) <= 0) return TRUE;
  wchar_t buf[512] = L"";
  GetWindowTextW(h, buf, 512);
  *reinterpret_cast<std::wstring*>(lp) = buf;
  return FALSE;   // primera ventana de Spotify: vale
}

LocalFound DetectLocalSpotify() {
  LocalFound f;
  std::wstring wtitle;
  EnumWindows(FindSpotifyWndProc, (LPARAM)&wtitle);
  if (wtitle.empty()) return f;
  std::string t = ToUtf8(wtitle);
  // Sufijos que pone la app al titulo de la ventana.
  for (const char* suf : { " - Spotify Premium", " - Spotify Free", " - Spotify",
                           " | Spotify Premium", " | Spotify Free", " | Spotify" }) {
    const size_t at = t.rfind(suf);
    if (at != std::string::npos && at + std::string(suf).size() + 1 >= t.size()) {
      t.erase(at);
      break;
    }
  }
  // "Titulo · Artista" (separador medio) o "Titulo - Artista".
  size_t sep = t.find(" \xC2\xB7 ");
  size_t sepLen = 4;
  if (sep == std::string::npos) {
    sep = t.find(" - ");
    sepLen = 3;
  }
  if (sep != std::string::npos) {
    f.artist = TrimWs(t.substr(0, sep));
    f.title = TrimWs(t.substr(sep + sepLen));
  } else {
    f.title = TrimWs(t);
  }
  if (f.title == "Spotify" || f.title == "Spotify Premium" || f.title == "Spotify Free" ||
      f.title.empty()) {
    f.title.clear();
    f.artist.clear();
    return f;
  }
  f.ok = true;
  return f;
}

void DoLocalDetect() {
  const LocalFound f = DetectLocalSpotify();
  std::lock_guard<std::mutex> lk(g_mx);
  if (g_sh.hasAccess) return;   // con sesion de API, esa manda
  if (f.ok) {
    if (f.title != g_sh.title || f.artist != g_sh.artist) {
      g_sh.title = f.title;
      g_sh.artist = f.artist;
      g_sh.album.clear();
      g_sh.progressMs = 0;
      g_sh.progressStamp = GetTickCount64();
    }
    g_sh.hasTrack = true;
    g_sh.playing = true;
    g_sh.durationMs = 0;
    g_sh.localDetected = true;
  } else if (g_sh.localDetected) {
    g_sh.hasTrack = false;
    g_sh.playing = false;
    g_sh.localDetected = false;
  }
}

struct Cmd {
  enum class Kind { Exchange, Refresh, FetchLyrics, FetchContext, PlayUri, TogglePlay, Pause, Play, Next, Prev, Seek, Shuffle, Repeat };
  Kind kind = Kind::Refresh;
  std::string a, b, text;    // Exchange: a = code, b = verifier, text = clientId
  long long n = 0;
};
std::mutex g_qMx;
std::condition_variable g_qCv;
std::deque<Cmd> g_q;
bool g_quit = false;
std::thread g_worker;
std::atomic<bool> g_workerStarted{false};
ULONGLONG g_lastPoll = 0;
ULONGLONG g_lastLocal = 0;            // ultima deteccion local de la app (sin token)
std::atomic<bool> g_autoOpen{true};   // la app se abre sola si falta dispositivo
ULONGLONG g_retryPlayAt = 0;          // reintento de "play" tras abrir la app (solo worker)

void Enqueue(Cmd c) {
  {
    std::lock_guard<std::mutex> lk(g_qMx);
    g_q.push_back(std::move(c));
  }
  g_qCv.notify_one();
}

void SetError(const std::string& e) {
  std::lock_guard<std::mutex> lk(g_mx);
  g_sh.lastError = e;
}

bool RefreshInternal() {
  std::string refresh, cid;
  {
    std::lock_guard<std::mutex> lk(g_mx);
    refresh = g_sh.refresh;
    cid = g_clientId;
  }
  if (refresh.empty() || cid.empty()) return false;
  const std::string body = "grant_type=refresh_token&refresh_token=" + UrlEnc(refresh) +
                           "&client_id=" + UrlEnc(cid);
  const Http::Response r = Http::Request(
      "POST", kTokenUrl, { "Content-Type: application/x-www-form-urlencoded" }, body, 8000);
  if (!r.Ok()) {
    SetError("no se pudo renovar la sesion de Spotify");
    if (r.status == 400) {   // refresh invalido: la sesion murio
      std::lock_guard<std::mutex> lk(g_mx);
      g_sh.access.clear();
      g_sh.hasAccess = false;
    }
    return false;
  }
  std::string access, newRefresh;
  double expiresIn = 3600;
  Json::Str(r.body, "access_token", &access);
  Json::Str(r.body, "refresh_token", &newRefresh);
  Json::Num(r.body, "expires_in", &expiresIn);
  if (access.empty()) return false;
  std::lock_guard<std::mutex> lk(g_mx);
  g_sh.access = access;
  g_sh.hasAccess = true;
  g_sh.expiresAt = GetTickCount64() + (ULONGLONG)((expiresIn > 60 ? expiresIn : 3600) * 1000.0);
  if (!newRefresh.empty() && newRefresh != g_sh.refresh) {
    g_sh.refresh = newRefresh;
    g_sh.newRefreshEnc = ProtectB64(newRefresh);
    g_sh.newRefreshPending = !g_sh.newRefreshEnc.empty();
  }
  g_sh.lastError.clear();
  return true;
}

void DoExchange(const std::string& code, const std::string& verifier, const std::string& cid) {
  const std::string body = "grant_type=authorization_code&code=" + UrlEnc(code) +
                           "&redirect_uri=" + UrlEnc(kRedirect) +
                           "&client_id=" + UrlEnc(cid) +
                           "&code_verifier=" + UrlEnc(verifier);
  const Http::Response r = Http::Request(
      "POST", kTokenUrl, { "Content-Type: application/x-www-form-urlencoded" }, body, 8000);
  std::string access, refresh;
  double expiresIn = 3600;
  bool ok = false;
  std::string err;
  if (r.Ok()) {
    Json::Str(r.body, "access_token", &access);
    Json::Str(r.body, "refresh_token", &refresh);
    Json::Num(r.body, "expires_in", &expiresIn);
    ok = !access.empty();
    if (!ok) err = "respuesta de tokens sin access_token";
  } else {
    if (r.status != 0) {
      char b[96];
      snprintf(b, sizeof(b), "Spotify rechazo la conexion (error %d)", r.status);
      err = b;
      std::string desc;
      if (Json::Str(r.body, "error_description", &desc) && !desc.empty()) err = desc;
    } else {
      err = r.error.empty() ? "sin conexion con accounts.spotify.com" : r.error;
    }
  }
  std::lock_guard<std::mutex> lk(g_mx);
  if (ok) {
    g_sh.access = access;
    g_sh.hasAccess = true;
    g_sh.refresh = refresh;
    g_sh.expiresAt = GetTickCount64() + (ULONGLONG)((expiresIn > 60 ? expiresIn : 3600) * 1000.0);
    g_sh.newRefreshEnc = ProtectB64(refresh);
    g_sh.newRefreshPending = !g_sh.newRefreshEnc.empty();
    g_sh.lastError.clear();
  } else {
    g_sh.exchangeErr = err;
  }
  g_sh.exchangeDone = true;
  g_sh.exchangeOk = ok;
}

// ---------------------------------------------------------------------------
// Llamadas a la Web API (SIEMPRE desde el worker) + comandos de control
// ---------------------------------------------------------------------------
void ApiRequest(const char* method, const std::string& fullUrl, const std::string& body,
                const char* contentType, Http::Response* out) {
  std::string token;
  {
    std::lock_guard<std::mutex> lk(g_mx);
    token = g_sh.access;
  }
  Http::Headers h;
  if (!token.empty()) h.push_back("Authorization: Bearer " + token);
  if (contentType && *contentType) h.push_back(std::string("Content-Type: ") + contentType);
  *out = Http::Request(method, fullUrl, h, body, 6000);
}

// Peticion a la API con un reintento ante 401 (renueva y repite).
Http::Response Api(const char* method, const std::string& path,
                   const std::string& body = std::string(), const char* contentType = nullptr) {
  Http::Response r;
  ApiRequest(method, std::string(kApiBase) + path, body, contentType, &r);
  if (r.status == 401 && RefreshInternal()) {
    ApiRequest(method, std::string(kApiBase) + path, body, contentType, &r);
  }
  return r;
}

void FlagControlError(const Http::Response& r) {
  if (r.status == 403) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.premiumBlocked = true;
    g_sh.lastError = "Spotify Premium es necesario para controlar la reproduccion";
  } else if (r.status == 404) {
    SetError("no hay ningun dispositivo de Spotify activo (abre la app y reproduce algo)");
  } else if (!r.Ok() && r.status != 204) {
    char b[64];
    snprintf(b, sizeof(b), "Spotify: error %d", r.status);
    SetError(b);
  }
}

void DoPlayPause(bool play) {
  FlagControlError(Api("PUT", play ? "/me/player/play" : "/me/player/pause"));
  g_lastPoll = 0;   // re-sondea ya para refrescar el estado
}

void DoPlay(bool isRetry = false) {
  Http::Response r = Api("PUT", "/me/player/play");
  if (r.status == 404) {
    // Sin dispositivo activo: transfiere al primero disponible y reintenta.
    const Http::Response dv = Api("GET", "/me/player/devices");
    std::string id;
    Json::Str(Json::RawValue(std::string_view(dv.body), "devices"), "id", &id);
    if (!id.empty()) {
      Api("PUT", "/me/player",
          std::string("{\"device_ids\":[\"") + id + "\"],\"play\":true}", "application/json");
      r = Api("PUT", "/me/player/play");
    } else if (isRetry) {
      // El reintento tras abrir la app tampoco encontro dispositivo.
      SetError("Spotify no tiene ningun dispositivo activo (inicia sesion en la app)");
      g_lastPoll = 0;
      return;
    } else if (g_autoOpen.load()) {
      // No habia app abierta: la lanzamos nosotros y reintentamos solos.
      ShellExecuteW(nullptr, L"open", L"spotify:", nullptr, nullptr, SW_SHOWNORMAL);
      SetError("Abriendo Spotify; la musica arrancara en unos segundos");
      g_retryPlayAt = GetTickCount64() + 5000;
      return;
    }
  }
  FlagControlError(r);
  g_lastPoll = 0;
}

void DoSeek(long long ms) {
  if (ms < 0) ms = 0;
  char path[64];
  snprintf(path, sizeof(path), "/me/player/seek?position_ms=%lld", ms);
  FlagControlError(Api("PUT", path));
  g_lastPoll = 0;
}

// Volumen con debounce: la UI solo escribe el valor deseado; el worker lo
// envia como maximo cada 250 ms (evita inundar la API mientras se arrastra).
void MaybeSendVolume() {
  int want = -1;
  {
    std::lock_guard<std::mutex> lk(g_mx);
    want = g_sh.pendingVolume;
    if (want < 0 || want == g_sh.lastVolumeSentValue) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_sh.lastVolumeSent < 250) return;
    g_sh.lastVolumeSent = now;
    g_sh.lastVolumeSentValue = want;
  }
  char path[64];
  snprintf(path, sizeof(path), "/me/player/volume?volume_percent=%d", want);
  FlagControlError(Api("PUT", path));
}

// ---------------------------------------------------------------------------
// Portada (descarga + decodificacion WIC en el worker) y sondeo periodico
// ---------------------------------------------------------------------------
void DownloadCover(const std::string& url) {
  const Http::Response r = Http::Request("GET", url, {}, "", 8000, 4u * 1024u * 1024u);
  if (!r.Ok() || r.body.empty()) return;
  int w = 0, h = 0;
  std::vector<unsigned char> rgba;
  std::string err;
  if (!ImageDecode::FromMemory(r.body, &w, &h, &rgba, &err)) return;
  if (w <= 0 || h <= 0 || rgba.empty()) return;
  std::lock_guard<std::mutex> lk(g_mx);
  g_sh.coverRgba = std::move(rgba);
  g_sh.coverW = w;
  g_sh.coverH = h;
  ++g_sh.coverVersion;
}

void DoPoll() {
  bool needRefresh = false;
  {
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_sh.hasAccess) return;
    needRefresh = g_sh.expiresAt != 0 && GetTickCount64() + 60000 >= g_sh.expiresAt;
  }
  if (needRefresh && !RefreshInternal()) return;

  Http::Response r;
  ApiRequest("GET", std::string(kApiBase) + "/me/player", "", nullptr, &r);
  if (r.status == 401 && RefreshInternal()) {
    ApiRequest("GET", std::string(kApiBase) + "/me/player", "", nullptr, &r);
  }
  if (r.status == 204 || (r.status == 200 && r.body.empty())) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.hasTrack = false;
    g_sh.playing = false;
    g_sh.progressMs = 0;
    g_sh.durationMs = 0;
    g_sh.lastError.clear();
    return;
  }
  if (!r.Ok()) {
    if (r.status != 0) {
      char b[64];
      snprintf(b, sizeof(b), "API de Spotify: error %d", r.status);
      SetError(b);
    } else {
      SetError(r.error.empty() ? "sin conexion con Spotify" : r.error);
    }
    return;
  }

  const std::string_view doc(r.body);
  const std::string_view item = Json::Object(doc, "item");
  std::string title, artist, album, art, device;
  double dur = 0, prog = 0, vol = -1;
  bool playing = false, shuffle = false;
  std::string repeat = "off";
  Json::Bool(doc, "is_playing", &playing);
  Json::Num(doc, "progress_ms", &prog);
  Json::Bool(doc, "shuffle_state", &shuffle);
  Json::Str(doc, "repeat_state", &repeat);
  const bool hasItem = !item.empty();
  if (hasItem) {
    // El "name" de la PISTA es una clave de NIVEL SUPERIOR, pero el objeto
    // "album" (anidado, y alfabeticamente anterior) tambien tiene "name": un
    // Json::Str normal tomaria el nombre del ALBUM como titulo. TopLevelStr
    // solo mira las claves del nivel raiz del item.
    Json::TopLevelStr(item, "name", &title);
    if (title.empty()) Json::Str(item, "name", &title);   // red de seguridad
    Json::Num(item, "duration_ms", &dur);
    Json::Str(Json::RawValue(item, "artists"), "name", &artist);
    const std::string_view alb = Json::Object(item, "album");
    Json::Str(alb, "name", &album);
    Json::Str(Json::RawValue(alb, "images"), "url", &art);
  }
  const std::string_view dev = Json::Object(doc, "device");
  if (!dev.empty()) {
    Json::Str(dev, "name", &device);
    Json::Num(dev, "volume_percent", &vol);
  }

  std::string artToDownload;
  {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.hasTrack = hasItem;
    g_sh.playing = playing;
    g_sh.progressMs = (long long)prog;
    g_sh.durationMs = (long long)dur;
    g_sh.progressStamp = GetTickCount64();
    if (hasItem) {
      g_sh.title = title;
      g_sh.artist = artist;
      g_sh.album = album;
      if (art != g_sh.artUrl) {
        g_sh.artUrl = art;
        artToDownload = art;
      }
    }
    g_sh.device = device;
    g_sh.shuffleOn = shuffle;
    g_sh.repeatMode = (repeat == "track") ? 2 : (repeat == "context") ? 1 : 0;
    if (vol >= 0 && vol <= 100) g_sh.volumePct = (int)vol;
    g_sh.lastError.clear();
    g_sh.premiumBlocked = false;
  }
  if (!artToDownload.empty()) DownloadCover(artToDownload);
}

// ---------------------------------------------------------------------------
// Letra sincronizada desde LRCLIB (API abierta, sin clave): primero por datos
// exactos de la pista y, si no hay, una busqueda por titulo+artista. El texto
// LRC crudo lo parsea el motor de letras de Music en el hilo del render.
// ---------------------------------------------------------------------------
void DoFetchLyrics(const std::string& artist, const std::string& title,
                   const std::string& album, long long durationMs) {
  if (title.empty()) return;
  std::string lrc;
  const long long secs = durationMs > 500 ? (durationMs + 500) / 1000 : 0;
  std::string url = std::string("https://lrclib.net/api/get?artist_name=") + UrlEnc(artist) +
                    "&track_name=" + UrlEnc(title);
  if (!album.empty()) url += "&album_name=" + UrlEnc(album);
  if (secs > 0) url += "&duration=" + std::to_string(secs);
  Http::Response r = Http::Request("GET", url, {}, "", 8000, 1u * 1024u * 1024u);
  if (r.Ok()) Json::Str(r.body, "syncedLyrics", &lrc);
  if (lrc == "null") lrc.clear();
  if (lrc.empty()) {
    // Busqueda: el array trae varios resultados y el primero puede no tener
    // "syncedLyrics" (o ser null). Se recorre cada aparicion de la clave hasta
    // encontrar una letra REAL (asi la letra es la exacta de la pista).
    const std::string surl = std::string("https://lrclib.net/api/search?track_name=") +
                             UrlEnc(title) + "&artist_name=" + UrlEnc(artist);
    const Http::Response r2 = Http::Request("GET", surl, {}, "", 8000, 1u * 1024u * 1024u);
    if (r2.Ok()) {
      const std::string_view body(r2.body);
      size_t from = 0;
      while (lrc.empty() && from < body.size()) {
        const size_t pos = body.find("\"syncedLyrics\"", from);
        if (pos == std::string_view::npos) break;
        std::string cand;
        if (Json::Str(body.substr(pos), "syncedLyrics", &cand) && cand != "null") lrc = cand;
        from = pos + 15;   // tras la clave, busca la siguiente coincidencia
      }
    }
    if (lrc == "null") lrc.clear();
  }
  std::lock_guard<std::mutex> lk(g_mx);
  g_lyricsText = lrc;
  g_lyricsKey = artist + "\x1f" + title;   // el render valida antes de aplicar
  g_lyricsReady = true;
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Lista del contexto (album/playlist/cola) para el modal + miniaturas 64px
// ---------------------------------------------------------------------------
// Elementos de PRIMER nivel de un array JSON [ ... ] (objetos crudos). El
// parser minimo no recorre arrays: esto corta por las comas que caen a
// profundidad 0 respetando cadenas y anidamiento.
std::vector<std::string_view> ArrayElems(std::string_view arr) {
  std::vector<std::string_view> out;
  if (arr.size() < 2 || arr.front() != '[') return out;
  int depth = 0;
  bool inStr = false;
  size_t start = 1;
  auto push = [&](size_t from, size_t to) {
    while (from < to &&
           (arr[from] == ' ' || arr[from] == '\t' || arr[from] == '\n' || arr[from] == '\r')) {
      ++from;
    }
    while (to > from && (arr[to - 1] == ' ' || arr[to - 1] == '\t' || arr[to - 1] == '\n' ||
                         arr[to - 1] == '\r')) {
      --to;
    }
    if (to > from) out.push_back(arr.substr(from, to - from));
  };
  for (size_t i = 1; i < arr.size(); ++i) {
    const char c = arr[i];
    if (inStr) {
      if (c == '\\') ++i;
      else if (c == '"') inStr = false;
      continue;
    }
    if (c == '"') inStr = true;
    else if (c == '{' || c == '[') ++depth;
    else if (c == '}') --depth;
    else if (c == ']') {
      if (depth == 0) { push(start, i); break; }
      --depth;
    } else if (c == ',' && depth == 0) {
      push(start, i);
      start = i + 1;
    }
  }
  return out;
}

// URL MAS PEQUENA del array "images" (Spotify lo ordena de mayor a menor; la
// ultima entrada es la de 64px, la que usan las filas de la lista).
std::string SmallImageUrl(std::string_view imagesArr) {
  size_t at = 0, last = std::string_view::npos;
  while (true) {
    const size_t k = imagesArr.find("\"url\"", at);
    if (k == std::string_view::npos) break;
    last = k;
    at = k + 5;
  }
  if (last == std::string_view::npos) return {};
  std::string url;
  Json::Str(imagesArr.substr(last), "url", &url);
  return url;
}

// Pista de un TrackObject (cola/playlist) a fila de la lista. `fallbackArt`
// cubre los tracks de un album (que no repiten su propia portada); con el
// vacio se toma la imagen de su album.
bool TrackFromJson(std::string_view item, const std::string& fallbackArt, ContextTrack* out) {
  if (item.empty() || out == nullptr) return false;
  Json::TopLevelStr(item, "name", &out->title);
  Json::TopLevelStr(item, "uri", &out->uri);
  Json::Str(Json::RawValue(item, "artists"), "name", &out->artist);
  double dur = 0;
  if (Json::Num(item, "duration_ms", &dur) && dur > 0) out->durationMs = (long long)dur;
  out->thumbUrl = fallbackArt.empty()
                      ? SmallImageUrl(Json::RawValue(Json::Object(item, "album"), "images"))
                      : fallbackArt;
  return !out->title.empty() && !out->uri.empty();
}

// ---------------------------------------------------------------------------
// Lista del contexto: fuente del modal (album/playlist/cola) y su transporte
// ---------------------------------------------------------------------------
void DoFetchContext() {
  {
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_sh.hasAccess) {
      g_sh.ctx = ContextList{};
      return;
    }
  }
  Http::Response r = Api("GET", "/me/player");
  if (r.status == 204 || (r.status == 200 && r.body.empty())) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.ctx = ContextList{};
    return;
  }
  if (!r.Ok()) return;   // el sondeo ya reporta los errores de la API

  std::string ctxUri, curUri;
  {
    const std::string_view doc(r.body);
    Json::Str(Json::Object(doc, "context"), "uri", &ctxUri);
    Json::TopLevelStr(Json::Object(doc, "item"), "uri", &curUri);
  }
  // Tipo del contexto ("spotify:album:ID" / "spotify:playlist:ID").
  int kind = 0;
  std::string id;
  {
    const size_t c1 = ctxUri.find(':');
    const size_t c2 = (c1 == std::string::npos) ? std::string::npos : ctxUri.find(':', c1 + 1);
    if (c1 != std::string::npos && c2 != std::string::npos) {
      const std::string type = ctxUri.substr(c1 + 1, c2 - c1 - 1);
      id = ctxUri.substr(c2 + 1);
      if (type == "album") kind = 1;
      else if (type == "playlist") kind = 2;
    }
  }

  ContextList out;
  out.contextUri = ctxUri;
  out.currentUri = curUri;
  if (kind == 1 && !id.empty()) {
    // Album en reproduccion: sus pistas + la portada del album para todas.
    const Http::Response ar = Api("GET", "/albums/" + id);
    if (ar.Ok()) {
      const std::string_view doc(ar.body);
      Json::TopLevelStr(doc, "name", &out.label);
      const std::string art = SmallImageUrl(Json::RawValue(doc, "images"));
      const std::string_view items = Json::RawValue(Json::Object(doc, "tracks"), "items");
      for (const std::string_view el : ArrayElems(items)) {
        ContextTrack t;
        if (TrackFromJson(el, art, &t)) out.items.push_back(std::move(t));
      }
      out.kind = 1;
    }
  } else if (kind == 2 && !id.empty()) {
    // Playlist en reproduccion: nombre + sus primeras 100 pistas.
    const Http::Response nr = Api("GET", "/playlists/" + id + "?fields=name");
    if (nr.Ok()) Json::TopLevelStr(nr.body, "name", &out.label);
    const Http::Response tr = Api("GET", "/playlists/" + id + "/tracks?limit=100");
    if (tr.Ok()) {
      const std::string_view items = Json::RawValue(tr.body, "items");
      for (const std::string_view el : ArrayElems(items)) {
        const std::string_view track = Json::Object(el, "track");
        if (track.empty()) continue;   // null (locales/videos): sin objeto track
        ContextTrack t;
        if (TrackFromJson(track, std::string(), &t) &&
            t.uri.rfind("spotify:track:", 0) == 0) {
          out.items.push_back(std::move(t));
        }
      }
      out.kind = 2;
    }
  }
  if (out.items.empty()) {
    // Sin contexto con lista (artista, programa...) o fetch fallido: la COLA.
    // Su contextUri se descarta para que "reproducir" use el modo uris.
    out = ContextList{};
    out.currentUri = curUri;
    const Http::Response qr = Api("GET", "/me/player/queue");
    if (qr.Ok()) {
      const std::string_view doc(qr.body);
      const std::string_view cur = Json::Object(doc, "currently_playing");
      if (out.currentUri.empty()) Json::TopLevelStr(cur, "uri", &out.currentUri);
      ContextTrack tCur;
      if (TrackFromJson(cur, std::string(), &tCur) &&
          tCur.uri.rfind("spotify:track:", 0) == 0) {
        out.items.push_back(std::move(tCur));
      }
      for (const std::string_view el : ArrayElems(Json::RawValue(doc, "queue"))) {
        ContextTrack t;
        if (TrackFromJson(el, std::string(), &t) &&
            t.uri.rfind("spotify:track:", 0) == 0) {
          out.items.push_back(std::move(t));
        }
      }
      out.kind = 0;
    }
  }
  out.has = !out.items.empty();

  std::lock_guard<std::mutex> lk(g_mx);
  // Misma lista -> solo se refresca la pista actual (no invalida miniaturas).
  bool same = g_sh.ctx.has == out.has && g_sh.ctx.kind == out.kind &&
              g_sh.ctx.label == out.label && g_sh.ctx.contextUri == out.contextUri &&
              g_sh.ctx.items.size() == out.items.size();
  if (same) {
    for (size_t i = 0; i < out.items.size(); ++i) {
      if (g_sh.ctx.items[i].uri != out.items[i].uri) {
        same = false;
        break;
      }
    }
  }
  if (same) {
    g_sh.ctx.currentUri = out.currentUri;
  } else {
    out.version = g_sh.ctx.version + 1;
    g_sh.ctx = std::move(out);
  }
}

// Miniatura: descarga + WIC en el worker; el RGBA queda en el cache por URL.
void DoFetchThumb(const std::string& url) {
  const Http::Response r = Http::Request("GET", url, {}, "", 6000, 2u * 1024u * 1024u);
  int w = 0, h = 0;
  std::vector<unsigned char> rgba;
  std::string err;
  const bool ok = r.Ok() && !r.body.empty() &&
                  ImageDecode::FromMemory(r.body, &w, &h, &rgba, &err);
  std::lock_guard<std::mutex> lk(g_mx);
  g_sh.thumbQSet.erase(url);
  if (!ok || w <= 0 || h <= 0 || rgba.empty()) return;
  if (g_sh.thumbs.size() >= 160) g_sh.thumbs.erase(g_sh.thumbs.begin());   // FIFO
  ThumbBuf buf;
  buf.rgba = std::move(rgba);
  buf.w = w;
  buf.h = h;
  g_sh.thumbs[url] = std::move(buf);
}

void DoPlayUri(const std::string& uri) {
  if (uri.empty()) return;
  std::string ctxUri;
  std::vector<std::string> uris;
  bool hit = false;
  {
    std::lock_guard<std::mutex> lk(g_mx);
    ctxUri = g_sh.ctx.contextUri;
    for (const ContextTrack& t : g_sh.ctx.items) {
      if (t.uri == uri) hit = true;
      if (hit) uris.push_back(t.uri);
    }
    if (hit) g_sh.ctx.currentUri = uri;   // resaltado al instante
  }
  if (!hit) return;   // lista obsoleta: el proximo fetch la corrige
  Http::Response r;
  if (!ctxUri.empty()) {
    // Album/playlist: reanuda el MISMO contexto con offset en la pista.
    r = Api("PUT", "/me/player/play",
            std::string("{\"context_uri\":\"") + ctxUri +
                "\",\"offset\":{\"uri\":\"" + uri + "\"}}",
            "application/json");
  } else {
    // Cola: reemplazala por lo elegido y lo que venia despues.
    std::string body = "{\"uris\":[";
    for (size_t i = 0; i < uris.size(); ++i) {
      if (i != 0) body += ',';
      body += '"';
      body += uris[i];
      body += '"';
    }
    body += "]}";
    r = Api("PUT", "/me/player/play", body, "application/json");
  }
  FlagControlError(r);
  g_lastPoll = 0;
}

// Worker: un hilo con cola de comandos + sondeo periodico + volumen pendiente
// ---------------------------------------------------------------------------
void WorkerFn() {
  for (;;) {
    std::deque<Cmd> batch;
    {
      std::unique_lock<std::mutex> lk(g_qMx);
      g_qCv.wait_for(lk, std::chrono::milliseconds(120),
                     []() { return g_quit || !g_q.empty(); });
      if (g_quit) break;
      batch.swap(g_q);
    }
    for (Cmd& c : batch) {
      bool playingNow = false;
      {
        std::lock_guard<std::mutex> lk(g_mx);
        playingNow = g_sh.playing;
      }
      switch (c.kind) {
      case Cmd::Kind::Exchange: DoExchange(c.a, c.b, c.text); break;
      case Cmd::Kind::Refresh: RefreshInternal(); break;
      case Cmd::Kind::FetchLyrics: DoFetchLyrics(c.a, c.b, c.text, c.n); break;
      case Cmd::Kind::FetchContext: DoFetchContext(); break;
      case Cmd::Kind::PlayUri: DoPlayUri(c.text); break;
      case Cmd::Kind::TogglePlay:
        if (playingNow) DoPlayPause(false);
        else DoPlay();
        break;
      case Cmd::Kind::Pause: DoPlayPause(false); break;
      case Cmd::Kind::Play: DoPlay(); break;
      case Cmd::Kind::Next:
        FlagControlError(Api("POST", "/me/player/next"));
        g_lastPoll = 0;
        break;
      case Cmd::Kind::Prev:
        FlagControlError(Api("POST", "/me/player/previous"));
        g_lastPoll = 0;
        break;
      case Cmd::Kind::Seek: DoSeek(c.n); break;
      case Cmd::Kind::Shuffle:
        FlagControlError(Api("PUT", c.n ? "/me/player/shuffle?state=true"
                                        : "/me/player/shuffle?state=false"));
        g_lastPoll = 0;
        break;
      case Cmd::Kind::Repeat: {
        const char* st = (c.n == 2) ? "track" : (c.n == 1) ? "context" : "off";
        FlagControlError(Api("PUT", std::string("/me/player/repeat?state=") + st));
        g_lastPoll = 0;
        break;
      }
      }
    }
    MaybeSendVolume();
    // Miniaturas de la lista: hasta 3 por vuelta (descarga + WIC); el resto
    // espera a las vueltas siguientes para no retrasar el sondeo.
    for (int ti = 0; ti < 3; ++ti) {
      std::string url;
      {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_sh.thumbQ.empty()) break;
        url = std::move(g_sh.thumbQ.front());
        g_sh.thumbQ.pop_front();
      }
      DoFetchThumb(url);
    }
    // Reintento del "reproducir" mientras la app de Spotify termina de abrir.
    if (g_retryPlayAt != 0 && GetTickCount64() >= g_retryPlayAt) {
      g_retryPlayAt = 0;
      DoPlay(true);
    }
    bool linked = false;
    {
      std::lock_guard<std::mutex> lk(g_mx);
      linked = g_sh.hasAccess;
    }
    const ULONGLONG now = GetTickCount64();
    if (linked && now - g_lastPoll >= 1500) {
      g_lastPoll = now;
      DoPoll();
    } else if (!linked && now - g_lastLocal >= 1500) {
      // Sin sesion de API: se sondea la app de escritorio (deteccion local).
      g_lastLocal = now;
      DoLocalDetect();
    }
  }
}

void StartWorker() {
  bool expected = false;
  if (g_workerStarted.compare_exchange_strong(expected, true)) {
    g_worker = std::thread(WorkerFn);
  }
}

} // namespace

// ---------------------------------------------------------------------------
// API publica
// ---------------------------------------------------------------------------
void Configure(const std::string& clientId, const std::string& refreshTokenEnc) {
  StartWorker();
  bool startRefresh = false;
  {
    std::lock_guard<std::mutex> lk(g_mx);
    const bool cidChanged = (clientId != g_clientId);
    g_clientId = clientId;
    if (refreshTokenEnc != g_cfgRefreshEnc || cidChanged) {
      g_cfgRefreshEnc = refreshTokenEnc;
      if (refreshTokenEnc.empty()) {
        // La UI desvinculo la cuenta: olvida la sesion en memoria.
        g_sh.access.clear();
        g_sh.refresh.clear();
        g_sh.hasAccess = false;
        g_sh.premiumBlocked = false;
        g_sh.lastError.clear();
      } else {
        std::string refresh;
        if (UnprotectB64(refreshTokenEnc, &refresh) && !refresh.empty()) {
          g_sh.refresh = refresh;
          startRefresh = true;
        }
      }
    }
  }
  if (startRefresh) {
    Cmd c;
    c.kind = Cmd::Kind::Refresh;
    Enqueue(c);
  }
}

void BeginConnect(const std::string& clientId) {
  if (g_link == Link::Waiting || g_link == Link::Exchanging) return;
  if (clientId.empty()) return;
  StopServer();
  {
    std::lock_guard<std::mutex> lk(g_authMx);
    g_authCode.clear();
    g_authError.clear();
  }
  {
    std::lock_guard<std::mutex> lk(g_mx);
    g_sh.exchangeDone = false;
    g_sh.exchangeOk = false;
    g_sh.exchangeErr.clear();
  }
  g_serverStop.store(false);
  g_linkVerifier = RandomToken(64);
  g_linkClientId = clientId;
  g_serverThread = std::thread(ServerThreadFn);
  // Espera corta a que el puerto este escuchando antes de abrir el navegador.
  for (int i = 0; i < 80 && g_listenSocket.load() == INVALID_SOCKET; ++i) {
    {
      std::lock_guard<std::mutex> lk(g_authMx);
      if (!g_authError.empty()) break;
    }
    Sleep(25);
  }
  {
    std::lock_guard<std::mutex> lk(g_authMx);
    if (!g_authError.empty()) {
      g_link = Link::Failed;
      g_linkError = g_authError;
      StopServer();
      return;
    }
  }
  if (g_listenSocket.load() == INVALID_SOCKET) {
    g_link = Link::Failed;
    g_linkError = "no se pudo abrir el puerto local 8623";
    StopServer();
    return;
  }
  const std::string url =
      std::string("https://accounts.spotify.com/authorize?client_id=") + UrlEnc(clientId) +
      "&response_type=code&redirect_uri=" + UrlEnc(kRedirect) +
      "&code_challenge_method=S256&code_challenge=" + Sha256B64Url(g_linkVerifier) +
      "&scope=" + UrlEnc(kScopes);
  const std::wstring wurl = Http::Widen(url);
  ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  g_link = Link::Waiting;
  g_linkSince = GetTickCount64();
}

void Disconnect() {
  StopServer();
  g_link = Link::None;
  g_linkError.clear();
  std::lock_guard<std::mutex> lk(g_mx);
  g_sh.access.clear();
  g_sh.refresh.clear();
  g_sh.hasAccess = false;
  g_sh.hasTrack = false;
  g_sh.playing = false;
  g_sh.premiumBlocked = false;
  g_sh.lastError.clear();
  g_sh.newRefreshPending = false;
  g_sh.newRefreshEnc.clear();
  g_cfgRefreshEnc.clear();
  g_lyricsText.clear();
  g_lyricsReady = false;
  g_lyricsKey.clear();
  g_lyricsAskKey.clear();
  g_sh.ctx = ContextList{};
  g_sh.thumbs.clear();
  g_sh.thumbQ.clear();
  g_sh.thumbQSet.clear();
}

void Update() {
  StartWorker();
  const ULONGLONG now = GetTickCount64();
  if (g_link == Link::Waiting) {
    std::string code, err;
    {
      std::lock_guard<std::mutex> lk(g_authMx);
      code = g_authCode;
      err = g_authError;
    }
    if (!code.empty()) {
      g_link = Link::Exchanging;
      Cmd c;
      c.kind = Cmd::Kind::Exchange;
      c.a = code;
      c.b = g_linkVerifier;
      c.text = g_linkClientId;
      Enqueue(c);
    } else if (!err.empty()) {
      g_link = Link::Failed;
      g_linkError = err;
      StopServer();
    } else if (now - g_linkSince > 180000) {
      g_link = Link::Failed;
      g_linkError = "tiempo de espera agotado; reintenta la conexion";
      StopServer();
    }
  } else if (g_link == Link::Exchanging) {
    bool done = false, ok = false;
    std::string err;
    {
      std::lock_guard<std::mutex> lk(g_mx);
      done = g_sh.exchangeDone;
      ok = g_sh.exchangeOk;
      err = g_sh.exchangeErr;
    }
    if (done) {
      g_link = ok ? Link::Linked : Link::Failed;
      if (!ok) g_linkError = err.empty() ? "no se pudo completar la conexion" : err;
      StopServer();
    }
  }
}

Snapshot Get() {
  Snapshot s;
  bool hasAccess = false;
  {
    std::lock_guard<std::mutex> lk(g_mx);
    hasAccess = g_sh.hasAccess;
    s.linked = hasAccess || g_link == Link::Exchanging ||
               (!g_cfgRefreshEnc.empty() && g_link != Link::Failed);
    s.desktop = g_sh.localDetected;
    s.hasTrack = g_sh.hasTrack;
    s.playing = g_sh.playing;
    s.durationMs = g_sh.durationMs;
    long long pos = g_sh.progressMs;
    if (g_sh.playing && g_sh.progressStamp != 0) {
      pos += (long long)(GetTickCount64() - g_sh.progressStamp);
    }
    if (s.durationMs > 0 && pos > s.durationMs) pos = s.durationMs;
    s.positionMs = pos;
    s.title = g_sh.title;
    s.artist = g_sh.artist;
    s.album = g_sh.album;
    s.device = g_sh.device;
    s.shuffleOn = g_sh.shuffleOn;
    s.repeatMode = g_sh.repeatMode;
    s.volumePct = g_sh.volumePct;
    s.lastError = g_sh.lastError;
    s.premiumBlocked = g_sh.premiumBlocked;
  }
  s.waitingBrowser = (g_link == Link::Waiting);
  if (g_link == Link::Waiting) s.status = "Conectando: completa el acceso en el navegador";
  else if (g_link == Link::Exchanging) s.status = "Conectando sesion...";
  else if (g_link == Link::Failed) s.status = g_linkError;
  else if (s.linked) s.status = hasAccess ? "Conectado" : "Reconectando sesion...";
  else if (s.desktop) s.status = "Reproduciendo en la app de Spotify";
  else s.status = "Esperando a la app de Spotify";
  return s;
}

const char* DefaultClientId() { return kEmbeddedClientId; }

bool ConsumeNewRefreshToken(std::string* encOut) {
  std::lock_guard<std::mutex> lk(g_mx);
  if (!g_sh.newRefreshPending) return false;
  g_sh.newRefreshPending = false;
  if (encOut) *encOut = g_sh.newRefreshEnc;
  return true;
}

void TogglePlay() {
  StartWorker();
  Cmd c;
  c.kind = Cmd::Kind::TogglePlay;
  Enqueue(c);
}

void Next() {
  StartWorker();
  Cmd c;
  c.kind = Cmd::Kind::Next;
  Enqueue(c);
}

void Prev() {
  StartWorker();
  Cmd c;
  c.kind = Cmd::Kind::Prev;
  Enqueue(c);
}

void Seek(long long ms) {
  StartWorker();
  Cmd c;
  c.kind = Cmd::Kind::Seek;
  c.n = ms;
  Enqueue(c);
}

void SetVolume(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  std::lock_guard<std::mutex> lk(g_mx);
  g_sh.pendingVolume = pct;
}

void SetShuffle(bool on) {
  StartWorker();
  Cmd c;
  c.kind = Cmd::Kind::Shuffle;
  c.n = on ? 1 : 0;
  Enqueue(c);
}

void SetRepeat(int mode) {
  StartWorker();
  Cmd c;
  c.kind = Cmd::Kind::Repeat;
  c.n = mode;
  Enqueue(c);
}

void OpenApp() {
  ShellExecuteW(nullptr, L"open", L"spotify:", nullptr, nullptr, SW_SHOWNORMAL);
}

void SetAutoOpen(bool on) { g_autoOpen.store(on); }

void RequestContext() {
  if (!g_workerStarted.load()) return;   // sin worker no hay red
  Cmd c;
  c.kind = Cmd::Kind::FetchContext;
  Enqueue(c);
}

ContextList GetContext() {
  std::lock_guard<std::mutex> lk(g_mx);
  return g_sh.ctx;
}

void PlayContextTrack(const std::string& uri) {
  if (uri.empty()) return;
  StartWorker();
  Cmd c;
  c.kind = Cmd::Kind::PlayUri;
  c.text = uri;
  Enqueue(c);
}

void RequestThumb(const std::string& url) {
  if (url.empty()) return;
  std::lock_guard<std::mutex> lk(g_mx);
  if (g_sh.thumbs.count(url) != 0 || g_sh.thumbQSet.count(url) != 0) return;
  g_sh.thumbQSet.insert(url);
  g_sh.thumbQ.push_back(url);
}

bool TakeThumb(const std::string& url, std::vector<unsigned char>* rgba, int* w, int* h) {
  std::lock_guard<std::mutex> lk(g_mx);
  const auto it = g_sh.thumbs.find(url);
  if (it == g_sh.thumbs.end()) return false;
  if (rgba) *rgba = it->second.rgba;
  if (w) *w = it->second.w;
  if (h) *h = it->second.h;
  return true;
}

void RequestLyrics(const std::string& artist, const std::string& title,
                   const std::string& album, long long durationMs) {
  if (title.empty()) return;
  const std::string key = artist + "\x1f" + title;
  if (key == g_lyricsAskKey) return;   // ya pedida (o en vuelo): sin spam
  g_lyricsAskKey = key;
  StartWorker();
  Cmd c;
  c.kind = Cmd::Kind::FetchLyrics;
  c.a = artist;
  c.b = title;
  c.text = album;
  c.n = durationMs;
  Enqueue(c);
}

bool TakeFetchedLyrics(std::string* lrcOut, std::string* keyOut) {
  std::lock_guard<std::mutex> lk(g_mx);
  if (!g_lyricsReady) return false;
  g_lyricsReady = false;
  if (lrcOut) *lrcOut = g_lyricsText;
  if (keyOut) *keyOut = g_lyricsKey;
  return true;
}

unsigned CoverVersion() {
  std::lock_guard<std::mutex> lk(g_mx);
  return g_sh.coverVersion;
}

bool TakeCover(std::vector<unsigned char>* rgba, int* w, int* h) {
  std::lock_guard<std::mutex> lk(g_mx);
  if (g_sh.coverRgba.empty()) return false;
  if (rgba) *rgba = std::move(g_sh.coverRgba);
  if (w) *w = g_sh.coverW;
  if (h) *h = g_sh.coverH;
  g_sh.coverW = 0;
  g_sh.coverH = 0;
  return true;
}

void Shutdown() {
  StopServer();
  {
    std::lock_guard<std::mutex> lk(g_qMx);
    g_quit = true;
  }
  g_qCv.notify_all();
  if (g_worker.joinable()) g_worker.join();
}

} // namespace Spotify
