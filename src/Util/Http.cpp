#include "Util/Http.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

#pragma comment(lib, "winhttp.lib")

namespace Http {
namespace {

const char* kUserAgent = "Cloud Client/1.0";
const size_t kDefaultMaxBytes = 4u * 1024u * 1024u;

// --- Estado del trabajo asincrono (uno solo en vuelo) ----------------------
std::mutex g_mtx;
Response g_result;                 // ultimo resultado terminado
bool g_hasResult = false;          // hay resultado sin recoger
std::atomic<bool> g_busy{false};
std::thread g_worker;

struct RequestJob {
  std::string method;
  std::string url;
  Headers headers;
  std::string body;
  int timeoutMs = 12000;
  size_t maxBytes = kDefaultMaxBytes;
};

void Finish(Response&& r) {
  {
    std::lock_guard<std::mutex> lock(g_mtx);
    g_result = std::move(r);
    g_hasResult = true;
  }
  g_busy.store(false);
}

}  // namespace

std::wstring Widen(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring out((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), (int)utf8.size(), &out[0], n);
  return out;
}

std::string Narrow(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), (int)wide.size(), nullptr, 0,
                                    nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), (int)wide.size(), &out[0], n, nullptr, nullptr);
  return out;
}

Response Request(const char* method, const std::string& url, const Headers& headers,
                 const std::string& body, int timeoutMs, size_t maxBytes) {
  Response r;
  if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) {
    r.error = "URL invalida";
    return r;
  }
  if (!maxBytes) maxBytes = kDefaultMaxBytes;

  const std::wstring wurl = Widen(url);
  const std::wstring wmethod = Widen(method ? method : "GET");

  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  wchar_t host[256] = L"";
  wchar_t path[2048] = L"";
  uc.lpszHostName = host;
  uc.dwHostNameLength = 255;
  uc.lpszUrlPath = path;
  uc.dwUrlPathLength = 2047;
  if (!WinHttpCrackUrl(wurl.c_str(), (DWORD)wurl.size(), 0, &uc)) {
    r.error = "URL no analizable";
    return r;
  }
  const bool secure = (uc.nScheme == INTERNET_SCHEME_HTTPS);

  HINTERNET ses = WinHttpOpen(Widen(kUserAgent).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!ses) {
    r.error = "WinHttpOpen fallo";
    return r;
  }
  WinHttpSetTimeouts(ses, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

  HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
  HINTERNET req = nullptr;
  if (con) {
    req = WinHttpOpenRequest(con, wmethod.c_str(), path, nullptr, WINHTTP_NO_REFERER,
                             WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
  }
  if (!req) {
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    r.error = "no se pudo abrir la peticion";
    return r;
  }

  // Cabeceras: el User-Agent se anade solo si el llamante no trajo el suyo.
  std::wstring whdr;
  bool hasUA = false;
  for (const std::string& h : headers) {
    if (h.empty()) continue;
    if (_strnicmp(h.c_str(), "user-agent", 10) == 0) hasUA = true;
    whdr += Widen(h);
    whdr += L"\r\n";
  }
  if (!hasUA) {
    whdr += Widen(std::string("User-Agent: ") + kUserAgent);
    whdr += L"\r\n";
  }

  const DWORD bodyLen = (DWORD)body.size();
  BOOL ok = WinHttpSendRequest(req, whdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : whdr.c_str(),
                               whdr.empty() ? 0 : (DWORD)-1L,
                               bodyLen ? (LPVOID)body.data() : WINHTTP_NO_REQUEST_DATA, bodyLen,
                               bodyLen, 0);
  if (ok) ok = WinHttpReceiveResponse(req, nullptr);
  if (ok) {
    DWORD status = 0, slen = sizeof(status);
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
    r.status = (int)status;
    std::string data;
    for (;;) {
      DWORD avail = 0;
      if (!WinHttpQueryDataAvailable(req, &avail) || !avail) break;
      if (data.size() >= maxBytes) break;
      const DWORD want = (DWORD)((std::min)((size_t)avail, maxBytes - data.size()));
      const size_t at = data.size();
      data.resize(at + want);
      DWORD got = 0;
      if (!WinHttpReadData(req, &data[at], want, &got) || !got) {
        data.resize(at);
        break;
      }
      data.resize(at + got);
    }
    r.body = std::move(data);
  } else {
    char buf[64];
    snprintf(buf, sizeof(buf), "fallo de red (%lu)", (unsigned long)GetLastError());
    r.error = buf;
  }

  WinHttpCloseHandle(req);
  WinHttpCloseHandle(con);
  WinHttpCloseHandle(ses);
  return r;
}

// ---------------------------------------------------------------------------
// Asincrono: UN trabajo en vuelo. La interfaz llama a Start() y consulta
// Poll() en cada frame; el hilo de trabajo nunca toca ImGui ni el juego.
// ---------------------------------------------------------------------------
bool Start(const char* method, const std::string& url, const Headers& headers,
           const std::string& body, int timeoutMs, size_t maxBytes) {
  if (g_busy.exchange(true)) return false;          // ya hay uno en vuelo
  if (g_worker.joinable()) g_worker.join();         // recoge el anterior
  {
    std::lock_guard<std::mutex> lock(g_mtx);
    g_hasResult = false;
    g_result = Response{};
  }
  RequestJob job;
  job.method = method ? method : "GET";
  job.url = url;
  job.headers = headers;
  job.body = body;
  job.timeoutMs = timeoutMs;
  job.maxBytes = maxBytes ? maxBytes : kDefaultMaxBytes;
  g_worker = std::thread([job]() {
    Response r = Request(job.method.c_str(), job.url, job.headers, job.body, job.timeoutMs,
                         job.maxBytes);
    Finish(std::move(r));
  });
  return true;
}

bool Poll(Response* out) {
  if (g_busy.load()) return false;
  {
    std::lock_guard<std::mutex> lock(g_mtx);
    if (!g_hasResult) return false;
    if (out) *out = g_result;
    g_hasResult = false;
  }
  if (g_worker.joinable()) g_worker.join();
  return true;
}

bool Busy() { return g_busy.load(); }

void WaitIdle(int timeoutMs) {
  const DWORD start = GetTickCount();
  while (g_busy.load() && (int)(GetTickCount() - start) < timeoutMs) Sleep(10);
  if (g_worker.joinable()) g_worker.join();
}

}  // namespace Http
