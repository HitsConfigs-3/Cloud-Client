#include "Util/Avatar.h"

#include <windows.h>
#include <GL/gl.h>

#include <mutex>
#include <thread>
#include <vector>

#include "Util/Http.h"
#include "Util/ImageDecode.h"
#include "Util/Profile.h"

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace Avatar {
namespace {

struct State {
  std::string key;                    // clave de la textura actual
  std::string wantedKey;              // clave que se esta descargando
  std::string wantedUrl;
  std::vector<unsigned char> rgba;    // pixeles decodificados (pendientes de subir)
  int w = 0, h = 0;
  bool ready = false;                 // hay pixeles esperando a GL
  bool busy = false;                  // hay una descarga en vuelo
  bool failed = false;                // ultimo intento fallo (no insistir en bucle)
  unsigned int tex = 0;
  std::string error;
};

State g_st;
std::mutex g_mtx;

void Worker(std::string url, std::string key) {
  Http::Response r = Http::Request("GET", url, Http::Headers{}, std::string(), 12000,
                                   512u * 1024u);
  std::vector<unsigned char> rgba;
  int w = 0, h = 0;
  std::string err;
  bool ok = (r.status == 200) && ImageDecode::FromMemory(r.body, &w, &h, &rgba, &err);
  if (!ok && err.empty()) err = (r.status == 200) ? "imagen ilegible" : "sin respuesta";
  std::lock_guard<std::mutex> lock(g_mtx);
  g_st.busy = false;
  g_st.failed = !ok;
  g_st.error = err;
  if (ok) {
    g_st.rgba = std::move(rgba);
    g_st.w = w;
    g_st.h = h;
    g_st.ready = true;
    g_st.key = key;      // la textura pasa a corresponder a esta clave
  }
}

}  // namespace

void Request(const std::string& url, const std::string& key) {
  if (url.empty()) return;
  {
    std::lock_guard<std::mutex> lock(g_mtx);
    if (g_st.busy) return;
    if (!g_st.wantedKey.empty() && g_st.wantedKey == key && g_st.failed) return;
    g_st.busy = true;
    g_st.failed = false;
    g_st.wantedKey = key;
    g_st.wantedUrl = url;
  }
  std::thread(Worker, url, key).detach();
}

void Tick() {
  if (!Profile::HasToken() && Avatar::Key().empty()) return;

  // 1) Pide el avatar del perfil actual si aun no lo tenemos.
  {
    const Profile::Data& d = Profile::GetData();
    const std::string key = d.id + ":" + d.avatar;
    bool need = false;
    {
      std::lock_guard<std::mutex> lock(g_mtx);
      need = (g_st.key != key) && !g_st.busy;
    }
    if (need && !d.id.empty()) Request(Profile::AvatarUrl(128), key);
  }

  // 2) Sube a GL lo que haya terminado (aqui SI hay contexto de OpenGL).
  std::vector<unsigned char> pixels;
  int w = 0, h = 0;
  {
    std::lock_guard<std::mutex> lock(g_mtx);
    if (!g_st.ready) return;
    pixels.swap(g_st.rgba);
    w = g_st.w;
    h = g_st.h;
    g_st.ready = false;
  }
  if (w <= 0 || h <= 0 || pixels.empty()) return;
  if (g_st.tex) glDeleteTextures(1, &g_st.tex);
  GLuint tex = 0;
  glGenTextures(1, &tex);
  if (!tex) return;
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  g_st.tex = (unsigned int)tex;
}

unsigned int Texture() { return g_st.tex; }
int Width() { return g_st.w; }
int Height() { return g_st.h; }
const std::string& Key() { return g_st.key; }

void Forget() {
  std::lock_guard<std::mutex> lock(g_mtx);
  if (g_st.tex) glDeleteTextures(1, &g_st.tex);
  g_st = State{};
}

}  // namespace Avatar
