#include "Media/Rewind.h"
#include "Util/Config.h"
#include "Util/ImageDecode.h"
#include "Render/HUD.h"
#include "Util/Sound.h"
#include "JNI_Bridge.h"

#include <windows.h>
#include <shellapi.h>
#include <GL/gl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../../thirdparty/stb/stb_image_write.h"

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace Rewind {
namespace {

// ---------------------------------------------------------------------------
// Estado interno (todo bajo g_m salvo atomicos).
// ---------------------------------------------------------------------------
std::mutex g_m;
std::deque<Frame> g_buf;          // ring buffer (JPEG + instante)
double g_bufBytes = 0.0;
constexpr double kMaxBufferBytes = 256.0 * 1024.0 * 1024.0;

struct Pending {
  std::vector<unsigned char> rgb; // RGB, fila 0 = ARRIBA (como sale de GL)
  int w = 0, h = 0;
  int quality = 80;
  int targetH = 720;
  double t = 0.0;
  double keepSecs = 60.0;
};
std::deque<Pending> g_q;
std::condition_variable g_cv;
bool g_workerOn = false;

std::atomic<bool> g_wantRec{ false };
std::atomic<bool> g_wantClip{ false };
std::atomic<bool> g_wantShot{ false };
std::atomic<double> g_shotAt{ 0.0 };   // instante del ultimo WantShot (expira)

bool g_rec = false;
double g_recStart = 0.0;
double g_lastWriteMs = 0.0;

double Now() { return (double)GetTickCount64() / 1000.0; }

// stb v1.16 no trae jpg_to_mem: se codifica via callback a un vector.
void JpgWriteCb(void* ctx, void* data, int size) {
  auto* o = (std::vector<unsigned char>*)ctx;
  const unsigned char* p = (const unsigned char*)data;
  o->insert(o->end(), p, p + size);
}
bool EncodeJpg(const unsigned char* rgb, int w, int h, int q,
               std::vector<unsigned char>& out) {
  out.clear();
  return stbi_write_jpg_to_func(JpgWriteCb, &out, w, h, 3, rgb, q) != 0 && !out.empty();
}

// De YAGNI no hay audio: solo video.

// Downscale box-filter RGB top-down -> top-down.
void Downscale(const unsigned char* src, int sw, int sh,
               std::vector<unsigned char>& dst, int dw, int dh) {
  dst.resize((size_t)dw * dh * 3);
  for (int y = 0; y < dh; ++y) {
    const int y0 = y * sh / dh, y1 = (y + 1) * sh / dh;
    for (int x = 0; x < dw; ++x) {
      const int x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
      long r = 0, g = 0, b = 0, n = 0;
      for (int yy = y0; yy < y1; ++yy) {
        for (int xx = x0; xx < x1; ++xx) {
          const size_t o = ((size_t)yy * sw + xx) * 3;
          r += src[o]; g += src[o + 1]; b += src[o + 2]; ++n;
        }
      }
      if (!n) n = 1;
      const size_t o = ((size_t)y * dw + x) * 3;
      dst[o] = (unsigned char)(r / n);
      dst[o + 1] = (unsigned char)(g / n);
      dst[o + 2] = (unsigned char)(b / n);
    }
  }
}

int TargetH(const Settings& s) {
  if (s.rewindRes == 0) return 540;
  if (s.rewindRes == 2) return 1080;
  return 720;
}

void Prune(double keepSecs) {
  if (g_buf.empty()) return;
  const double newest = g_buf.back().t;
  while (!g_buf.empty() && newest - g_buf.front().t > keepSecs) {
    g_bufBytes -= (double)g_buf.front().jpeg.size();
    g_buf.pop_front();
  }
  while (!g_buf.empty() && g_bufBytes > kMaxBufferBytes) {
    g_bufBytes -= (double)g_buf.front().jpeg.size();
    g_buf.pop_front();
  }
  if (g_bufBytes < 0.0) g_bufBytes = 0.0;
}

void Worker() {
  for (;;) {
    Pending job;
    {
      std::unique_lock<std::mutex> lock(g_m);
      g_cv.wait(lock, [] { return !g_q.empty(); });
      job = std::move(g_q.front());
      g_q.pop_front();
    }
    int dw = job.w, dh = job.h;
    if (job.h > job.targetH && job.targetH > 0) {
      dh = job.targetH;
      dw = (job.w * dh) / job.h;
      if (dw < 16) dw = 16;
    }
    std::vector<unsigned char> small;
    const unsigned char* src = job.rgb.data();
    if (dw != job.w || dh != job.h) {
      Downscale(job.rgb.data(), job.w, job.h, small, dw, dh);
      src = small.data();
    }
    std::vector<unsigned char> jpg;
    if (EncodeJpg(src, dw, dh, job.quality, jpg)) {
      Frame f;
      f.jpeg = std::move(jpg);
      f.t = job.t;
      f.w = dw;
      f.h = dh;
      std::lock_guard<std::mutex> lock(g_m);
      g_bufBytes += (double)f.jpeg.size();
      g_buf.push_back(std::move(f));
      Prune(job.keepSecs);
    }
  }
}

void EnsureWorker() {
  if (g_workerOn) return;
  g_workerOn = true;
  std::thread(Worker).detach();
}

std::string Stamp() {
  const std::time_t tt = std::time(nullptr);
  struct tm lt;
  localtime_s(&lt, &tt);
  char b[32];
  snprintf(b, sizeof(b), "%04d%02d%02d_%02d%02d%02d",
           lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday,
           lt.tm_hour, lt.tm_min, lt.tm_sec);
  return b;
}

// --- AVI MJPEG (RIFF + hdrl + movi 00dc + idx1) -----------------------------
void Put32(std::vector<unsigned char>& o, unsigned v) {
  o.push_back((unsigned char)(v & 255));
  o.push_back((unsigned char)((v >> 8) & 255));
  o.push_back((unsigned char)((v >> 16) & 255));
  o.push_back((unsigned char)((v >> 24) & 255));
}
void Put16(std::vector<unsigned char>& o, unsigned v) {
  o.push_back((unsigned char)(v & 255));
  o.push_back((unsigned char)((v >> 8) & 255));
}
void PutTag(std::vector<unsigned char>& o, const char* t) {
  for (int i = 0; i < 4; ++i) o.push_back((unsigned char)t[i]);
}
void PutAt32(std::vector<unsigned char>& o, size_t pos, unsigned v) {
  o[pos] = (unsigned char)(v & 255);
  o[pos + 1] = (unsigned char)((v >> 8) & 255);
  o[pos + 2] = (unsigned char)((v >> 16) & 255);
  o[pos + 3] = (unsigned char)((v >> 24) & 255);
}

// Decodifica un JPEG del buffer a RGBA (WIC). true si salio bien.
bool DecodeJpeg(const unsigned char* jpg, size_t len, int& w, int& h,
                std::vector<unsigned char>& rgba) {
  std::string bytes((const char*)jpg, len);
  std::string err;
  return ImageDecode::FromMemory(bytes, &w, &h, &rgba, &err);
}

// Escribe frames (top-down) como AVI MJPEG bottom-up. Hilo detached.
void WriteAviFile(std::string path, std::vector<Frame> frames, int w, int h, int fps) {
  const double t0 = Now();
  std::vector<unsigned char> o;
  PutTag(o, "RIFF");
  const size_t riffSize = o.size();
  Put32(o, 0);
  PutTag(o, "AVI ");
  // hdrl
  PutTag(o, "LIST");
  const size_t hdrlSize = o.size();
  Put32(o, 0);
  PutTag(o, "hdrl");
  const int micro = 1000000 / (fps > 0 ? fps : 10);
  size_t maxJpeg = 0;
  for (const Frame& f : frames) {
    if (f.jpeg.size() > maxJpeg) maxJpeg = f.jpeg.size();
  }
  PutTag(o, "avih");
  Put32(o, 56);
  Put32(o, (unsigned)micro);                             // dwMicroSecPerFrame
  Put32(o, (unsigned)(maxJpeg * (fps > 0 ? fps : 10)));  // dwMaxBytesPerSec aprox
  Put32(o, 0);                                           // dwPaddingGranularity
  Put32(o, 0x10);                                        // dwFlags = AVIF_HASINDEX
  Put32(o, (unsigned)frames.size());                     // dwTotalFrames
  Put32(o, 0);                                           // dwInitialFrames
  Put32(o, 1);                                           // dwStreams
  Put32(o, (unsigned)maxJpeg);                           // dwSuggestedBufferSize
  Put32(o, (unsigned)w);                                 // dwWidth
  Put32(o, (unsigned)h);                                 // dwHeight
  Put32(o, 0);                                           // dwReserved[0]
  Put32(o, 0);                                           // dwReserved[1]
  Put32(o, 0);                                           // dwReserved[2]
  Put32(o, 0);                                           // dwReserved[3]
  // strl
  PutTag(o, "LIST");
  const size_t strlSize = o.size();
  Put32(o, 0);
  PutTag(o, "strl");
  PutTag(o, "strh");
  Put32(o, 64);
  PutTag(o, "vids");                                     // fccType
  PutTag(o, "MJPG");                                     // fccHandler
  Put32(o, 0);                                           // dwFlags
  Put32(o, 0);                                           // wPriority + wLanguage
  Put32(o, 0);                                           // dwInitialFrames
  Put32(o, 1);                                           // dwScale
  Put32(o, (unsigned)(fps > 0 ? fps : 10));              // dwRate
  Put32(o, 0);                                           // dwStart
  Put32(o, (unsigned)frames.size());                     // dwLength
  Put32(o, (unsigned)maxJpeg);                           // dwSuggestedBufferSize
  Put32(o, (unsigned)-1);                                // dwQuality
  Put32(o, 0);                                           // dwSampleSize
  Put32(o, 0); Put32(o, 0);                              // rcFrame left+top
  Put32(o, (unsigned)w); Put32(o, (unsigned)h);          // rcFrame right+bottom
  PutTag(o, "strf");
  Put32(o, 40);
  Put32(o, 40);
  Put32(o, (unsigned)w);
  Put32(o, (unsigned)h);                                 // >0 = bottom-up
  Put16(o, 1);
  Put16(o, 24);
  PutTag(o, "MJPG");
  Put32(o, (unsigned)(w * h * 3));
  Put32(o, 3780);
  Put32(o, 3780);
  Put32(o, 0);
  Put32(o, 0);
  PutAt32(o, strlSize, (unsigned)(o.size() - strlSize - 4));
  PutAt32(o, hdrlSize, (unsigned)(o.size() - hdrlSize - 4));
  // movi
  PutTag(o, "LIST");
  const size_t moviSize = o.size();
  Put32(o, 0);
  const size_t moviBase = o.size();
  PutTag(o, "movi");
  struct Idx { unsigned off, size; };
  std::vector<Idx> idx;
  idx.reserve(frames.size());
  for (const Frame& f : frames) {
    int jw = 0, jh = 0;
    std::vector<unsigned char> rgba;
    if (!DecodeJpeg(f.jpeg.data(), f.jpeg.size(), jw, jh, rgba) || jw != w || jh != h) continue;
    PutTag(o, "00dc");
    const size_t szPos = o.size();
    Put32(o, 0);
    const size_t dataPos = o.size();
    // JPEG top-down -> DIB bottom-up (filas invertidas, RGB). Se re-codifica
    // a JPEG (calidad 85 fija de archivo: el ajuste del menu solo afecta al
    // buffer en RAM).
    std::vector<unsigned char> flip((size_t)w * h * 3);
    for (int y = 0; y < h; ++y) {
      const unsigned char* src = rgba.data() + (size_t)(h - 1 - y) * w * 4;
      unsigned char* dst = flip.data() + (size_t)y * w * 3;
      for (int x = 0; x < w; ++x) {
        dst[(size_t)x * 3] = src[(size_t)x * 4];
        dst[(size_t)x * 3 + 1] = src[(size_t)x * 4 + 1];
        dst[(size_t)x * 3 + 2] = src[(size_t)x * 4 + 2];
      }
    }
    std::vector<unsigned char> jj;
    if (!EncodeJpg(flip.data(), w, h, 85, jj)) continue;
    const int jl = (int)jj.size();
    o.insert(o.end(), jj.begin(), jj.end());
    if (jl & 1) o.push_back(0);
    PutAt32(o, szPos, (unsigned)jl);
    idx.push_back({ (unsigned)(dataPos - moviBase - 4), (unsigned)jl });
  }
  PutAt32(o, moviSize, (unsigned)(o.size() - moviSize - 4));
  // idx1
  PutTag(o, "idx1");
  Put32(o, (unsigned)(idx.size() * 16));
  for (const Idx& e : idx) {
    PutTag(o, "00dc");
    Put32(o, 0x10);
    Put32(o, e.off);
    Put32(o, e.size);
  }
  PutAt32(o, riffSize, (unsigned)(o.size() - 8));
  {
    std::ofstream f(path, std::ios::binary);
    if (f) f.write((const char*)o.data(), (std::streamsize)o.size());
  }
  g_lastWriteMs = (Now() - t0) * 1000.0;
}

void WriteAviAsync(std::string path, std::vector<Frame> frames, int w, int h, int fps,
                   std::string okMsg) {
  std::thread([path, frames = std::move(frames), w, h, fps, okMsg]() mutable {
    WriteAviFile(path, frames, w, h, fps);
    Render::HUD::Notify(okMsg, path, 3.0f);
    Sound::Play(Sound::Kind::Toggle);
  }).detach();
}

std::vector<Frame> TailLocked(double seconds) {
  std::vector<Frame> out;
  if (g_buf.empty() || seconds <= 0.0) return out;
  const double newest = g_buf.back().t;
  for (const Frame& f : g_buf) {
    if (newest - f.t <= seconds) out.push_back(f);
  }
  return out;
}

} // namespace

std::string Folder() {
  static std::string s;
  if (!s.empty()) return s;
  const char* up = getenv("USERPROFILE");
  std::string base = up ? up : ".";
  s = base + "\\Documents\\CloudClient\\Rewind";
  std::error_code ec;
  std::filesystem::create_directories(s, ec);
  if (ec) {
    s.clear();
    return "";
  }
  return s;
}

void OpenFolder() {
  const std::string f = Folder();
  if (!f.empty()) ShellExecuteA(nullptr, "open", f.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

bool IsRecording() {
  std::lock_guard<std::mutex> lock(g_m);
  return g_rec;
}

double RecElapsed() {
  std::lock_guard<std::mutex> lock(g_m);
  return g_rec ? (Now() - g_recStart) : 0.0;
}

size_t BufferedFrames() {
  std::lock_guard<std::mutex> lock(g_m);
  return g_buf.size();
}

double BufferedSeconds() {
  std::lock_guard<std::mutex> lock(g_m);
  if (g_buf.size() < 2) return 0.0;
  return g_buf.back().t - g_buf.front().t;
}

double LastWriteMs() {
  return g_lastWriteMs;
}

void WantToggleRec() { g_wantRec.store(true); }
void WantClip() { g_wantClip.store(true); }
void WantShot() {
  g_shotAt.store(Now());
  g_wantShot.store(true);
}

void PollKeys(const Settings& s, bool typing) {
  if (typing) return;
  // Flancos de subida por tecla.
  auto edge = [](int vk) -> bool {
    static int prev[256] = { 0 };
    const bool down = (vk > 0 && vk < 256) && ((GetAsyncKeyState(vk) & 0x8000) != 0);
    const bool hit = down && !prev[vk & 255];
    if (vk > 0 && vk < 256) prev[vk & 255] = down ? 1 : 0;
    return hit;
  };
  if (edge(s.rewindRecKey)) WantToggleRec();
  if (edge(s.rewindClipKey)) WantClip();
  if (edge(s.rewindShotKey)) WantShot();
}

void ToggleRecording(const Settings& s) {
  (void)s;
  WantToggleRec();
}

void OnFrame(const Settings& s, float dt) {
  EnsureWorker();
  // Tope de disco: cada ~20s, si esta configurado.
  {
    static double s_lastCap = -1e9;
    const double nowCap = Now();
    if (s.rewindDiskCapMb > 0 && nowCap - s_lastCap > 20.0) {
      s_lastCap = nowCap;
      EnforceDiskCap(s.rewindDiskCapMb);
    }
  }
  // Consumir peticiones primero (funcionan con el menu abierto).
  if (g_wantRec.exchange(false)) {
    std::lock_guard<std::mutex> lock(g_m);
    if (!g_rec) {
      g_rec = true;
      g_recStart = Now();
      Render::HUD::Notify("REC", "Grabando...", 2.0f);
      Sound::Play(Sound::Kind::Toggle);
    } else {
      g_rec = false;
      const double secs = Now() - g_recStart;
      std::vector<Frame> frames;
      for (const Frame& f : g_buf) {
        if (f.t >= g_recStart) frames.push_back(f);
      }
      if (frames.empty()) {
        Render::HUD::Notify("REC", "Sin frames para guardar", 2.5f,
                            Render::HUD::ToastKind::Warning);
        Sound::Play(Sound::Kind::Warn);
      } else {
        const std::string folder = Folder();
        if (folder.empty()) {
          Render::HUD::Notify("REC", "No se pudo crear la carpeta", 2.5f,
                              Render::HUD::ToastKind::Error);
          Sound::Play(Sound::Kind::Warn);
        } else {
          char name[64];
          snprintf(name, sizeof(name), "Rewind_%s.avi", Stamp().c_str());
          const std::string path = folder + "\\" + name;
          int fps = s.rewindFps;
          if (fps < 5) fps = 5;
          if (fps > 15) fps = 15;
          char msg[128];
          snprintf(msg, sizeof(msg), "Clip guardado (%.0fs, %d frames)", secs, (int)frames.size());
          WriteAviAsync(path, std::move(frames), frames[0].w, frames[0].h, fps, msg);
        }
      }
    }
  }
  if (g_wantClip.exchange(false)) {
    std::lock_guard<std::mutex> lock(g_m);
    double keep = (double)s.rewindClipSeconds;
    if (keep < 5.0) keep = 5.0;
    if (keep > 300.0) keep = 300.0;
    std::vector<Frame> frames = TailLocked(keep);
    if (frames.empty()) {
      Render::HUD::Notify("Clip", "Buffer vacio todavia", 2.5f,
                          Render::HUD::ToastKind::Warning);
      Sound::Play(Sound::Kind::Warn);
    } else {
      const std::string folder = Folder();
      if (folder.empty()) {
        Render::HUD::Notify("Clip", "No se pudo crear la carpeta", 2.5f,
                            Render::HUD::ToastKind::Error);
        Sound::Play(Sound::Kind::Warn);
      } else {
        char name[64];
        snprintf(name, sizeof(name), "Clip_%s.avi", Stamp().c_str());
        const std::string path = folder + "\\" + name;
        int fps = s.rewindFps;
        if (fps < 5) fps = 5;
        if (fps > 15) fps = 15;
        char msg[128];
        snprintf(msg, sizeof(msg), "Clip guardado (%d frames)", (int)frames.size());
        WriteAviAsync(path, std::move(frames), frames[0].w, frames[0].h, fps, msg);
      }
    }
  }
  // Screenshot: se DIFIERE mientras el menu/modal esta abierto para capturar
  // un frame limpio (sin el overlay del propio cliente encima). Si el menu
  // sigue abierto pasados 4s, se descarta (evita capturar un frame aleatorio
  // mucho mas tarde).
  if (g_wantShot.load() && s.menuOpen && Now() - g_shotAt.load() > 4.0) {
    g_wantShot.store(false);
  }
  if (g_wantShot.load() && !s.menuOpen) {
    g_wantShot.store(false);
    GLint vp[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_VIEWPORT, vp);
    const int w = vp[2], h = vp[3];
    if (w >= 8 && h >= 8 && w <= 4096 && h <= 4096) {
      std::vector<unsigned char> px((size_t)w * h * 3);
      GLint prevPack = 4;
      glGetIntegerv(GL_PACK_ALIGNMENT, &prevPack);
      glPixelStorei(GL_PACK_ALIGNMENT, 1);
      glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
      glPixelStorei(GL_PACK_ALIGNMENT, prevPack);
      const std::string folder = Folder();
      if (folder.empty()) {
        Render::HUD::Notify("Shot", "No se pudo crear la carpeta", 2.5f,
                            Render::HUD::ToastKind::Error);
      } else {
        char name[64];
        snprintf(name, sizeof(name), "Shot_%s.png", Stamp().c_str());
        const std::string path = folder + "\\" + name;
        // PNG full-res: codificar + escribir fuera del hilo de render.
        // glReadPixels deja fila 0 ABAJO; PNG quiere fila 0 arriba: se invierte.
        std::thread([px = std::move(px), w, h, path]() mutable {
          std::vector<unsigned char> flip((size_t)w * h * 3);
          for (int y = 0; y < h; ++y) {
            memcpy(flip.data() + (size_t)y * w * 3,
                   px.data() + (size_t)(h - 1 - y) * w * 3, (size_t)w * 3);
          }
          if (stbi_write_png(path.c_str(), w, h, 3, flip.data(), w * 3)) {
            Render::HUD::Notify("Shot", path, 3.0f);
            Sound::Play(Sound::Kind::Open);
          } else {
            Render::HUD::Notify("Shot", "No se pudo escribir el PNG", 2.5f,
                                Render::HUD::ToastKind::Error);
            Sound::Play(Sound::Kind::Warn);
          }
        }).detach();
      }
    }
  }
  if (!s.rewindEnabled || s.menuOpen) return;

  // Captura periodica al buffer.
  int fps = s.rewindFps;
  if (fps < 5) fps = 5;
  if (fps > 15) fps = 15;
  static float acc = 0.0f;
  acc += dt;
  const float interval = 1.0f / (float)fps;
  if (acc < interval) return;
  acc = 0.0f;
  GLint vp[4] = { 0, 0, 0, 0 };
  glGetIntegerv(GL_VIEWPORT, vp);
  const int w = vp[2], h = vp[3];
  if (w < 8 || h < 8 || w > 4096 || h > 4096) return;
  std::vector<unsigned char> px((size_t)w * h * 3);
  GLint prevPack = 4;
  glGetIntegerv(GL_PACK_ALIGNMENT, &prevPack);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
  glPixelStorei(GL_PACK_ALIGNMENT, prevPack);
  Pending job;
  job.rgb = std::move(px);
  job.w = w;
  job.h = h;
  int q = s.rewindQuality;
  if (q < 60) q = 60;
  if (q > 95) q = 95;
  job.quality = q;
  job.targetH = TargetH(s);
  job.t = Now();
  double keep = (double)s.rewindBufferSeconds;
  if (keep < 15.0) keep = 15.0;
  if (keep > 600.0) keep = 600.0;
  job.keepSecs = keep;
  {
    std::lock_guard<std::mutex> lock(g_m);
    g_q.push_back(std::move(job));
    // Sin atascos: si el worker va detras, se suelta el mas viejo.
    while (g_q.size() > 8) g_q.pop_front();
  }
  g_cv.notify_one();
}

std::vector<ClipInfo> ScanHistory() {
  std::vector<ClipInfo> out;
  const std::string folder = Folder();
  if (folder.empty()) return out;
  std::error_code ec;
  for (const auto& e : std::filesystem::directory_iterator(folder, ec)) {
    if (!e.is_regular_file(ec)) continue;
    std::string ext = e.path().extension().string();
    for (char& c : ext) {
      if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    }
    const bool isAvi = (ext == ".avi");
    const bool isPng = (ext == ".png");
    if (!isAvi && !isPng) continue;
    ClipInfo ci;
    ci.path = e.path().string();
    ci.name = e.path().filename().string();
    ci.bytes = (long long)e.file_size(ec);
    ci.video = isAvi;
    ci.broken = false;
    const auto ft = e.last_write_time(ec);
    if (!ec) {
      const std::time_t tt = std::chrono::system_clock::to_time_t(
          std::chrono::time_point_cast<std::chrono::system_clock::duration>(
              ft - std::filesystem::file_time_type::clock::now() +
              std::chrono::system_clock::now()));
      struct tm lt;
      localtime_s(&lt, &tt);
      char b[32];
      snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d",
               lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
      ci.date = b;
    }
    if (isAvi) {
      Movie m;
      std::string err;
      if (OpenMovie(ci.path, m, err) && m.n > 0 && m.fps > 0) {
        ci.frames = m.n;
        ci.secs = (double)m.n / (double)m.fps;
      } else {
        ci.broken = true;
      }
      CloseMovie(m);
    }
    out.push_back(std::move(ci));
  }
  std::sort(out.begin(), out.end(), [](const ClipInfo& a, const ClipInfo& b) {
    return a.path > b.path;  // el nombre lleva timestamp: reciente primero
  });
  if (out.size() > 200) out.resize(200);
  return out;
}

bool RemoveFile(const std::string& path) {
  if (path.empty()) return false;
  // Solo dentro de la carpeta de Rewind, por seguridad.
  const std::string folder = Folder();
  if (folder.empty() || path.rfind(folder, 0) != 0) return false;
  std::error_code ec;
  return std::filesystem::remove(path, ec) && !ec;
}

std::string RenameClip(const std::string& path, const std::string& newBase) {
  if (path.empty() || newBase.empty()) return "";
  const std::string folder = Folder();
  if (folder.empty() || path.rfind(folder, 0) != 0) return "";
  // Sanea: sin separadores ni puntos lideres, max 48 caracteres.
  std::string base;
  for (char c : newBase) {
    if (c == '/' || c == '\\' || c == ':' || c == '"' || c == '?' || c == '*' ||
        c == '<' || c == '>' || c == '|') continue;
    if ((c >= ' ' && c <= '~') || (c & 0x80)) base += c;
  }
  while (!base.empty() && (base.front() == '.' || base.front() == ' ')) base.erase(base.begin());
  while (!base.empty() && base.back() == ' ') base.pop_back();
  if (base.size() > 48) base.resize(48);
  if (base.empty()) return "";
  std::string ext = path.size() > 4 ? path.substr(path.size() - 4) : "";
  for (char& c : ext) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  if (ext != ".avi" && ext != ".png") return "";
  std::error_code ec;
  std::string dst = folder + "\\" + base + ext;
  for (int dup = 2; dup < 100; ++dup) {
    if (!std::filesystem::exists(dst, ec)) break;
    dst = folder + "\\" + base + " (" + std::to_string(dup) + ")" + ext;
  }
  std::filesystem::rename(path, dst, ec);
  if (ec) return "";
  return dst;
}

void RevealInFolder(const std::string& path) {
  if (path.empty()) return;
  // explorer /select,"ruta" abre la carpeta con el archivo marcado.
  std::string args = "/select,\"" + path + "\"";
  ShellExecuteA(nullptr, "open", "explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void CopyPath(const std::string& path) {
  if (path.empty()) return;
  if (!OpenClipboard(nullptr)) return;
  EmptyClipboard();
  const size_t n = path.size() + 1;
  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, n);
  if (mem) {
    char* dst = (char*)GlobalLock(mem);
    if (dst) {
      memcpy(dst, path.c_str(), n);
      GlobalUnlock(mem);
      SetClipboardData(CF_TEXT, mem);
    } else {
      GlobalFree(mem);
    }
  }
  CloseClipboard();
}

bool OpenExternal(const std::string& path) {
  if (path.empty()) return false;
  return (INT_PTR)ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr,
                                SW_SHOWNORMAL) > 32;
}

long long FolderBytes() {
  const std::string folder = Folder();
  if (folder.empty()) return 0;
  long long total = 0;
  std::error_code ec;
  for (const auto& e : std::filesystem::recursive_directory_iterator(folder, ec)) {
    if (e.is_regular_file(ec)) total += (long long)e.file_size(ec);
  }
  return total;
}

void EnforceDiskCap(int capMb) {
  if (capMb <= 0) return;
  const std::string folder = Folder();
  if (folder.empty()) return;
  const long long cap = (long long)capMb * 1024LL * 1024LL;
  std::error_code ec;
  struct Ent { std::string path; long long bytes; std::filesystem::file_time_type t; };
  std::vector<Ent> ents;
  long long total = 0;
  for (const auto& e : std::filesystem::directory_iterator(folder, ec)) {
    if (!e.is_regular_file(ec)) continue;
    std::string ext = e.path().extension().string();
    for (char& c : ext) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if (ext != ".avi" && ext != ".png") continue;
    Ent en;
    en.path = e.path().string();
    en.bytes = (long long)e.file_size(ec);
    en.t = e.last_write_time(ec);
    total += en.bytes;
    ents.push_back(std::move(en));
  }
  if (total <= cap) return;
  std::sort(ents.begin(), ents.end(), [](const Ent& a, const Ent& b) { return a.t < b.t; });
  for (const Ent& en : ents) {
    if (total <= cap) break;
    std::error_code rec;
    if (std::filesystem::remove(en.path, rec) && !rec) total -= en.bytes;
  }
}

void AutoClip(const Settings& s, const char* prefix) {
  std::vector<Frame> frames;
  double keep = (double)s.rewindClipSeconds;
  if (keep < 5.0) keep = 5.0;
  if (keep > 300.0) keep = 300.0;
  {
    std::lock_guard<std::mutex> lock(g_m);
    frames = TailLocked(keep);
  }
  if (frames.empty()) return;
  const std::string folder = Folder();
  if (folder.empty()) return;
  char name[80];
  snprintf(name, sizeof(name), "%s_%s.avi", prefix ? prefix : "Auto", Stamp().c_str());
  const std::string path = folder + "\\" + name;
  int fps = s.rewindFps;
  if (fps < 5) fps = 5;
  if (fps > 15) fps = 15;
  char msg[128];
  snprintf(msg, sizeof(msg), "Clip guardado (%d frames)", (int)frames.size());
  WriteAviAsync(path, std::move(frames), frames[0].w, frames[0].h, fps, msg);
}

void UpdateAuto(const Settings& s) {
  if (!s.rewindAutoClip) return;
  // Throttle a ~4Hz: el tick corre a ~500Hz y el JNI no es gratis.
  static double s_lastPoll = -1e9;
  static bool s_wasDead = false;
  static bool s_prevDead = false;
  const double now = Now();
  if (now - s_lastPoll < 0.25) return;
  s_lastPoll = now;
  // Muerte local: se guarda el clip del ultimo momento.
  const bool dead = JNI::IsLocalDead();
  if (dead && !s_wasDead) AutoClip(s, "Death");
  s_wasDead = dead;
  // Kill cercano: jugador fichado que pasa a vida <= 0 (cuerpo a cuerpo).
  JNI::EspPlayerInfo players[32];
  for (int i = 0; i < 32; ++i) players[i].dist = -1.0;
  JNI::GetEspPlayers(players, 32, 6.0f, true, false);
  bool anyDeadNear = false;
  for (int i = 0; i < 32 && players[i].dist >= 0.0; ++i) {
    if (players[i].dead || players[i].hp <= 0.0f) { anyDeadNear = true; break; }
  }
  if (anyDeadNear && !s_prevDead) AutoClip(s, "Kill");
  s_prevDead = anyDeadNear;
}

bool ExportMovieRange(const Movie& m, int first, int last, std::string& outPath) {
  if (m.n <= 0) return false;
  if (first < 0) first = 0;
  if (last > m.n - 1) last = m.n - 1;
  if (last < first) return false;
  const std::string folder = Folder();
  if (folder.empty()) return false;
  char name[80];
  snprintf(name, sizeof(name), "Trim_%s.avi", Stamp().c_str());
  outPath = folder + "\\" + name;
  // Todo el I/O en el worker (el hilo de render no toca el disco).
  std::thread([path = m.path, off = m.off, len = m.len, first, last,
               w = m.w, h = m.h, fps = m.fps, outPath]() mutable {
    std::vector<Frame> frames;
    frames.reserve((size_t)(last - first + 1));
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) {
      Render::HUD::Notify("Trim", "No se pudo leer el clip", 2.5f,
                          Render::HUD::ToastKind::Error);
      Sound::Play(Sound::Kind::Warn);
      return;
    }
    for (int i = first; i <= last; ++i) {
      if (fseek(f, off[i], SEEK_SET) != 0) continue;
      const long sz = len[i];
      if (sz <= 0 || sz > 64L * 1024L * 1024L) continue;
      Frame fr;
      fr.jpeg.resize((size_t)sz);
      if (fread(fr.jpeg.data(), 1, (size_t)sz, f) != (size_t)sz) continue;
      fr.t = (double)i;
      fr.w = w;
      fr.h = h;
      frames.push_back(std::move(fr));
    }
    fclose(f);
    if (frames.empty()) {
      Render::HUD::Notify("Trim", "Rango vacio", 2.5f, Render::HUD::ToastKind::Warning);
      Sound::Play(Sound::Kind::Warn);
      return;
    }
    WriteAviFile(outPath, frames, w, h, fps);
    Render::HUD::Notify("Trim", outPath, 3.0f);
    Sound::Play(Sound::Kind::Toggle);
  }).detach();
  return true;
}

namespace {
std::unordered_map<std::string, unsigned int>& ThumbCache() {
  static std::unordered_map<std::string, unsigned int> c;
  return c;
}
} // namespace

void DropThumb(const std::string& path) {
  if (path.empty()) return;
  auto& cache = ThumbCache();
  auto it = cache.find(path);
  if (it == cache.end()) return;
  if (it->second) {
    GLuint tex = (GLuint)it->second;
    glDeleteTextures(1, &tex);
  }
  cache.erase(it);
}

void* ClipThumb(const std::string& path) {
  auto& cache = ThumbCache();
  if (path.empty()) return nullptr;
  auto it = cache.find(path);
  if (it != cache.end()) return it->second ? (void*)(intptr_t)it->second : nullptr;
  std::vector<unsigned char> rgba;
  int w = 0, h = 0;
  std::string err;
  std::string ext = path.size() > 4 ? path.substr(path.size() - 4) : "";
  for (char& c : ext) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  if (ext == ".png") {
    std::ifstream in(path, std::ios::binary);
    if (!in) { cache[path] = 0; return nullptr; }
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!ImageDecode::FromMemory(bytes, &w, &h, &rgba, &err)) { cache[path] = 0; return nullptr; }
  } else if (ext == ".avi") {
    Movie m;
    std::string oerr;
    if (!OpenMovie(path, m, oerr) || m.n <= 0) { cache[path] = 0; return nullptr; }
    FILE* f = (FILE*)m.f;
    if (f && fseek(f, m.off[0], SEEK_SET) == 0) {
      std::vector<unsigned char> jpg((size_t)m.len[0]);
      if (fread(jpg.data(), 1, (size_t)m.len[0], f) == (size_t)m.len[0]) {
        std::string bytes((const char*)jpg.data(), jpg.size());
        ImageDecode::FromMemory(bytes, &w, &h, &rgba, &err);
      }
    }
    CloseMovie(m);
    if (w <= 0 || h <= 0 || rgba.empty()) { cache[path] = 0; return nullptr; }
  } else {
    cache[path] = 0;
    return nullptr;
  }
  // Downscale a <=96px de alto (box filter) para la miniatura de la lista.
  int tw = w, th = h;
  if (th > 96) { th = 96; tw = (w * th) / h; if (tw < 1) tw = 1; }
  std::vector<unsigned char> small((size_t)tw * th * 4);
  for (int y = 0; y < th; ++y) {
    const int y0 = y * h / th, y1 = (y + 1) * h / th;
    for (int x = 0; x < tw; ++x) {
      const int x0 = x * w / tw, x1 = (x + 1) * w / tw;
      long r = 0, g = 0, b = 0, a = 0, n = 0;
      for (int yy = y0; yy < y1; ++yy) {
        for (int xx = x0; xx < x1; ++xx) {
          const size_t o = ((size_t)yy * w + xx) * 4;
          r += rgba[o]; g += rgba[o + 1]; b += rgba[o + 2]; a += rgba[o + 3]; ++n;
        }
      }
      if (!n) n = 1;
      const size_t o = ((size_t)y * tw + x) * 4;
      small[o] = (unsigned char)(r / n); small[o + 1] = (unsigned char)(g / n);
      small[o + 2] = (unsigned char)(b / n); small[o + 3] = (unsigned char)(a / n);
    }
  }
  GLuint tex = 0;
  glGenTextures(1, &tex);
  if (!tex) { cache[path] = 0; return nullptr; }
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, small.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  cache[path] = tex;
  return (void*)(intptr_t)tex;
}

// --- Reproductor -----------------------------------------------------------
static unsigned read32le(const unsigned char* p) {
  return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
         ((unsigned)p[3] << 24);
}

bool OpenMovie(const std::string& path, Movie& m, std::string& err) {
  CloseMovie(m);
  FILE* f = nullptr;
  if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) {
    err = "no se pudo abrir";
    return false;
  }
  fseek(f, 0, SEEK_END);
  const long fileLen = ftell(f);
  fseek(f, 0, SEEK_SET);
  unsigned char hdr[12];
  if (fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "RIFF", 4) != 0 ||
      memcmp(hdr + 8, "AVI ", 4) != 0) {
    fclose(f);
    err = "no es un AVI";
    return false;
  }
  int fps = 10, w = 0, h = 0, total = 0;
  long moviOff = -1, moviLen = 0;
  // Recorre chunks de nivel 1 buscando hdrl + movi.
  while (ftell(f) < fileLen) {
    unsigned char ch[8];
    if (fread(ch, 1, 8, f) != 8) break;
    const long sz = (long)read32le(ch + 4);
    const long dataPos = ftell(f);
    if (!memcmp(ch, "LIST", 4)) {
      unsigned char lt[4];
      if (fread(lt, 1, 4, f) != 4) break;
      if (!memcmp(lt, "hdrl", 4)) {
        const long end = dataPos + 4 + ((sz - 4 + 1) & ~1L);
        while (ftell(f) < end) {
          unsigned char sh[8];
          if (fread(sh, 1, 8, f) != 8) break;
          const long ssz = (long)read32le(sh + 4);
          const long sPos = ftell(f);
          if (!memcmp(sh, "avih", 4) && ssz >= 56) {
            unsigned char av[56];
            if (fread(av, 1, 56, f) == 56) {
              total = (int)read32le(av + 32);
            }
          } else if (!memcmp(sh, "strh", 4) && ssz >= 64) {
            unsigned char st[64];
            if (fread(st, 1, 64, f) == 64 && !memcmp(st, "vids", 4)) {
              const int scl = (int)read32le(st + 24);
              const int rate = (int)read32le(st + 28);
              if (rate > 0 && scl > 0 && rate / scl >= 1 && rate / scl <= 120) {
                fps = rate / scl;
              }
            }
          } else if (!memcmp(sh, "strf", 4) && ssz >= 40) {
            unsigned char bf[40];
            if (fread(bf, 1, 40, f) == 40) {
              w = (int)read32le(bf + 4);
              int hh = (int)read32le(bf + 8);
              h = hh < 0 ? -hh : hh;
            }
          }
          fseek(f, sPos + ((ssz + 1) & ~1L), SEEK_SET);
        }
        fseek(f, end, SEEK_SET);
        continue;
      }
      if (!memcmp(lt, "movi", 4)) {
        moviOff = dataPos + 4;
        moviLen = sz - 4;
        break;  // el indice se saca escaneando movi
      }
      fseek(f, dataPos + 4 + ((sz - 4 + 1) & ~1L), SEEK_SET);
      continue;
    }
    fseek(f, dataPos + ((sz + 1) & ~1L), SEEK_SET);
  }
  if (moviOff < 0 || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
    fclose(f);
    err = "AVI sin video legible";
    return false;
  }
  // Indice: escanea 00dc dentro de movi (robusto aunque falte idx1).
  std::vector<long> off, len;
  fseek(f, moviOff, SEEK_SET);
  const long moviEnd = moviOff + moviLen;
  while (ftell(f) + 8 <= moviEnd) {
    unsigned char ch[8];
    if (fread(ch, 1, 8, f) != 8) break;
    const long sz = (long)read32le(ch + 4);
    if (sz < 0 || sz > 64L * 1024L * 1024L) break;
    if (!memcmp(ch, "00dc", 4)) {
      off.push_back(ftell(f));
      len.push_back(sz);
    }
    fseek(f, ftell(f) + ((sz + 1) & ~1L), SEEK_SET);
  }
  if (off.empty()) {
    fclose(f);
    err = "sin frames MJPG";
    return false;
  }
  if (total <= 0 || total > (int)off.size()) total = (int)off.size();
  m.path = path;
  m.w = w;
  m.h = h;
  m.fps = fps;
  m.n = total < (int)off.size() ? total : (int)off.size();
  m.off.assign(off.begin(), off.begin() + m.n);
  m.len.assign(len.begin(), len.begin() + m.n);
  m.f = f;
  m.tex = 0;
  m.cur = -1;
  return true;
}

void CloseMovie(Movie& m) {
  if (m.f) {
    fclose((FILE*)m.f);
    m.f = nullptr;
  }
  if (m.tex) {
    glDeleteTextures(1, (GLuint*)&m.tex);
    m.tex = 0;
  }
  m.cur = -1;
  m.off.clear();
  m.len.clear();
}

bool MovieFrame(Movie& m, int idx) {
  if (!m.f || idx < 0 || idx >= m.n) return false;
  if (idx == m.cur && m.tex) return true;
  FILE* f = (FILE*)m.f;
  if (fseek(f, m.off[idx], SEEK_SET) != 0) return false;
  const long sz = m.len[idx];
  if (sz <= 0 || sz > 64L * 1024L * 1024L) return false;
  std::vector<unsigned char> jpg((size_t)sz);
  if (fread(jpg.data(), 1, (size_t)sz, f) != (size_t)sz) return false;
  int w = 0, h = 0;
  std::vector<unsigned char> rgba;
  std::string bytes((const char*)jpg.data(), jpg.size());
  std::string err;
  if (!ImageDecode::FromMemory(bytes, &w, &h, &rgba, &err)) return false;
  if (w <= 0 || h <= 0 || rgba.empty()) return false;
  if (!m.tex) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return false;
    m.tex = tex;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  } else {
    glBindTexture(GL_TEXTURE_2D, (GLuint)m.tex);
  }
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  m.cur = idx;
  return true;
}

void* MovieTex(const Movie& m) {
  if (!m.tex || m.cur < 0) return nullptr;
  return (void*)(intptr_t)m.tex;
}

void* PngView(const std::string& path) {
  static std::string cur;
  static unsigned int tex = 0;
  if (path.empty()) {
    if (tex) glDeleteTextures(1, &tex);
    tex = 0;
    cur.clear();
    return nullptr;
  }
  if (path == cur && tex) return (void*)(intptr_t)tex;
  if (tex) glDeleteTextures(1, &tex);
  tex = 0;
  cur.clear();
  std::ifstream in(path, std::ios::binary);
  if (!in) return nullptr;
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (bytes.empty()) return nullptr;
  int w = 0, h = 0;
  std::vector<unsigned char> rgba;
  std::string err;
  if (!ImageDecode::FromMemory(bytes, &w, &h, &rgba, &err)) return nullptr;
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || rgba.empty()) return nullptr;
  GLuint t = 0;
  glGenTextures(1, &t);
  if (!t) return nullptr;
  glBindTexture(GL_TEXTURE_2D, t);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  tex = t;
  cur = path;
  return (void*)(intptr_t)tex;
}

} // namespace Rewind
