#include "Render/MusicPlayer.h"
#include "Render/VisualSystem.h"
#include "Render/ThemeMode.h"
#include "Render/Menu.h"
#include "Render/SheetUI.h"
#include "Render/HUD.h"
#include "Util/Config.h"
#include "Util/Music.h"
#include "Util/Spotify.h"
#include "Util/Sound.h"
#include "Util/ImageDecode.h"
#include "Client.h"
#include "IconsFontAwesome6.h"
#include "imgui.h"

#include <windows.h>
#include <commdlg.h>
#include <gl/GL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Render {
namespace MusicPlayer {
namespace {

// ---------------------------------------------------------------------------
// Estado de las superficies
// ---------------------------------------------------------------------------
bool s_modalOpen = false;
float s_modalAnim = 0.0f;
bool s_sheetOpen = false;
float s_sheetAnim = 0.0f;
bool s_scanDone = false;      // escaneo inicial de carpetas (una vez por sesion)
bool s_engineSynced = false;  // ajustes del motor volcados desde la config

// ---------------------------------------------------------------------------
// Utilidades de dibujo (mismas formulas que el resto del cliente)
// ---------------------------------------------------------------------------
ImU32 FadeCol(ImU32 c, float mul) {
  int a = (int)(((c >> 24) & 0xFF) * (std::max)(0.0f, (std::min)(1.0f, mul)));
  return (c & 0x00FFFFFF) | ((ImU32)a << 24);
}

// Escala el alfa de los vertices [firstVertex, fin) de un draw list: funde
// exactamente lo dibujado desde ese punto, sin tocar el resto del frame.
// (Misma implementacion que el helper de Menu.cpp.)
void FadeVertsFrom(ImDrawList* d, int firstVertex, float alpha) {
  if (!d || alpha >= 0.999f) return;
  if (alpha < 0.0f) alpha = 0.0f;
  for (int i = firstVertex; i < d->VtxBuffer.Size; i++) {
    ImDrawVert& v = d->VtxBuffer[i];
    const ImU32 aa = (v.col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
    v.col = (v.col & ~IM_COL32_A_MASK) | ((ImU32)(aa * alpha) << IM_COL32_A_SHIFT);
  }
}

ImU32 WithA(ImU32 c, int a) {
  a = (std::max)(0, (std::min)(255, a));
  return (c & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);
}

float Smooth01(float v) {
  v = (std::max)(0.0f, (std::min)(1.0f, v));
  return v * v * (3.0f - 2.0f * v);
}

ImFont* FntBold() { return BoldFont() ? BoldFont() : ImGui::GetFont(); }
ImFont* FntSmall() { return SmallFont() ? SmallFont() : ImGui::GetFont(); }
ImFont* FntMono() { return MonoFont() ? MonoFont() : ImGui::GetFont(); }

// --- Letras: tipografia configurable + glow --------------------------------
// La fuente de las letras sale de la configuracion (0 Normal / 1 Bold /
// 2 Encabezados = Changa One Italic, la fuente de los encabezados). El tamaño
// base lo fija cada superficie (widget/modal); con el atlas dinamico de ImGui
// 1.92 cualquier tamaño se hornea nitido.
struct LyricStyle {
  ImFont* font = nullptr;
  float size = 12.0f;
};
LyricStyle LyricStyleOf(const Settings& s, float baseSz) {
  LyricStyle st;
  st.font = FntSmall();
  st.size = baseSz;
  if (s.musicLyricFont == 1) {
    st.font = FntBold();
    st.size = baseSz + 3.0f;
  } else if (s.musicLyricFont == 2 && HeadFont()) {
    st.font = HeadFont();
    st.size = baseSz + 4.0f;
  }
  return st;
}

// --- Acento ADAPTATIVO de la portada ----------------------------------------
// Con "Colores de la portada" activo, el glow y los acentos del widget toman
// el color PREDOMINANTE del album (analizado al subir la portada). Si no hay
// datos (portada en blanco y negro o deshabilitada), manda el color del tema.
bool g_adaptiveOn = false;                            // lo refresca Tick()
float g_coverAccent[4] = { 0.0f, 0.0f, 0.0f, 0.0f };  // rgb + validez en .w

// Variante del acento de portada: u=0 apagado -> u=1 brillante (para rampas).
ImU32 CoverAccentAt(float u, float alpha) {
  if (g_coverAccent[3] <= 0.5f) return 0;
  u = (std::max)(0.0f, (std::min)(1.0f, u));
  float hh = 0.0f, ss = 0.0f, vv = 0.0f;
  ImGui::ColorConvertRGBtoHSV(g_coverAccent[0], g_coverAccent[1], g_coverAccent[2], hh, ss, vv);
  const float v = (std::min)(1.0f, vv * (0.55f + 0.60f * u));
  const float s2 = (std::max)(0.0f, (std::min)(1.0f, ss * (1.08f - 0.18f * u)));
  float r = 0.0f, g = 0.0f, b = 0.0f;
  ImGui::ColorConvertHSVtoRGB(hh, s2, v, r, g, b);
  const float aa = (std::max)(0.0f, (std::min)(1.0f, alpha));
  return IM_COL32((int)(r * 255.0f + 0.5f), (int)(g * 255.0f + 0.5f), (int)(b * 255.0f + 0.5f),
                  (int)(aa * 255.0f + 0.5f));
}

// Acento del WIDGET: de la portada (adaptativo) o del tema (con chroma).
ImU32 WidgetAccentAt(const Settings& s, const Visual::Theme& theme, float u, float alpha) {
  if (s.musicAdaptiveColors && g_coverAccent[3] > 0.5f) return CoverAccentAt(u, alpha);
  return Visual::NavAt(theme, u, alpha);
}
ImU32 WidgetAccent(const Settings& s, const Visual::Theme& theme, float alpha) {
  return WidgetAccentAt(s, theme, 0.5f, alpha);
}

// Color predominante de la portada: histograma de TONO (12 familias) sobre los
// pixeles con color vivo; el ganador se promedia y se realza como ACENTO.
void AnalyzeCoverColor(const unsigned char* rgba, int w, int h) {
  g_coverAccent[0] = g_coverAccent[1] = g_coverAccent[2] = 0.0f;
  g_coverAccent[3] = 0.0f;
  if (!rgba || w <= 0 || h <= 0) return;
  const int total = w * h;
  const int step = (std::max)(1, total / 4096);   // muestreo: barato y suficiente
  float wgt[12] = { 0.0f }, accR[12] = { 0.0f }, accG[12] = { 0.0f }, accB[12] = { 0.0f };
  for (int i = 0; i < total; i += step) {
    const unsigned char* p = rgba + (size_t)i * 4;
    if (p[3] < 128) continue;
    const float r = p[0] / 255.0f, g = p[1] / 255.0f, b = p[2] / 255.0f;
    float hh = 0.0f, ss = 0.0f, vv = 0.0f;
    ImGui::ColorConvertRGBtoHSV(r, g, b, hh, ss, vv);
    if (ss < 0.28f || vv < 0.12f || vv > 0.96f) continue;   // grises / quemados
    int bin = (int)(hh * 12.0f);
    if (bin < 0) bin = 0;
    if (bin > 11) bin = 11;
    const float wq = ss * (0.35f + 0.65f * vv);
    wgt[bin] += wq;
    accR[bin] += r * wq;
    accG[bin] += g * wq;
    accB[bin] += b * wq;
  }
  int best = -1;
  for (int i = 0; i < 12; ++i) {
    if (wgt[i] > 0.0f && (best < 0 || wgt[i] > wgt[best])) best = i;
  }
  if (best < 0) return;   // portada en blanco y negro: manda el tema
  float r = accR[best] / wgt[best];
  float g = accG[best] / wgt[best];
  float b = accB[best] / wgt[best];
  float hh = 0.0f, ss = 0.0f, vv = 0.0f;
  ImGui::ColorConvertRGBtoHSV(r, g, b, hh, ss, vv);
  ss = (std::min)(1.0f, ss * 1.30f + 0.10f);   // mas vivo (color de acento)
  vv = (std::max)(vv, 0.72f);                  // brillo minimo para el glow
  ImGui::ColorConvertHSVtoRGB(hh, ss, vv, r, g, b);
  g_coverAccent[0] = r;
  g_coverAccent[1] = g;
  g_coverAccent[2] = b;
  g_coverAccent[3] = 1.0f;
}

// Halo de la letra: repite el texto alrededor antes del trazo nitido. glowPct
// 0-100; `k` modula por linea (activa vs siguientes); `whiteGlow` elige el
// color: BLANCO (predeterminado) o el del tema (NavAt, que con chroma fluye).
void DrawLyricGlowText(ImDrawList* d, ImFont* f, float sz, const ImVec2& pos, const char* txt,
                       float glowPct, const Visual::Theme& theme, float alpha, float k,
                       bool whiteGlow) {
  if (!d || !f || !txt || !txt[0]) return;
  const float gk = (std::max)(0.0f, (std::min)(1.0f, glowPct * 0.01f)) * k;
  if (gk <= 0.02f) return;
  const float aOut = 0.30f * gk * alpha;
  const float aIn = 0.55f * gk * alpha;
  // "Tema": acento del tema (con chroma) o el de la PORTADA si los colores
  // adaptativos estan activos (coherente con el resto del widget).
  const bool useCover = g_adaptiveOn && g_coverAccent[3] > 0.5f;
  const ImU32 outer = whiteGlow ? C32(255, 255, 255, (int)(aOut * 255.0f))
                                : (useCover ? CoverAccentAt(0.5f, aOut)
                                            : Visual::NavAt(theme, 0.5f, aOut));
  const ImU32 inner = whiteGlow ? C32(255, 255, 255, (int)(aIn * 255.0f))
                                : (useCover ? CoverAccentAt(0.5f, aIn)
                                            : Visual::NavAt(theme, 0.5f, aIn));
  for (int i = 0; i < 8; ++i) {
    const float ang = (float)i * 0.7853982f;
    const float ox = cosf(ang) * 2.0f;
    const float oy = sinf(ang) * 2.0f;
    d->AddText(f, sz, ImVec2(pos.x + ox, pos.y + oy), outer, txt);
    d->AddText(f, sz, ImVec2(pos.x + ox * 0.5f, pos.y + oy * 0.5f), inner, txt);
  }
}

// Fraccion 0..1 de la linea activa para el SEGUIMIENTO (karaoke): porcion ya
// "cantada" segun el reloj de la fuente. -1 = apagado o sin datos validos.
float LyricFollowFrac(const Settings& s, long long posMs, long long atMs, long long nextAtMs,
                      long long trackLenMs) {
  if (!s.musicLyricFollow || atMs < 0 || posMs < atMs) return -1.0f;
  const long long segEnd = (nextAtMs > atMs) ? nextAtMs
                                             : ((trackLenMs > atMs) ? trackLenMs : atMs + 4000);
  const long long segLen = (std::max)((long long)1, segEnd - atMs);
  const float f = (float)(posMs - atMs) / (float)segLen;
  return (std::max)(0.0f, (std::min)(1.0f, f));
}

void Glyph(ImDrawList* d, ImWchar cp, ImVec2 c, float px, ImU32 col, float rot = 0.0f) {
  ImFont* fi = IconFont();
  if (fi && cp) Visual::DrawIconGlyph(d, fi, cp, c, px, col, rot);
}

std::string FormatTime(long long ms) {
  if (ms < 0) ms = 0;
  const long long totalSec = ms / 1000;
  char buf[16];
  snprintf(buf, sizeof(buf), "%02lld:%02lld", totalSec / 60, totalSec % 60);
  return std::string(buf);
}

// Recorte con elipsis medida (titulos largos en la tarjeta y en la lista).
std::string Elide(ImFont* font, float size, const std::string& text, float maxW) {
  if (!font || text.empty() || maxW <= 12.0f) return text;
  if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x <= maxW) return text;
  const std::string dots = "...";
  const float dotsW = font->CalcTextSizeA(size, FLT_MAX, 0.0f, dots.c_str()).x;
  size_t cut = 0;
  for (size_t i = 1; i <= text.size(); ++i) {
    const std::string prefix = text.substr(0, i);
    if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, prefix.c_str()).x + dotsW > maxW) break;
    cut = i;
  }
  return text.substr(0, cut) + dots;
}

// ---------------------------------------------------------------------------
// Capa de proveedor: la UI (widget, modal, isla) dibuja IGUAL con archivos
// locales o con Spotify; la fuente se elige en la sheet > FUENTE.
// ---------------------------------------------------------------------------
bool UseSpotify(const Settings& s) { return s.musicSource == 1; }

bool NP_HasTrack(const Settings& s) {
  if (UseSpotify(s)) {
    const Spotify::Snapshot sp = Spotify::Get();
    return sp.linked && sp.hasTrack;
  }
  return Music::HasCurrent();
}

bool NP_IsPlaying(const Settings& s) {
  return UseSpotify(s) ? Spotify::Get().playing : Music::IsPlaying();
}

long long NP_Position(const Settings& s) {
  return UseSpotify(s) ? Spotify::Get().positionMs : Music::PositionMs();
}

long long NP_Length(const Settings& s) {
  return UseSpotify(s) ? Spotify::Get().durationMs : Music::LengthMs();
}

float NP_Progress(const Settings& s) {
  if (UseSpotify(s)) {
    const Spotify::Snapshot sp = Spotify::Get();
    if (sp.durationMs <= 0) return 0.0f;
    const float p = (float)sp.positionMs / (float)sp.durationMs;
    return (std::max)(0.0f, (std::min)(1.0f, p));
  }
  return Music::Progress01();
}

std::string NP_Title(const Settings& s) {
  if (UseSpotify(s)) return Spotify::Get().title;
  const Music::Track* t = Music::Current();
  return t ? t->title : std::string();
}

std::string NP_Artist(const Settings& s) {
  if (UseSpotify(s)) {
    const Spotify::Snapshot sp = Spotify::Get();
    return sp.artist.empty() ? sp.album : sp.artist;
  }
  const Music::Track* t = Music::Current();
  if (!t) return std::string();
  return t->artist.empty() ? t->file : t->artist;
}

std::string NP_Album(const Settings& s) {
  if (UseSpotify(s)) return Spotify::Get().album;
  return std::string();
}

bool NP_Shuffle(const Settings& s) {
  return UseSpotify(s) ? Spotify::Get().shuffleOn : Music::Shuffle();
}

int NP_Repeat(const Settings& s) {
  return UseSpotify(s) ? Spotify::Get().repeatMode : Music::Repeat();
}

int NP_LyricIndex(const Settings& s) {
  return UseSpotify(s) ? Music::LyricIndexAt(Spotify::Get().positionMs)
                       : Music::CurrentLyricIndex();
}

// Accion tintada con el acento del tema (la usan la sheet FUENTE y la
// tarjeta de cuenta del modal de Spotify).
bool DrawSheetAction(ImDrawList* cd, const ImVec2& b0, const ImVec2& b1, const char* id,
                     const char* label, const Visual::Theme& theme, float alpha) {
  ImGui::SetCursorScreenPos(b0);
  ImGui::InvisibleButton(id, ImVec2(b1.x - b0.x, b1.y - b0.y));
  const bool hot = ImGui::IsItemHovered();
  if (hot) Sound::Hover(id);
  cd->AddRectFilled(b0, b1, FadeCol(Visual::Nav(theme, alpha), hot ? 0.34f : 0.16f), 8.0f);
  cd->AddRect(b0, b1, FadeCol(Visual::Nav(theme, alpha), hot ? 0.90f : 0.50f), 8.0f, 1.2f, 0);
  ImFont* f = FntBold();
  const ImVec2 sz = f->CalcTextSizeA(SheetUI::kFontBoldSz, FLT_MAX, 0.0f, label);
  cd->AddText(f, SheetUI::kFontBoldSz,
              ImVec2(b0.x + (b1.x - b0.x - sz.x) * 0.5f, (b0.y + b1.y - sz.y) * 0.5f),
              Visual::OnNav(C32(255, 255, 255, 250)), label);
  return ImGui::IsItemClicked(0);
}

// --- Rutas UTF-8 <-> UTF-16 para los dialogos de Windows --------------------

std::wstring WidenPath(const std::string& s) {
  if (s.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w;
  if (n > 0) {
    w.resize((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
  }
  return w;
}

std::string NarrowPath(const std::wstring& w) {
  if (w.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s;
  if (n > 0) {
    s.resize((size_t)n);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
  }
  return s;
}

// [MP-CHUNK-1B]
// ---------------------------------------------------------------------------
// Portada: textura GL desde el archivo (WIC via ImageDecode, reutilizado)
// ---------------------------------------------------------------------------
unsigned int s_coverTex = 0;
int s_coverTexW = 0;
int s_coverTexH = 0;
std::string s_coverTexPath;

// Capa de fundido de la portada: al cambiar de pista (o de fuente) la textura
// anterior se conserva aqui y se desvanece sobre la nueva (crossfade).
unsigned int s_fadeTex = 0;
int s_fadeW = 0;
int s_fadeH = 0;
float s_fadeT = 1.0f;

void ReleaseFadeTex() {
  if (s_fadeTex) {
    glDeleteTextures(1, &s_fadeTex);
    s_fadeTex = 0;
  }
  s_fadeW = 0;
  s_fadeH = 0;
}

void ReleaseCoverTex() {
  if (s_coverTex) {
    glDeleteTextures(1, &s_coverTex);
    s_coverTex = 0;
  }
  s_coverTexW = 0;
  s_coverTexH = 0;
}

void EnsureCoverTex(const std::string& path) {
  if (path == s_coverTexPath) return;
  s_coverTexPath = path;
  // La textura anterior no se borra: pasa a la capa de fundido (crossfade).
  ReleaseFadeTex();
  if (s_coverTex) {
    s_fadeTex = s_coverTex;
    s_fadeW = s_coverTexW;
    s_fadeH = s_coverTexH;
    s_fadeT = 0.0f;
    s_coverTex = 0;
    s_coverTexW = 0;
    s_coverTexH = 0;
  }
  if (path.empty()) {
    g_coverAccent[3] = 0.0f;   // sin portada: manda el color del tema
    return;
  }
  std::ifstream in(path, std::ios::binary);
  if (!in) return;
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  in.close();
  if (bytes.empty()) return;
  int w = 0, h = 0;
  std::vector<unsigned char> rgba;
  std::string err;
  if (!ImageDecode::FromMemory(bytes, &w, &h, &rgba, &err)) return;
  if (w <= 0 || h <= 0 || rgba.empty()) return;
  AnalyzeCoverColor(rgba.data(), w, h);   // acento adaptativo de la portada
  glGenTextures(1, &s_coverTex);
  glBindTexture(GL_TEXTURE_2D, s_coverTex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F);  // GL_CLAMP_TO_EDGE
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  s_coverTexW = w;
  s_coverTexH = h;
}

// Portada de Spotify: el worker entrega el RGBA ya decodificado (WIC) y aqui
// se sube a textura GL (solo el hilo de render). Una version por imagen.
unsigned int s_spTex = 0;
int s_spTexW = 0;
int s_spTexH = 0;
unsigned s_spTexVer = 0;

void ReleaseSpTex() {
  if (s_spTex) {
    glDeleteTextures(1, &s_spTex);
    s_spTex = 0;
  }
  s_spTexW = 0;
  s_spTexH = 0;
}

void EnsureSpotifyTex() {
  const unsigned ver = Spotify::CoverVersion();
  if (ver == s_spTexVer) return;
  s_spTexVer = ver;
  // La portada anterior pasa a la capa de fundido (crossfade).
  ReleaseFadeTex();
  if (s_spTex) {
    s_fadeTex = s_spTex;
    s_fadeW = s_spTexW;
    s_fadeH = s_spTexH;
    s_fadeT = 0.0f;
    s_spTex = 0;
    s_spTexW = 0;
    s_spTexH = 0;
  }
  std::vector<unsigned char> rgba;
  int w = 0, h = 0;
  if (!Spotify::TakeCover(&rgba, &w, &h)) return;
  if (w <= 0 || h <= 0 || rgba.empty()) return;
  AnalyzeCoverColor(rgba.data(), w, h);   // acento adaptativo de la portada
  glGenTextures(1, &s_spTex);
  glBindTexture(GL_TEXTURE_2D, s_spTex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F);  // GL_CLAMP_TO_EDGE
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  s_spTexW = w;
  s_spTexH = h;
}

// ---------------------------------------------------------------------------
// Miniaturas de la LISTA DE REPRODUCCION (Spotify): una textura GL por URL
// ---------------------------------------------------------------------------
// El worker descarga/decodifica los 64px de la CDN y la UI los sube la primera
// vez que una fila es VISIBLE (el cache del worker sobrevive al scroll, asi
// que volver a pasar no re-descarga). Al cambiar la VERSION de la lista
// (album/playlist/cola distintos) se sueltan las texturas viejas.
struct CtxThumb {
  unsigned int tex = 0;
  int w = 0, h = 0;
};
std::map<std::string, CtxThumb> s_ctxThumbs;
std::set<std::string> s_ctxThumbWait;
unsigned s_ctxThumbVer = 0;

void ReleaseCtxThumbs() {
  for (auto& kv : s_ctxThumbs) {
    if (kv.second.tex) glDeleteTextures(1, &kv.second.tex);
  }
  s_ctxThumbs.clear();
  s_ctxThumbWait.clear();
}

// Pide (si hace falta) y sube la miniatura de UNA fila visible.
unsigned EnsureCtxThumb(const std::string& url, int* w, int* h) {
  if (w) *w = 0;
  if (h) *h = 0;
  if (url.empty()) return 0;
  auto it = s_ctxThumbs.find(url);
  if (it != s_ctxThumbs.end()) {
    if (w) *w = it->second.w;
    if (h) *h = it->second.h;
    return it->second.tex;
  }
  if (s_ctxThumbWait.insert(url).second) Spotify::RequestThumb(url);
  std::vector<unsigned char> rgba;
  int iw = 0, ih = 0;
  if (!Spotify::TakeThumb(url, &rgba, &iw, &ih) || iw <= 0 || ih <= 0 || rgba.empty()) {
    return 0;
  }
  unsigned int tex = 0;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F);  // GL_CLAMP_TO_EDGE
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, iw, ih, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindTexture(GL_TEXTURE_2D, 0);
  CtxThumb th;
  th.tex = tex;
  th.w = iw;
  th.h = ih;
  s_ctxThumbs[url] = th;
  s_ctxThumbWait.erase(url);
  if (w) *w = iw;
  if (h) *h = ih;
  return tex;
}

// Textura activa de DrawCover: la elige la fuente (local vs Spotify).
unsigned int g_covTex = 0;
int g_covW = 0;
int g_covH = 0;

void SelectCover(const Settings& s, float dt) {
  if (UseSpotify(s)) {
    EnsureSpotifyTex();
    g_covTex = s_spTex;
    g_covW = s_spTexW;
    g_covH = s_spTexH;
  } else {
    EnsureCoverTex(Music::CoverPath());
    g_covTex = s_coverTex;
    g_covW = s_coverTexW;
    g_covH = s_coverTexH;
  }
  // Fundido de portada: avanza cada frame y libera la capa vieja al terminar.
  if (s_fadeTex) {
    s_fadeT = (std::min)(1.0f, s_fadeT + dt * 3.4f);
    if (s_fadeT >= 1.0f) ReleaseFadeTex();
  }
}

// Dibuja UNA textura de portada (recorte centrado) o, sin textura, la placa
// del lenguaje HUD con vinilo + nota musical.
void DrawCoverTex(ImDrawList* d, unsigned int tex, int texW, int texH, const ImVec2& r0,
                  const ImVec2& r1, float rounding, float alpha, ImDrawFlags cornerFlags) {
  const float w = r1.x - r0.x;
  const float h = r1.y - r0.y;
  if (w <= 1.0f || h <= 1.0f || alpha <= 0.004f) return;
  if (tex && texW > 0 && texH > 0) {
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    const float side = (float)(std::min)(texW, texH);
    if (texW > texH) {
      const float frac = side / (float)texW;
      u0 = (1.0f - frac) * 0.5f;
      u1 = u0 + frac;
    } else if (texH > texW) {
      const float frac = side / (float)texH;
      v0 = (1.0f - frac) * 0.5f;
      v1 = v0 + frac;
    }
    d->AddImageRounded((ImTextureID)(intptr_t)tex, r0, r1, ImVec2(u0, v0), ImVec2(u1, v1),
                       FadeCol(IM_COL32(255, 255, 255, 255), alpha), rounding, cornerFlags);
  } else {
    d->AddRectFilled(r0, r1, FadeCol(C32(20, 22, 27, 255), alpha), rounding, cornerFlags);
    const ImVec2 c((r0.x + r1.x) * 0.5f, (r0.y + r1.y) * 0.5f);
    const float minSide = (std::min)(w, h);
    const float rad = minSide * 0.32f;
    d->AddCircleFilled(c, rad, FadeCol(C32(30, 33, 40, 255), alpha), 40);
    d->AddCircle(c, rad, FadeCol(C32(255, 255, 255, 22), alpha), 40, 1.0f);
    d->AddCircleFilled(c, rad * 0.18f, FadeCol(C32(12, 13, 16, 255), alpha), 20);
    Glyph(d, (ImWchar)0xf001, c, minSide * 0.22f, FadeCol(C32(255, 255, 255, 150), alpha), 0.0f);
  }
}

// Portada con CROSSFADE: la imagen anterior se desvanece sobre la nueva.
void DrawCover(ImDrawList* d, const ImVec2& r0, const ImVec2& r1, float rounding, float alpha,
               ImDrawFlags cornerFlags = ImDrawFlags_RoundCornersAll) {
  const float w = r1.x - r0.x;
  const float h = r1.y - r0.y;
  if (w <= 1.0f || h <= 1.0f) return;
  if (s_fadeTex && s_fadeT < 1.0f) {
    const float t = Smooth01(s_fadeT);
    DrawCoverTex(d, s_fadeTex, s_fadeW, s_fadeH, r0, r1, rounding, alpha * (1.0f - t), cornerFlags);
    DrawCoverTex(d, g_covTex, g_covW, g_covH, r0, r1, rounding, alpha * t, cornerFlags);
  } else {
    DrawCoverTex(d, g_covTex, g_covW, g_covH, r0, r1, rounding, alpha, cornerFlags);
  }
  d->AddRect(r0, r1, FadeCol(C32(255, 255, 255, 30), alpha), rounding, cornerFlags, 1.0f);
}

// [MP-CHUNK-2]
// ---------------------------------------------------------------------------
// Dialogo de biblioteca (selector de Windows, comdlg32)
// ---------------------------------------------------------------------------
int AddFilesViaDialog(Settings& s) {
  wchar_t buf[32768] = { 0 };
  OPENFILENAMEW ofn;
  ZeroMemory(&ofn, sizeof(ofn));
  std::wstring initialDir = WidenPath(s.musicLastDir);
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = GetForegroundWindow();
  ofn.lpstrFilter = L"Audio (mp3, wav, wma, m4a, aac, mid)\0*.mp3;*.wav;*.wma;*.m4a;*.aac;*.mid;*.midi\0Todos\0*.*\0";
  ofn.lpstrFile = buf;
  ofn.nMaxFile = 32768;
  ofn.lpstrInitialDir = initialDir.empty() ? nullptr : initialDir.c_str();
  ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_NOCHANGEDIR;
  if (!GetOpenFileNameW(&ofn)) return 0;

  std::vector<std::string> paths;
  const wchar_t* p = buf;
  const std::wstring firstToken(p);
  p += firstToken.size() + 1;
  if (*p == L'\0') {
    paths.push_back(NarrowPath(firstToken));   // archivo unico
  } else {
    while (*p) {
      const std::wstring name(p);
      paths.push_back(NarrowPath(firstToken + L"\\" + name));
      p += name.size() + 1;
    }
  }
  const int added = Music::AddPaths(paths);
  if (!paths.empty()) {
    const size_t slash = paths[0].find_last_of("\\/");
    if (slash != std::string::npos) s.musicLastDir = paths[0].substr(0, slash);
  }
  return added;
}

} // namespace

// ---------------------------------------------------------------------------
// Superficies
// ---------------------------------------------------------------------------
void OpenModal() {
  if (!s_scanDone) {
    s_scanDone = true;
    if (Music::TrackCount() == 0) Music::ScanDefaultDirs();
  }
  s_modalOpen = true;
  Sound::Play(Sound::Kind::Open);
}

void CloseModal() {
  if (s_modalOpen) {
    s_modalOpen = false;
    Sound::Play(Sound::Kind::Close);
  }
}

bool IsModalOpen() { return s_modalOpen || s_modalAnim > 0.005f; }

void OpenSheet() {
  s_sheetOpen = true;
  if (!s_scanDone) {
    s_scanDone = true;
    if (Music::TrackCount() == 0) Music::ScanDefaultDirs();
  }
  Sound::Play(Sound::Kind::Open);
}

void CloseSheet() {
  if (s_sheetOpen) {
    s_sheetOpen = false;
    Sound::Play(Sound::Kind::Close);
  }
}

bool IsSheetOpen() { return s_sheetOpen || s_sheetAnim > 0.005f; }

// [MP-CHUNK-2B]
// ---------------------------------------------------------------------------
// Integracion con la Dynamic Island (live activity de musica)
// ---------------------------------------------------------------------------
bool IslandActive(const Settings& s) {
  return s.musicIslandEnabled && NP_HasTrack(s);
}

// Estado combinado de la fuente activa (lo consumen Menu.cpp y la isla).
bool IsPlayingNow(const Settings& s) { return NP_IsPlaying(s); }

bool IsLive(const Settings& s) {
  if (!NP_HasTrack(s)) return false;
  if (UseSpotify(s)) return true;  // pista activa (sonando o en pausa)
  return Music::IsPlaying() || Music::IsPaused();
}

std::string CurrentTitle(const Settings& s) { return NP_Title(s); }
std::string CurrentArtist(const Settings& s) { return NP_Artist(s); }
float CurrentProgress(const Settings& s) { return NP_Progress(s); }

// Portada activa con su capa de fundido (la consume la capsula de la isla).
CoverDisplay GetCoverDisplay() {
  CoverDisplay c;
  c.tex = g_covTex;
  c.w = g_covW;
  c.h = g_covH;
  c.oldTex = s_fadeTex;
  c.oldW = s_fadeW;
  c.oldH = s_fadeH;
  c.fadeT = s_fadeTex ? s_fadeT : 1.0f;
  return c;
}

float IslandPillWidth(const Settings& s, ImFont* fontBold, float scaleMul) {
  if (!fontBold) return 0.0f;
  // Bloque musica EXACTO (lo pinta DrawIslandPill en este orden): portada 18
  // + hueco 7 + nombre tw + hueco 10 + ondas 15. La capsula anade 11px por
  // lado: nada queda reservado de mas (antes sobraba un hueco vacio).
  const float covW = 18.0f;
  const float wavesBlock = 15.0f;
  float tw = 0.0f;
  if (s.musicIslandShowTitle) {
    const std::string title = NP_Title(s);
    if (!title.empty()) {
      tw = fontBold->CalcTextSizeA(11.5f * scaleMul, FLT_MAX, 0.0f, title.c_str()).x;
      // Tope GENEROSO: el nombre debe leerse completo en la capsula (el Elide
      // del dibujo queda solo como red para titulos desmesurados).
      if (tw > 300.0f * scaleMul) tw = 300.0f * scaleMul;
    }
  }
  // OJO: tw ya viene en pixeles escalados; el resto se escala UNA sola vez.
  return covW * scaleMul + 7.0f * scaleMul + tw + 10.0f * scaleMul + wavesBlock * scaleMul;
}

float DrawIslandPill(ImDrawList* draw, const Settings& s, float curX, const ImVec2& p0,
                     float renderW, float renderH, float midY, float scaleMul,
                     float effAlpha, ImFont* fontBold, float intro) {
  const Visual::Theme theme = Visual::FromSettings(s);
  const bool playing = NP_IsPlaying(s);
  const float t = (float)ImGui::GetTime();
  const float ia = Smooth01(intro);          // entrada/salida de la actividad
  if (ia <= 0.004f) return curX;
  const float a = effAlpha * ia;

  // 1) PORTADA del album en el sitio del icono (crossfade al cambiar de
  //    pista; si no hay arte, la nota musical). Entra deslizando desde la izq.
  {
    const CoverDisplay cdsp = GetCoverDisplay();
    const float covS = 18.0f * scaleMul;
    const float slidX = (1.0f - ia) * -5.0f * scaleMul;
    const ImVec2 c0(curX + slidX, midY - covS * 0.5f);
    const ImVec2 c1(c0.x + covS, c0.y + covS);
    bool drew = false;
    if (s.musicIslandCover && (cdsp.tex != 0 || cdsp.oldTex != 0)) {
      auto quad = [&](unsigned int tex, int tw, int th, float qa) {
        if (!tex || tw <= 0 || th <= 0 || qa <= 0.004f) return;
        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
        const float side = (float)(std::min)(tw, th);
        if (tw > th) {
          const float f = side / (float)tw;
          u0 = (1.0f - f) * 0.5f;
          u1 = u0 + f;
        } else if (th > tw) {
          const float f = side / (float)th;
          v0 = (1.0f - f) * 0.5f;
          v1 = v0 + f;
        }
        draw->AddImageRounded((ImTextureID)(intptr_t)tex, c0, c1, ImVec2(u0, v0), ImVec2(u1, v1),
                              FadeCol(IM_COL32(255, 255, 255, 255), qa), 5.0f * scaleMul,
                              ImDrawFlags_RoundCornersAll);
      };
      if (cdsp.fadeT < 1.0f && cdsp.oldTex != 0) {
        const float f = Smooth01(cdsp.fadeT);
        quad(cdsp.oldTex, cdsp.oldW, cdsp.oldH, a * (1.0f - f));
        quad(cdsp.tex, cdsp.w, cdsp.h, a * f);
      } else {
        quad(cdsp.tex, cdsp.w, cdsp.h, a);
      }
      draw->AddRect(c0, c1, C32(255, 255, 255, (int)(42 * a)), 5.0f * scaleMul, 0, 1.0f);
      drew = true;
    }
    if (!drew) {
      Glyph(draw, (ImWchar)0xf001, ImVec2(c0.x + covS * 0.5f, midY), 12.0f * scaleMul,
            Visual::AccentAt(theme, 0.5f, a), 0.0f);
    }
    curX += covS + 7.0f * scaleMul;
  }

  // 2) SOLO el nombre de la cancion (fundido + mini deslizamiento al cambiar).
  const float ta = Smooth01(TrackAnim());
  if (s.musicIslandShowTitle) {
    // Reserva derecha: hueco 10 + ondas 15 + margen 11 (ver IslandPillWidth).
    const float maxW = (p0.x + renderW - 36.0f * scaleMul) - curX;
    const std::string shown = Elide(fontBold, 11.5f * scaleMul, NP_Title(s),
                                    (std::max)(40.0f, maxW));
    const ImVec2 tsz = fontBold->CalcTextSizeA(11.5f * scaleMul, FLT_MAX, 0.0f, shown.c_str());
    const float tdy = (1.0f - ta) * 3.0f;
    draw->AddText(fontBold, 11.5f * scaleMul, ImVec2(curX, midY - tsz.y * 0.5f + tdy),
                  C32(240, 244, 248, (int)((playing ? 235 : 185) * a * (0.35f + 0.65f * ta))),
                  shown.c_str());
    curX += tsz.x;
  }

  // 3) ONDAS de musica JUSTO a la derecha de la informacion (barras EQ o nota).
  //    El bloque queda pegado al texto: sin huecos reservados de mas.
  {
    const float maxH = 11.0f * scaleMul;
    const float wavesX = curX + 10.0f * scaleMul;
    if (s.musicIslandStyle == 1) {
      Glyph(draw, (ImWchar)0xf001, ImVec2(wavesX + 7.5f * scaleMul, midY),
            12.0f * scaleMul, Visual::AccentAt(theme, 0.5f, a), 0.0f);
    } else {
      const float barW = 2.4f * scaleMul;
      const float gap = 1.6f * scaleMul;
      static const float kPhase[4] = { 0.0f, 1.7f, 0.9f, 2.4f };
      static const float kStill[4] = { 0.45f, 0.72f, 0.55f, 0.85f };
      for (int i = 0; i < 4; ++i) {
        float frac = kStill[i];
        if (playing) frac = 0.30f + 0.70f * (0.5f + 0.5f * sinf(t * 5.2f + kPhase[i]));
        const float bh = maxH * frac * (0.4f + 0.6f * ia);
        const float bx = wavesX + (float)i * (barW + gap);
        draw->AddRectFilled(ImVec2(bx, midY + maxH * 0.5f - bh), ImVec2(bx + barW, midY + maxH * 0.5f),
                            Visual::AccentAt(theme, 0.5f, a), barW * 0.5f);
      }
    }
    curX = wavesX + 15.0f * scaleMul + 4.0f * scaleMul;   // respiro para hora/ping
  }

  // 4) Hairline de progreso al pie de la capsula (pista + avance, fundido).
  const float prog = NP_Progress(s);
  const float insetX = 12.0f * scaleMul;
  const float full = renderW - insetX * 2.0f;
  if (s.musicIslandProgress && full > 12.0f) {
    const float lineH = 1.6f * scaleMul;
    const float lineY = p0.y + renderH - lineH - 1.2f * scaleMul;
    draw->AddRectFilled(ImVec2(p0.x + insetX, lineY), ImVec2(p0.x + insetX + full, lineY + lineH),
                        C32(255, 255, 255, (int)(26 * a)), lineH * 0.5f);
    if (prog > 0.002f) {
      draw->AddRectFilled(ImVec2(p0.x + insetX, lineY),
                          ImVec2(p0.x + insetX + full * prog, lineY + lineH),
                          Visual::AccentAt(theme, 0.5f, a), lineH * 0.5f);
    }
  }
  return curX;
}

// ---------------------------------------------------------------------------
// Animaciones compartidas widget/modal (cambio de pista + progreso suave) y
// carrusel del widget: al empujarlo hacia el borde izquierdo (donde vive la
// sheet) se oculta deslizandose y reaparece al otro lado con suavidad.
// ---------------------------------------------------------------------------
static float g_trackAnim = 1.0f;   // 0..1: animacion de cambio de pista
static float g_smoothProg = 0.0f;  // progreso pintado (easing hacia el real)
static float g_lyricAnim = 1.0f;   // 0..1: animacion entre lineas de la letra

// Accesor publico (header): la capsula de la isla usa la misma animacion que el
// widget y el modal para fundir/deslizar el nombre de la cancion al cambiarla.
float TrackAnim() { return g_trackAnim; }

// Tick compartido (widget, modal e isla): crossfade de la portada, animacion de
// cambio de pista y progreso suave avanzan UNA vez por frame sea cual sea el
// consumidor visible (con el widget oculto, la capsula de la isla lo mantiene).
void Tick(const Settings& s, float dt) {
  g_adaptiveOn = s.musicAdaptiveColors;   // colores adaptativos (portada)
  static int s_tickFrame = -1;
  const int frame = ImGui::GetFrameCount();
  if (frame == s_tickFrame) return;
  s_tickFrame = frame;

  SelectCover(s, dt);

  const bool hasTrack = NP_HasTrack(s);
  if (hasTrack) {
    const std::string key = NP_Title(s) + "\x1f" + NP_Artist(s);
    static std::string s_trackKey;
    if (key != s_trackKey) {
      s_trackKey = key;
      g_trackAnim = 0.0f;   // dispara el fundido/deslizamiento de los textos
    }
  }
  g_trackAnim = (std::min)(1.0f, g_trackAnim + dt * 2.6f);
  {
    const float targetP = hasTrack ? NP_Progress(s) : 0.0f;
    const float diff = (std::fabs)(targetP - g_smoothProg);
    const float rate = (hasTrack && diff > 0.12f) ? 9.0f : 2.4f;
    g_smoothProg += (targetP - g_smoothProg) * (std::min)(1.0f, dt * rate);
  }
}

struct WidgetView {
  std::string title, artist, album;
  std::string lyric[3];
  long long lyricAt[3] = { -1, -1, -1 };  // timestamps por linea (seguimiento karaoke)
  long long pos = 0, len = 0;
  bool playing = false;
};
static WidgetView g_widgetView;  // ultimo estado pintado (para el fade de salida)

// Zona de la sheet de ajustes y cambio de lado: cuando la tarjeta entra en el
// area donde vive la sheet (borde izquierdo) YA NO se oculta ni se mueve la
// tarjeta; es la SHEET la que se anima hacia el borde derecho para dejar
// espacio, y regresa a su sitio cuando la tarjeta sale de la zona. El estado
// lo publica DrawWidget y lo consume DrawSheet (mismo hilo de render).
static bool g_widgetOverSheet = false;
static float g_sheetRect[4] = { 0.0f, 0.0f, 0.0f, 0.0f };  // x0,y0,x1,y1 pintado
static bool g_sheetRectValid = false;

// ---------------------------------------------------------------------------
// Arrastre de la tarjeta (modo "Mover en pantalla"): RAW INPUT como MOVER HUD
// — boton por GetAsyncKeyState y cursor por GetCursorPos escalado al
// DisplaySize logico; con el menu abierto el clic nunca llega al juego.
// ---------------------------------------------------------------------------
static void WidgetDrag(Settings& cfg, const ImVec2& p0, const ImVec2& p1, const ImVec2& display) {
  ImGuiIO& io = ImGui::GetIO();
  const bool lDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
  auto rawMouse = [&]() -> ImVec2 {
    POINT sp;
    if (!GetCursorPos(&sp)) return io.MousePos;
    HWND fw = GetForegroundWindow();
    if (!fw || !ScreenToClient(fw, &sp)) return io.MousePos;
    RECT cr;
    if (!GetClientRect(fw, &cr)) return io.MousePos;
    const float cw = (float)(cr.right - cr.left);
    const float ch = (float)(cr.bottom - cr.top);
    if (cw <= 1.0f || ch <= 1.0f) return io.MousePos;
    return ImVec2(sp.x * (display.x / cw), sp.y * (display.y / ch));
  };
  static bool s_dragActive = false;
  static ImVec2 s_grab(0.0f, 0.0f);
  const ImVec2 m = rawMouse();
  const bool over = (m.x >= p0.x && m.x <= p1.x && m.y >= p0.y && m.y <= p1.y);
  // La sheet vive abierta mientras se mueve la tarjeta: un clic sobre ella es
  // para la sheet (switch, scroll...) y NUNCA debe arrancar el arrastre.
  const bool overSheet = g_sheetRectValid &&
                         m.x >= g_sheetRect[0] && m.x <= g_sheetRect[2] &&
                         m.y >= g_sheetRect[1] && m.y <= g_sheetRect[3];
  if (!s_dragActive) {
    if (lDown && over && !overSheet) {
      s_dragActive = true;
      s_grab = ImVec2(m.x - p0.x, m.y - p0.y);
    }
    return;
  }
  if (!lDown) {
    s_dragActive = false;
    return;
  }
  const float w = p1.x - p0.x;
  const float h = p1.y - p0.y;
  float nx = m.x - s_grab.x;
  float ny = m.y - s_grab.y;
  nx = (std::max)(4.0f, (std::min)(nx, display.x - w - 4.0f));
  ny = (std::max)(4.0f, (std::min)(ny, display.y - h - 4.0f));
  cfg.musicWidgetX = nx;
  cfg.musicWidgetY = ny;
  // Empujarla contra el borde izquierdo NO la oculta ni la mueve: solo se
  // clampa (la sheet es la que se aparta al borde derecho; ver DrawSheet).
}

// ---------------------------------------------------------------------------
// Tarjeta flotante del reproductor (el HUD de Cloud Music)
// ---------------------------------------------------------------------------
void DrawWidget(const Settings& s, float dt, const ImVec2& display) {
  (void)dt;
  // Backstop: una excepcion del motor de musica NUNCA debe llegar al hook de
  // SwapBuffers (el JVM la convierte en un crash nativo hs_err).
  try {
  // Sondeo del motor local SIEMPRE: el fin de pista no depende de que el
  // widget este visible, y la isla tambien lee el estado.
  Music::Update();
  // Spotify: bombea la conexion + el worker de red y persiste el token nuevo.
  Spotify::Update();
  // Sin token de usuario: si la config no trae un Client ID, se usa el de la
  // app integrada (vacio = solo deteccion local de la app de escritorio).
  const std::string spClientId =
      s.musicSpotifyClientId.empty() ? std::string(Spotify::DefaultClientId())
                                     : s.musicSpotifyClientId;
  Spotify::Configure(spClientId, s.musicSpotifyRefreshEnc);
  Spotify::SetAutoOpen(s.musicSpotifyAutoOpen);
  {
    std::string newEnc;
    if (Spotify::ConsumeNewRefreshToken(&newEnc)) {
      Client::Get().settings.musicSpotifyRefreshEnc = newEnc;
    }
  }
  if (UseSpotify(s)) {
    const Spotify::Snapshot sp = Spotify::Get();
    // Letras por nombre para la pista de Spotify (".lrc" en las carpetas).
    static std::string s_spLyrTitle;
    static std::string s_spLyrArtist;
    if (sp.hasTrack && (sp.title != s_spLyrTitle || sp.artist != s_spLyrArtist)) {
      s_spLyrTitle = sp.title;
      s_spLyrArtist = sp.artist;
      // 1) .lrc local con el nombre "Artista - Titulo"; 2) si no hay, letra
      // sincronizada desde LRCLIB (la pide el worker de Spotify).
      if (!Music::LoadLyricsFor(sp.artist, sp.title)) {
        Spotify::RequestLyrics(sp.artist, sp.title, sp.album, sp.durationMs);
      }
    }
    // Recoge la letra que haya descargado el worker (texto LRC crudo) SOLO si
    // corresponde a la pista ACTUAL: si se salto de cancion mientras la
    // descarga estaba en vuelo, esa letra ya no es la exacta y se descarta.
    std::string fetchedLrc, fetchedKey;
    if (Spotify::TakeFetchedLyrics(&fetchedLrc, &fetchedKey)) {
      const std::string wantKey = sp.artist + "\x1f" + sp.title;
      if (!fetchedLrc.empty() && fetchedKey == wantKey) Music::SetLyricsFromText(fetchedLrc);
    }
    // Avisos de conexion/errores (una vez por transicion).
    static bool s_spWasLinked = false;
    static std::string s_spLastErr;
    if (sp.linked && !s_spWasLinked) {
      HUD::Notify("Cloud Music", T("Spotify conectado"), 2.5f, HUD::ToastKind::Success);
    }
    s_spWasLinked = sp.linked;
    if (!sp.lastError.empty() && sp.lastError != s_spLastErr) {
      HUD::Notify("Cloud Music", sp.lastError, 3.0f, HUD::ToastKind::Warning);
      s_spLastErr = sp.lastError;
    } else if (sp.lastError.empty()) {
      s_spLastErr.clear();
    }
  }

  // Ajustes del motor local desde la config (una vez por sesion).
  if (!s_engineSynced) {
    s_engineSynced = true;
    Music::SetVolume(s.musicVolume);
    Music::SetShuffle(s.musicShuffle);
    Music::SetRepeat(s.musicRepeat);
  }

  // --- Cambio de pista + progreso suave (compartidos con el modal) ----------
  const bool hasTrack = NP_HasTrack(s);
  const std::string npTitle = NP_Title(s);
  const std::string npArtist = NP_Artist(s);
  const std::string npAlbum = NP_Album(s);
  Tick(s, dt);   // crossfade + animaciones compartidas (una vez por frame)

  // --- Vista a pintar (con cache para el fundido de salida) -----------------
  if (hasTrack) {
    g_widgetView.title = npTitle;
    g_widgetView.artist = npArtist;
    g_widgetView.album = npAlbum;
    const int cur = NP_LyricIndex(s);
    // Animacion entre lineas de la letra: se dispara al cambiar la linea
    // activa (o la pista) y avanza cada frame; la consumen widget y modal.
    {
      static std::string s_lastLyricKey;
      static int s_lastLyricIdx = -2;
      const std::string lk = npTitle + "\x1f" + npArtist;
      if (lk != s_lastLyricKey) {
        s_lastLyricKey = lk;
        s_lastLyricIdx = cur;
        g_lyricAnim = 0.0f;
      } else if (cur != s_lastLyricIdx) {
        s_lastLyricIdx = cur;
        g_lyricAnim = 0.0f;
      }
      g_lyricAnim = (std::min)(1.0f, g_lyricAnim + dt * 4.2f);
    }
    const std::vector<Music::LyricLine>& lines = Music::Lyrics();
    for (int li = 0; li < 3; ++li) {
      g_widgetView.lyric[li].clear();
      g_widgetView.lyricAt[li] = -1;
      if (!lines.empty()) {
        const int idx = cur + li;
        if (idx >= 0 && idx < (int)lines.size()) {
          g_widgetView.lyric[li] = lines[(size_t)idx].text;
          g_widgetView.lyricAt[li] = lines[(size_t)idx].atMs;
        }
      } else if (li == 0) {
        g_widgetView.lyric[0] = T("sin letras (.lrc junto al archivo)");
      }
    }
    g_widgetView.pos = NP_Position(s);
    g_widgetView.len = NP_Length(s);
    g_widgetView.playing = NP_IsPlaying(s);
  }
  const WidgetView& v = g_widgetView;

  // Aparicion/desaparicion suave del widget completo.
  static float s_wA = 0.0f;
  const bool wantVisible = s.musicShowWidget && hasTrack;
  {
    const float sp = wantVisible ? 9.0f : 6.5f;
    s_wA += ((wantVisible ? 1.0f : 0.0f) - s_wA) * (std::min)(1.0f, dt * sp);
  }
  if (!wantVisible && s_wA <= 0.004f) return;

  const Visual::Theme theme = Visual::FromSettings(s);
  const float tNow = (float)ImGui::GetTime();

  // TAMAÑO animado: el preset se interpola (la tarjeta crece/decrece suave) y
  // APARIENCIA animada: el cambio Original <-> Horizontal hace un fundido en V
  // y la maquetacion nueva entra justo en el punto medio (sin mezclar layouts).
  const float targetScale = (s.musicCoverSize == 0) ? 0.86f : (s.musicCoverSize == 2) ? 1.18f : 1.0f;
  static float s_scaleE = -1.0f;
  if (s_scaleE < 0.0f) s_scaleE = targetScale;
  s_scaleE += (targetScale - s_scaleE) * (std::min)(1.0f, dt * 9.0f);
  const float scale = s_scaleE;

  static int s_curStyle = -1;
  static int s_pendStyle = -1;
  static float s_styleT = 1.0f;
  if (s_curStyle < 0) s_curStyle = s.musicWidgetStyle;
  if (s_pendStyle < 0 && s.musicWidgetStyle != s_curStyle) {
    s_pendStyle = s.musicWidgetStyle;
    s_styleT = 0.0f;
  }
  float styleFade = 1.0f;
  int drawStyle = s_curStyle;
  if (s_pendStyle >= 0) {
    s_styleT = (std::min)(1.0f, s_styleT + dt / 0.42f);
    if (s_styleT < 0.5f) {
      styleFade = 1.0f - Smooth01(s_styleT * 2.0f);
      drawStyle = s_curStyle;
    } else {
      styleFade = Smooth01((s_styleT - 0.5f) * 2.0f);
      drawStyle = s_pendStyle;
    }
    if (s_styleT >= 1.0f) {
      s_curStyle = s_pendStyle;
      s_pendStyle = -1;
      styleFade = 1.0f;
    }
  }

  // --- Geometria segun el ESTILO de tarjeta elegido en la sheet:
  //   0 = ORIGINAL (predeterminado): portada arriba a sangre y titulo/artista/
  //       letra/progreso/tiempos debajo, centrados (tarjeta vertical).
  //   1 = HORIZONTAL (opcional): portada cuadrada a la izquierda ocupando toda
  //       la altura y la informacion en columna a la derecha (artista arriba,
  //       titulo grande debajo, letras y progreso en linea).
  const bool horiz = (drawStyle == 1);
  // Titulo/artista SOBRE la portada (opcional; solo modo original con portada).
  const bool coverTextV = (!horiz && s.musicShowCover && s.musicTitleOnCover);
  const float ta = Smooth01(g_trackAnim);          // fundido del cambio de pista
  const float tdy = (1.0f - ta) * (horiz ? 6.0f : 7.0f);   // pequeno deslizamiento
  const float pad = (horiz ? 12.0f : 10.0f) * scale;
  const float lyricLineH = (s.musicLyricFont == 0) ? ((horiz ? 15.0f : 14.0f) * scale)
                           : (s.musicLyricFont == 1) ? ((horiz ? 18.0f : 17.0f) * scale)
                                                     : ((horiz ? 19.0f : 18.0f) * scale);
  float rowArtist = 0.0f, rowTitle = 0.0f, rowLyrics = 0.0f, rowProgress = 0.0f;
  float textH = 0.0f, coverW = 0.0f, coverH = 0.0f, rightW = 0.0f, W = 0.0f, H = 0.0f;
  if (horiz) {
    rowArtist = s.musicShowArtist ? 14.0f * scale : 0.0f;
    rowTitle = s.musicShowTitle ? 21.0f * scale : 0.0f;
    rowLyrics = s.musicShowLyrics ? (float)s.musicLyricLines * lyricLineH : 0.0f;
    rowProgress = s.musicShowProgress ? 13.0f * scale : 0.0f;
    textH = rowArtist + rowTitle + rowLyrics + rowProgress;
    H = (std::max)(56.0f * scale, textH + pad * 2.0f);
    coverW = s.musicShowCover ? H : 0.0f;   // portada cuadrada = alto
    rightW = 214.0f * scale;                // ancho de la columna
    W = coverW + pad + rightW + pad * 0.6f;
  } else {
    W = 204.0f * scale;
    coverH = s.musicShowCover ? W : 0.0f;
    float contentH = 7.0f * scale;
    if (s.musicShowTitle && !coverTextV) contentH += 20.0f * scale;
    if (s.musicShowArtist && !coverTextV) contentH += 15.0f * scale;
    if (s.musicShowLyrics) contentH += (float)s.musicLyricLines * lyricLineH;
    if (s.musicShowProgress) contentH += 11.0f * scale;
    if (s.musicShowTimes) contentH += 14.0f * scale;
    H = coverH + contentH + 9.0f * scale;
  }

  // Posicion base (memoria de la config; <0 = esquina superior derecha).
  Settings& cfg = Client::Get().settings;
  float x = cfg.musicWidgetX;
  float y = cfg.musicWidgetY;
  if (x < 0.0f) x = display.x - W - 16.0f;
  if (y < 0.0f) y = 112.0f;
  x = (std::max)(4.0f, (std::min)(x, display.x - W - 4.0f));
  y = (std::max)(4.0f, (std::min)(y, display.y - H - 4.0f));

  // Posicion final del frame: base + deslizamiento de entrada.
  const float inDy = (1.0f - Smooth01(s_wA)) * 14.0f;
  const ImVec2 p0(x, y + inDy);
  const ImVec2 p1(p0.x + W, p0.y + H);

  // Modo mover: arrastre RAW con el menu abierto O con la sheet de ajustes
  // abierta (la sheet queda abierta y la tarjeta se mueve con ella delante).
  const bool canDrag = s.musicMovable && (s.menuOpen || IsSheetOpen());
  if (canDrag) WidgetDrag(cfg, p0, p1, display);

  // Zona ocupada por la sheet (su posicion BASE, pegada al borde izquierdo):
  // si la tarjeta entra aqui, la sheet se aparta hacia el borde derecho (ver
  // DrawSheet) y regresa cuando la tarjeta sale.
  if (wantVisible && s_wA > 0.15f) {
    const float zPad = 6.0f;
    const float zW = (std::min)(410.0f, display.x - 36.0f);
    const float zH = (std::max)(300.0f, display.y - 32.0f);
    g_widgetOverSheet = (p0.x < 18.0f + zW + zPad) && (p1.x > 18.0f - zPad) &&
                        (p0.y < 16.0f + zH + zPad) && (p1.y > 16.0f - zPad);
  } else {
    g_widgetOverSheet = false;
  }

  ImDrawList* d = ImGui::GetBackgroundDrawList();
  const int wv0 = d->VtxBuffer.Size;   // marca para el fundido global del bloque

  // Placa PREMIUM: sin sombra proyectada — el acabado es el del NAVBAR (placa
  // solida + contorno oscuro + filo cenital) mas un HALO del acento (glow)
  // regulable desde la sheet (musWidgetGlow: slider 0-100 %).
  {
    // Glow del acento REGULABLE + respiracion suave cuando suena + CHROMA: el
    // color sale de NavAt, asi la rampa/chroma del tema FLUYE tambien aqui.
    const float gk = (std::max)(0.0f, (std::min)(1.0f, s.musicWidgetGlow * 0.01f));
    const float breathe = v.playing ? (0.86f + 0.14f * sinf(tNow * 2.1f)) : 1.0f;
    const float glowK = gk * (v.playing ? 1.0f : 0.45f) * breathe;
    if (glowK > 0.01f && theme.glow > 0.01f) {
      Visual::OuterGlow(d, p0, p1, 14.0f,
                        WidgetAccentAt(s, theme, 0.5f, 130.0f * glowK * theme.glow / 255.0f),
                        1.0f, 8.0f);
    }
  }
  d->AddRectFilled(p0, p1, C32(8, 8, 8, 230), 14.0f);

  if (horiz) {
    // =================== ESTILO HORIZONTAL (opcional) ======================
    // PORTADA cuadrada a la IZQUIERDA, a sangre por TODA la altura (crossfade
    // al cambiar de pista + ZOOM-settle: entra un 4% mas grande y se asienta).
    if (s.musicShowCover) {
      const float zf = 1.0f + 0.04f * (1.0f - ta);
      const ImVec2 ccz((p0.x + p0.x + coverW) * 0.5f, (p0.y + p1.y) * 0.5f);
      const ImVec2 chh(coverW * 0.5f * zf, H * 0.5f * zf);
      d->PushClipRect(ImVec2(p0.x, p0.y), ImVec2(p0.x + coverW, p1.y), true);
      DrawCover(d, ImVec2(ccz.x - chh.x, ccz.y - chh.y), ImVec2(ccz.x + chh.x, ccz.y + chh.y),
                12.0f, 1.0f, ImDrawFlags_RoundCornersLeft);
      // Costura premium: rampa del fondo de la placa en su canto derecho.
      d->AddRectFilledMultiColor(ImVec2(p0.x + coverW - 16.0f, p0.y), ImVec2(p0.x + coverW, p1.y),
                                 C32(8, 8, 8, 0), C32(8, 8, 8, 200), C32(8, 8, 8, 200), C32(8, 8, 8, 0));
      d->PopClipRect();
    }
    // Contorno del navbar por ENCIMA (rodea portada y cuerpo por igual) y filo
    // cenital que arranca despues de la portada.
    d->AddRect(p0, p1, C32(255, 255, 255, 26), 14.0f, 1.0f, 0);
    d->AddRect(p0, p1, C32(8, 9, 11, 160), 14.0f, 1.5f, 0);
    {
      const float bc = Visual::BevelCut(14.0f);
      d->AddLine(ImVec2(p0.x + coverW + 4.0f, p0.y + 0.5f), ImVec2(p1.x - bc, p0.y + 0.5f),
                 C32(255, 255, 255, 26), 1.0f);
    }
  } else {
    // ============== ESTILO ORIGINAL (predeterminado) =======================
    // Contorno y filo primero (la portada tapa la parte superior a sangre) y
    // portada con velo inferior que la funde con el cuerpo.
    d->AddRect(p0, p1, C32(255, 255, 255, 26), 14.0f, 1.0f, 0);
    d->AddRect(p0, p1, C32(8, 9, 11, 160), 14.0f, 1.5f, 0);   // outline del navbar
    {
      const float bc = Visual::BevelCut(14.0f);
      d->AddLine(ImVec2(p0.x + bc, p0.y + 0.5f), ImVec2(p1.x - bc, p0.y + 0.5f), C32(255, 255, 255, 26), 1.0f);
    }
    // (El tick compartido ya corrio en esta misma llamada.)
    if (s.musicShowCover) {
      // Zoom-settle al cambiar de pista, recortado al marco de la portada para
      // no salirse de la tarjeta.
      const float zf = 1.0f + 0.04f * (1.0f - ta);
      const ImVec2 ccz((p0.x + p1.x) * 0.5f, p0.y + coverH * 0.5f);
      const ImVec2 chh(W * 0.5f * zf, coverH * 0.5f * zf);
      d->PushClipRect(ImVec2(p0.x, p0.y), ImVec2(p1.x, p0.y + coverH), true);
      DrawCover(d, ImVec2(ccz.x - chh.x, ccz.y - chh.y), ImVec2(ccz.x + chh.x, ccz.y + chh.y),
                14.0f, 1.0f, ImDrawFlags_RoundCornersTop);
      // Velo inferior (mas alto con el texto sobre la portada) para que el
      // titulo/artista del overlay lean siempre.
      const float veilH = coverTextV ? 48.0f * scale : 26.0f;
      const int veilA = coverTextV ? 172 : 118;
      d->AddRectFilledMultiColor(ImVec2(p0.x, p0.y + coverH - veilH), ImVec2(p1.x, p0.y + coverH),
                                 C32(0, 0, 0, 0), C32(0, 0, 0, 0), C32(0, 0, 0, veilA),
                                 C32(0, 0, 0, veilA));
      d->PopClipRect();
      d->AddLine(ImVec2(p0.x + 12.0f, p0.y + coverH + 0.5f), ImVec2(p1.x - 12.0f, p0.y + coverH + 0.5f),
                 C32(255, 255, 255, 20), 1.0f);
    }
  }

  // Origen del bloque de texto segun el estilo (columna derecha vs bajo la
  // portada, centrado). `ta`/`tdy` viven mas arriba (los usa el zoom).
  const float tx = horiz ? (p0.x + coverW + pad) : (p0.x + pad);
  const float tw = horiz ? rightW : (W - pad * 2.0f);
  float cy = horiz ? (p0.y + (H - textH) * 0.5f) : (p0.y + coverH + 8.0f * scale);

  // Karaoke (SEGUIMIENTO de letra): fraccion ya cantada de la linea activa.
  float followFrac = -1.0f;
  if (s.musicShowLyrics && s.musicLyricFollow && v.lyricAt[0] >= 0) {
    followFrac = LyricFollowFrac(s, v.pos, v.lyricAt[0], v.lyricAt[1], v.len);
  }

  // Pintado de UNA linea de letra (compartido por ambos estilos): animacion
  // entre lineas, glow configurable (blanco/tema con chroma) y, con el
  // seguimiento activo, la parte ya cantada se ilumina progresivamente.
  const LyricStyle ls = LyricStyleOf(s, 12.0f);
  const float la = Smooth01(g_lyricAnim);
  auto drawLyric = [&](int li, std::string text, float baseX, float maxW, bool centerX, float y) {
    if (text.empty()) return;
    text = Elide(ls.font, ls.size, text, maxW);
    const ImVec2 szT = ls.font->CalcTextSizeA(ls.size, FLT_MAX, 0.0f, text.c_str());
    const float xx = floorf(centerX ? (baseX - szT.x * 0.5f) : baseX);
    const float yy = floorf(y);
    const float ldy = (li == 0) ? ((1.0f - la) * 4.0f) : ((1.0f - la) * 1.5f);
    const float lfa = (li == 0) ? (0.30f + 0.70f * la) : (0.55f + 0.45f * la);
    const float ry = yy + ldy;
    if (li == 0 && followFrac >= 0.0f) {
      // Base atenuada + porcion cantada en blanco con glow (karaoke).
      d->AddText(ls.font, ls.size, ImVec2(xx, ry), C32(150, 156, 168, (int)(235 * ta * lfa)),
                 text.c_str());
      const float fillW = szT.x * followFrac;
      if (fillW > 0.6f) {
        d->PushClipRect(ImVec2(xx - 2.0f, ry - 3.0f),
                        ImVec2(xx + fillW, ry + ls.size + 5.0f), true);
        DrawLyricGlowText(d, ls.font, ls.size, ImVec2(xx, ry), text.c_str(), s.musicLyricGlow,
                          theme, ta * lfa, 1.0f, s.musicLyricGlowWhite);
        d->AddText(ls.font, ls.size, ImVec2(xx, ry), C32(255, 255, 255, (int)(255 * ta * lfa)),
                   text.c_str());
        d->PopClipRect();
      }
      return;
    }
    const ImU32 col = (li == 0) ? C32(238, 242, 248, (int)(245 * ta * lfa))
                                : C32(126, 132, 144, (int)(200 * ta * lfa));
    DrawLyricGlowText(d, ls.font, ls.size, ImVec2(xx, ry), text.c_str(), s.musicLyricGlow,
                      theme, ta * lfa, (li == 0) ? 1.0f : 0.35f, s.musicLyricGlowWhite);
    d->AddText(ls.font, ls.size, ImVec2(xx, ry), col, text.c_str());
  };

  if (horiz) {
  // ARTISTA arriba: pequeño, en bold y con el color de acento del tema
  // (destacado). TITULO debajo: mas grande, blanco y con mayor peso visual.
  // Ambos con la animacion de cambio de pista (fundido + deslizamiento).
  ImFont* fTitle = FntBold();
  ImFont* fSub = FntSmall();
  const float sSize = fSub->LegacySize;     // tamaño de diseño de la small
  const float tSize = 15.0f * scale;        // titulo del bloque
  if (s.musicShowArtist) {
    const std::string shown = Elide(fSub, sSize, v.artist, tw);
    d->AddText(fTitle, sSize, ImVec2(floorf(tx), floorf(cy + tdy)),
               WidgetAccent(s, theme, ta), shown.c_str());
    cy += rowArtist;
  }
  if (s.musicShowTitle) {
    const std::string title = Elide(fTitle, tSize, v.title, tw);
    d->AddText(fTitle, tSize, ImVec2(floorf(tx), floorf(cy + tdy)),
               C32(246, 249, 252, (int)(255 * ta)), title.c_str());
    cy += rowTitle;
  }

  // LETRAS integradas bajo la informacion (pintado compartido: glow, karaoke
  // y transiciones suaves entre lineas y al cambiar de pista).
  if (s.musicShowLyrics) {
    for (int li = 0; li < s.musicLyricLines && li < 3; ++li) {
      drawLyric(li, v.lyric[li], tx, tw, false, cy + ((li == 0) ? tdy * 0.5f : 0.0f));
      cy += lyricLineH;
    }
  }

  // PROGRESO fino con los tiempos EN LINEA ([00:00] barra [03:45]) para no
  // perder el formato compacto: easing y pivote luminoso como siempre.
  if (s.musicShowProgress) {
    ImFont* fTm = FntMono();
    const float tmS = 10.0f * scale;
    const long long shownPos = v.len > 0 ? (long long)(g_smoothProg * (float)v.len) : v.pos;
    const std::string curT = FormatTime(shownPos);
    const std::string totT = v.len > 0 ? FormatTime(v.len) : "--:--";
    float barX0 = tx;
    float barX1 = tx + tw;
    if (s.musicShowTimes) {
      const ImVec2 cs = fTm->CalcTextSizeA(tmS, FLT_MAX, 0.0f, curT.c_str());
      const ImVec2 ts = fTm->CalcTextSizeA(tmS, FLT_MAX, 0.0f, totT.c_str());
      const float yTxt = floorf(cy + (rowProgress - tmS) * 0.5f);
      d->AddText(fTm, tmS, ImVec2(floorf(tx), yTxt), C32(168, 174, 186, 225), curT.c_str());
      d->AddText(fTm, tmS, ImVec2(floorf(tx + tw - ts.x), yTxt), C32(168, 174, 186, 225),
                 totT.c_str());
      barX0 = tx + cs.x + 8.0f * scale;
      barX1 = tx + tw - ts.x - 8.0f * scale;
    }
    const float barH = 3.0f * scale;
    const ImVec2 b0(barX0, floorf(cy + (rowProgress - barH) * 0.5f));
    const ImVec2 b1(barX1, b0.y + barH);
    if (b1.x > b0.x + 10.0f) {
      d->AddRectFilled(b0, b1, C32(255, 255, 255, 24), barH * 0.5f);
      const float p = g_smoothProg;
      if (p > 0.002f) {
        const ImVec2 f1(b0.x + (b1.x - b0.x) * p, b1.y);
        const float fillA = v.playing ? 1.0f : 0.6f;
        Visual::FillGradient(d, b0, f1, barH * 0.5f, FadeCol(WidgetAccentAt(s, theme, 0.0f, 1.0f), fillA),
                             FadeCol(WidgetAccentAt(s, theme, 1.0f, 1.0f), fillA), 0.0f);
        const ImVec2 head(f1.x, (b0.y + b1.y) * 0.5f);
        const float hPulse = v.playing ? (1.0f + 0.16f * sinf(tNow * 3.6f)) : 1.0f;
        if (v.playing) {
          d->AddCircleFilled(head, barH * 2.0f * hPulse, WithA(WidgetAccent(s, theme, 1.0f), 34), 16);
        }
        d->AddCircleFilled(head, barH * 0.9f * hPulse, FadeCol(C32(255, 255, 255, 240), fillA), 12);
      }
    }
    cy += rowProgress;
  }
  } else {
  // ============== ESTILO ORIGINAL (predeterminado) =======================
  ImFont* fTitle = FntBold();
  ImFont* fSub = FntSmall();
  const float tSize = fTitle->LegacySize;   // tamaño de diseño de la bold
  const float sSize = fSub->LegacySize;     // tamaño de diseño de la small
  if (coverTextV) {
    // TEXTO SOBRE LA PORTADA (opcional): titulo en grande + artista debajo,
    // anclados a la parte INFERIOR de la portada (nunca al centro literal);
    // alineacion Izquierda o Centrada segun la sheet.
    const float overPad = 10.0f * scale;
    const float overW = W - overPad * 2.0f;
    auto overX = [&](ImFont* f, float sz2, const std::string& txt) -> float {
      if (!s.musicCoverTextCentered) return floorf(p0.x + overPad);
      const ImVec2 szT = f->CalcTextSizeA(sz2, FLT_MAX, 0.0f, txt.c_str());
      return floorf(p0.x + (W - szT.x) * 0.5f);
    };
    float oy = p0.y + coverH - 8.0f * scale;
    if (s.musicShowArtist) {
      const float aSz = 10.5f * scale;
      oy -= aSz + 2.0f * scale;
      const std::string art = Elide(fSub, aSz, v.artist, overW);
      d->AddText(fSub, aSz, ImVec2(overX(fSub, aSz, art), floorf(oy + tdy)),
                 C32(206, 212, 222, (int)(235 * ta)), art.c_str());
    }
    if (s.musicShowTitle) {
      const float tSz2 = 15.5f * scale;
      oy -= tSz2 + 1.0f * scale;
      const std::string title = Elide(fTitle, tSz2, v.title, overW);
      d->AddText(fTitle, tSz2, ImVec2(overX(fTitle, tSz2, title), floorf(oy + tdy)),
                 C32(248, 250, 253, (int)(255 * ta)), title.c_str());
    }
  } else {
    // Titulo (bold) + artista/album (small), centrados, con animacion.
    // El texto se pinta al tamaño de DISEÑO de cada fuente (LegacySize).
    if (s.musicShowTitle) {
      const std::string title = Elide(fTitle, tSize, v.title, tw);
      const ImVec2 sz = fTitle->CalcTextSizeA(tSize, FLT_MAX, 0.0f, title.c_str());
      d->AddText(fTitle, tSize, ImVec2(floorf((p0.x + p1.x - sz.x) * 0.5f), floorf(cy + tdy)),
                 C32(246, 249, 252, (int)(255 * ta)), title.c_str());
      cy += 20.0f * scale;
    }
    if (s.musicShowArtist) {
      std::string sub = v.artist;
      if (!v.album.empty()) sub = sub.empty() ? v.album : (sub + "  \xC2\xB7  " + v.album);
      const std::string shown = Elide(fSub, sSize, sub, tw);
      const ImVec2 sz = fSub->CalcTextSizeA(sSize, FLT_MAX, 0.0f, shown.c_str());
      d->AddText(fSub, sSize, ImVec2(floorf((p0.x + p1.x - sz.x) * 0.5f), floorf(cy + tdy)),
                 C32(152, 158, 170, (int)(235 * ta)), shown.c_str());
      cy += 15.0f * scale;
    }
  }

  // Letra sincronizada (pintado compartido: glow, karaoke y transiciones).
  if (s.musicShowLyrics) {
    for (int li = 0; li < s.musicLyricLines && li < 3; ++li) {
      drawLyric(li, v.lyric[li], (p0.x + p1.x) * 0.5f, tw, true,
                cy + ((li == 0) ? tdy * 0.6f : 0.0f));
      cy += lyricLineH;
    }
  }

  // Progreso con easing (nunca a saltos) + pivote luminoso: barra blanca
  // brillante sobre la pista hundida.
  if (s.musicShowProgress) {
    const float barH = 4.0f * scale;
    const ImVec2 b0(tx, cy + 3.5f * scale);
    const ImVec2 b1(tx + tw, b0.y + barH);
    d->AddRectFilled(b0, b1, C32(255, 255, 255, 24), barH * 0.5f);
    const float p = g_smoothProg;
    if (p > 0.002f) {
      const ImVec2 f1(b0.x + tw * p, b1.y);
      const float fillA = v.playing ? 1.0f : 0.6f;
      Visual::FillGradient(d, b0, f1, barH * 0.5f, FadeCol(WidgetAccentAt(s, theme, 0.0f, 1.0f), fillA),
                           FadeCol(WidgetAccentAt(s, theme, 1.0f, 1.0f), fillA), 0.0f);
      const ImVec2 head(f1.x, (b0.y + b1.y) * 0.5f);
      const float hPulse = v.playing ? (1.0f + 0.16f * sinf(tNow * 3.6f)) : 1.0f;
      if (v.playing) {
        d->AddCircleFilled(head, barH * 2.1f * hPulse, WithA(WidgetAccent(s, theme, 1.0f), 34), 16);
      }
      d->AddCircleFilled(head, barH * 0.95f * hPulse, FadeCol(C32(255, 255, 255, 240), fillA), 12);
    }
    cy += 11.0f * scale;
  }
  if (s.musicShowTimes) {
    const long long shownPos = v.len > 0 ? (long long)(g_smoothProg * (float)v.len) : v.pos;
    const std::string curT = FormatTime(shownPos);
    const std::string totT = v.len > 0 ? FormatTime(v.len) : "--:--";
    ImFont* fTm = FntMono();
    const float tmS = fTm->LegacySize;   // tamaño de diseño de la mono
    d->AddText(fTm, tmS, ImVec2(floorf(tx), floorf(cy)), C32(168, 174, 186, 225), curT.c_str());
    const ImVec2 tsz = fTm->CalcTextSizeA(tmS, FLT_MAX, 0.0f, totT.c_str());
    d->AddText(fTm, tmS, ImVec2(floorf(tx + tw - tsz.x), floorf(cy)), C32(168, 174, 186, 225),
               totT.c_str());
    cy += 14.0f * scale;
  }
  }

  // Modo mover: anillo de acento sobre la tarjeta (objetivo del arrastre),
  // con un pulso suave para indicar que la tarjeta es interactiva.
  if (canDrag) {
    const int ringA = (int)(112.0f + 30.0f * (0.5f + 0.5f * sinf(tNow * 3.0f)));
    Visual::OuterGlow(d, p0, p1, 14.0f, WithA(WidgetAccent(s, theme, 1.0f), ringA), 1.0f, 5.0f);
    d->AddRect(p0, p1, WithA(WidgetAccent(s, theme, 1.0f), 200), 14.0f, 1.5f, 0);
  }

  // Fundido global del bloque (aparicion/desaparicion + cambio de apariencia).
  FadeVertsFrom(d, wv0, s_wA * styleFade);
  } catch (...) {
    // Sin widget antes que tumbar el juego.
  }
}

// [MP-CHUNK-4]
// ---------------------------------------------------------------------------
// Modal de configuracion: MUSIC PLAYER (biblioteca, letras, controles, cola)
// ---------------------------------------------------------------------------
void DrawModal(Settings& s, float dt, const ImVec2& display) {
  // Los modales viven dentro del menu: si el menu se cerro del todo, este se
  // retira solo (mismo patron que el resto de modales del cliente).
  if (!s.menuOpen) s_modalOpen = false;
  const float targetA = s_modalOpen ? 1.0f : 0.0f;
  s_modalAnim += (targetA - s_modalAnim) * (std::min)(1.0f, dt * 12.0f);
  if (s_modalAnim <= 0.002f) return;

  const float a = s_modalAnim;
  const Visual::Theme theme = Visual::FromSettings(s);
  ImFont* fBold = FntBold();
  ImFont* fSmall = FntSmall();
  ImFont* fMono = FntMono();
  ImFont* fIcon = IconFont();

  // 1) Telon: clic fuera cierra. El velo va con IM_COL32 directo (los telones
  //    son el fondo del diseno: no se traducen al modo claro).
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(display);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));
  if (ImGui::Begin("##music_scrim", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                       ImGuiWindowFlags_NoBringToFrontOnFocus)) {
    ImDrawList* sd = ImGui::GetWindowDrawList();
    sd->AddRectFilled(ImVec2(0, 0), display, FadeCol(IM_COL32(6, 9, 13, 140), a));
    ImGui::InvisibleButton("##music_scrim_click", display);
    if (ImGui::IsItemClicked(0)) CloseModal();
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);

  // 2) Placa del modal (el lenguaje de los modales del cliente).
  const float mW = 420.0f;
  const float mH = (std::min)(646.0f, display.y - 24.0f);
  float mx = floorf((display.x - mW) * 0.5f);
  float my = floorf((display.y - mH) * 0.5f - 4.0f + (1.0f - Smooth01(a)) * 16.0f);
  mx = (std::max)(4.0f, (std::min)(mx, display.x - mW - 4.0f));
  my = (std::max)(4.0f, (std::min)(my, display.y - mH - 4.0f));

  ImGui::SetNextWindowPos(ImVec2(mx, my));
  ImGui::SetNextWindowSize(ImVec2(mW, mH));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
  if (ImGui::Begin("##music_modal", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                       ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                       ImGuiWindowFlags_NoScrollWithMouse)) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const int v0 = d->VtxBuffer.Size;
    const ImVec2 p0 = ImGui::GetWindowPos();
    const ImVec2 p1(p0.x + mW, p0.y + mH);
    if (a < 0.999f) ImGui::BeginDisabled(true);

    // Sombra fuera del rect (BackgroundDrawList) + placa solida + contornos.
    Visual::OuterGlow(ImGui::GetBackgroundDrawList(), p0, p1, 18.0f,
                      FadeCol(C32(0, 0, 0, 158), a), 1.0f, 12.0f);
    d->AddRectFilled(p0, p1, C32(12, 14, 18, (int)(248 * a)), 18.0f);
    d->AddRect(p0, p1, C32(255, 255, 255, (int)(26 * a)), 18.0f, 1.0f, 0);
    d->AddRect(p0, p1, C32(58, 60, 66, (int)(210 * a)), 18.0f, 1.5f, 0);
    {
      const float bc = Visual::BevelCut(18.0f);
      d->AddLine(ImVec2(p0.x + bc, p0.y + 0.5f), ImVec2(p1.x - bc, p0.y + 0.5f),
                 C32(255, 255, 255, (int)(20 * a)), 1.0f);
    }

    // Cabecera: barra de accion + watermark de nota + titulo tracked outlined.
    const float headH = 50.0f;
    const ImVec2 h0 = p0;
    const ImVec2 h1(p1.x, p0.y + headH);
    Visual::DrawActionBar(d, ImVec2(h0.x + 6.0f, h0.y + 6.0f), ImVec2(h1.x - 6.0f, h1.y - 2.0f),
                          theme, 0.0f, a, 10.0f);
    if (fIcon) {
      d->PushClipRect(ImVec2(h0.x + 6.0f, h0.y + 6.0f), ImVec2(h1.x - 6.0f, h1.y - 2.0f), true);
      Visual::DrawIconGlyph(d, fIcon, (ImWchar)0xf001, ImVec2(h1.x - 36.0f, (h0.y + h1.y) * 0.5f),
                            38.0f, C32(255, 255, 255, (int)(24 * a)), 10.0f);
      d->PopClipRect();
    }
    ImFont* headFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : fBold);
    if (headFont) ImGui::PushFont(headFont);
    {
      const std::string up = "CLOUD MUSIC";
      const float tw = SheetUI::CalcTrackedWidth(up.c_str(), 0.5f);
      const float ty = h0.y + (headH - ImGui::GetTextLineHeight()) * 0.5f;
      SheetUI::DrawTrackedOutlinedText(d, ImVec2(p0.x + (mW - tw) * 0.5f, ty), up.c_str(),
                                       Visual::OnNav(C32(255, 255, 255, (int)(255 * a))),
                                       C32(10, 4, 6, (int)(230 * a)), 2, 0.5f);
    }
    if (headFont) ImGui::PopFont();

    // Sin boton de cerrar (a peticion del diseno): el modal se cierra con la
    // tecla ESC o con un clic fuera de la placa.

    // 3) Cuerpo: portada, pista, letra, progreso con seek y tiempos.
    const bool hasTrack = NP_HasTrack(s);
    const float padX = 18.0f;
    const float colW = mW - padX * 2.0f;
    const float colX = p0.x + padX;
    float cy = h1.y + 12.0f;

    // Lista del contexto de Spotify (album/playlist/cola): con sesion activa
    // se refresca con calma (4 s; el worker deduplica el resto) y, si hay
    // lista, la seccion de CUENTA se comprime y la portada cede altura para
    // mostrar las filas. Sin lista, el modal se queda como siempre.
    Spotify::Snapshot spModal;
    Spotify::ContextList ctxList;
    bool listMode = false;
    if (UseSpotify(s)) {
      spModal = Spotify::Get();
      if (spModal.linked) {
        static ULONGLONG s_ctxAskAt = 0;
        const ULONGLONG nowMs = GetTickCount64();
        if (nowMs - s_ctxAskAt >= 4000) {
          s_ctxAskAt = nowMs;
          Spotify::RequestContext();
        }
        ctxList = Spotify::GetContext();
      }
      listMode = spModal.linked && ctxList.has && !ctxList.items.empty();
      if (!spModal.linked && !s_ctxThumbs.empty()) ReleaseCtxThumbs();
      if (listMode && ctxList.version != s_ctxThumbVer) {
        s_ctxThumbVer = ctxList.version;
        ReleaseCtxThumbs();
      }
    }

    // Portada centrada (el hito visual del modal). Idempotente: si el widget
    // ya corrio el tick este frame, no vuelve a avanzar las animaciones.
    Tick(s, dt);
    if (s.musicShowCover) {
      // Con la lista visible la portada se recoge (transicion suave) para
      // dejar sitio a las filas.
      static float s_artHNow = 196.0f;
      s_artHNow += ((listMode ? 150.0f : 196.0f) - s_artHNow) * (std::min)(1.0f, dt * 9.0f);
      const float artH = s_artHNow;
      const ImVec2 c0(colX + (colW - artH) * 0.5f, cy);
      const ImVec2 c1(c0.x + artH, c0.y + artH);
      DrawCover(d, c0, c1, 12.0f, a);
      cy += artH + 10.0f;
    }

    // Titulo + artista (o el nombre del archivo si no hay artista).
    // Textos con la animacion de cambio de pista (deslizamiento + fundido) y
    // al tamaño NATIVO de cada fuente (sin remuestreo = nitido).
    const float taM = Smooth01(g_trackAnim);
    const float tdyM = (1.0f - taM) * 8.0f;
    const float msT = fBold->LegacySize;
    const float msS = fSmall->LegacySize;
    if (hasTrack && s.musicShowTitle) {
      const std::string title = Elide(fBold, msT, NP_Title(s), colW - 20.0f);
      const ImVec2 sz = fBold->CalcTextSizeA(msT, FLT_MAX, 0.0f, title.c_str());
      d->AddText(fBold, msT, ImVec2(floorf(colX + (colW - sz.x) * 0.5f), floorf(cy + tdyM)),
                 C32(246, 249, 252, (int)(255 * taM)), title.c_str());
      cy += 20.0f;
    }
    if (hasTrack && s.musicShowArtist) {
      const std::string artist = NP_Artist(s);
      const std::string shown = Elide(fSmall, msS, artist, colW - 20.0f);
      const ImVec2 sz = fSmall->CalcTextSizeA(msS, FLT_MAX, 0.0f, shown.c_str());
      d->AddText(fSmall, msS, ImVec2(floorf(colX + (colW - sz.x) * 0.5f), floorf(cy + tdyM)),
                 C32(150, 156, 168, (int)(235 * taM)), shown.c_str());
      cy += 15.0f;
    }
    {
      const std::string albumNow = NP_Album(s);
      if (hasTrack && s.musicShowArtist && !albumNow.empty()) {
        const std::string alb = Elide(fSmall, msS, albumNow, colW - 24.0f);
        const ImVec2 sz = fSmall->CalcTextSizeA(msS, FLT_MAX, 0.0f, alb.c_str());
        d->AddText(fSmall, msS, ImVec2(floorf(colX + (colW - sz.x) * 0.5f), floorf(cy + tdyM)),
                   C32(122, 128, 140, (int)(210 * taM)), alb.c_str());
        cy += 14.0f;
      }
    }
    if (!hasTrack) {
      const char* emptyHint = UseSpotify(s)
                                  ? T("Abre la app de Spotify y reproduce algo")
                                  : T("Añade musica con los botones de la cola");
      const ImVec2 sz = fSmall->CalcTextSizeA(11.5f, FLT_MAX, 0.0f, emptyHint);
      d->AddText(fSmall, 11.5f, ImVec2(colX + (colW - sz.x) * 0.5f, cy), C32(150, 156, 168, 235),
                 emptyHint);
      cy += 18.0f;
    }

    // Letra .lrc: linea actual en bold claro, las siguientes atenuadas.
    if (hasTrack && s.musicShowLyrics) {
      const int cur = NP_LyricIndex(s);
      const std::vector<Music::LyricLine>& lines = Music::Lyrics();
      const float laM = Smooth01(g_lyricAnim);   // animacion entre lineas
      const LyricStyle lsM = LyricStyleOf(s, 13.0f);   // tipografia configurable
      // Seguimiento karaoke: fraccion ya cantada de la linea activa.
      float mFollow = -1.0f;
      if (s.musicLyricFollow && cur >= 0 && cur < (int)lines.size()) {
        const long long at0 = lines[(size_t)cur].atMs;
        const long long at1 = (cur + 1 < (int)lines.size()) ? lines[(size_t)cur + 1].atMs : -1;
        mFollow = LyricFollowFrac(s, NP_Position(s), at0, at1, NP_Length(s));
      }
      for (int li = 0; li < s.musicLyricLines; ++li) {
        std::string lyr;
        if (!lines.empty()) {
          const int idx = cur + li;
          if (idx >= 0 && idx < (int)lines.size()) lyr = lines[(size_t)idx].text;
        } else if (li == 0) {
          lyr = T("sin letras (.lrc junto al archivo)");
        }
        if (!lyr.empty()) {
          lyr = Elide(lsM.font, lsM.size, lyr, colW - 16.0f);
          const ImVec2 sz = lsM.font->CalcTextSizeA(lsM.size, FLT_MAX, 0.0f, lyr.c_str());
          const float ldy = (li == 0) ? ((1.0f - laM) * 5.0f) : ((1.0f - laM) * 2.0f);
          const float lfa = (li == 0) ? (0.30f + 0.70f * laM) : (0.55f + 0.45f * laM);
          const float lx = floorf(colX + (colW - sz.x) * 0.5f);
          const float ly = floorf(cy + ldy);
          if (li == 0 && mFollow >= 0.0f) {
            // Seguimiento: base atenuada + porcion cantada iluminada con glow.
            d->AddText(lsM.font, lsM.size, ImVec2(lx, ly), C32(150, 156, 168, (int)(235 * lfa)),
                       lyr.c_str());
            const float fillW = sz.x * mFollow;
            if (fillW > 0.6f) {
              d->PushClipRect(ImVec2(lx - 2.0f, ly - 3.0f),
                              ImVec2(lx + fillW, ly + lsM.size + 5.0f), true);
              DrawLyricGlowText(d, lsM.font, lsM.size, ImVec2(lx, ly), lyr.c_str(),
                                s.musicLyricGlow, theme, lfa, 1.0f, s.musicLyricGlowWhite);
              d->AddText(lsM.font, lsM.size, ImVec2(lx, ly),
                         C32(255, 255, 255, (int)(255 * lfa)), lyr.c_str());
              d->PopClipRect();
            }
          } else {
            const ImU32 col = (li == 0) ? C32(245, 248, 252, (int)(250 * lfa))
                                        : C32(138, 144, 156, (int)(200 * lfa));
            // Glow configurable de la letra (activa pleno; siguientes al 35%).
            DrawLyricGlowText(d, lsM.font, lsM.size, ImVec2(lx, ly), lyr.c_str(),
                              s.musicLyricGlow, theme, lfa, (li == 0) ? 1.0f : 0.35f,
                              s.musicLyricGlowWhite);
            d->AddText(lsM.font, lsM.size, ImVec2(lx, ly), col, lyr.c_str());
          }
        }
        cy += (li == 0) ? (lsM.size + 7.0f) : (lsM.size + 4.0f);
      }
      cy += 4.0f;
    }

    // Progreso con SEEK por clic/arrastre + tiempos mono (00:37 / 02:25).
    if (hasTrack && s.musicShowProgress) {
      const float barH = 6.0f;
      const ImVec2 b0(colX, cy + 4.0f);
      const ImVec2 b1(colX + colW, b0.y + barH);
      ImGui::SetCursorScreenPos(ImVec2(b0.x, b0.y - 7.0f));
      ImGui::InvisibleButton("##music_seek", ImVec2(colW, barH + 14.0f));
      const bool seekHot = ImGui::IsItemHovered() || ImGui::IsItemActive();
      static bool s_seeking = false;
      float p = g_smoothProg;
      bool preview = false;
      if (NP_Length(s) > 0 && (ImGui::IsItemActive() || (s_seeking && ImGui::IsMouseDown(0)))) {
        const ImVec2 mp = ImGui::GetIO().MousePos;
        p = (mp.x - b0.x) / (std::max)(1.0f, colW);
        p = (std::max)(0.0f, (std::min)(1.0f, p));
        preview = true;
        if (ImGui::IsMouseReleased(0)) {
          const long long seekTo = (long long)(p * (float)NP_Length(s));
          if (UseSpotify(s)) Spotify::Seek(seekTo);
          else Music::SeekTo(seekTo);
          s_seeking = false;
        } else {
          s_seeking = true;
        }
      } else {
        s_seeking = false;
      }
      d->AddRectFilled(b0, b1, C32(255, 255, 255, 30), barH * 0.5f);
      d->AddRect(b0, b1, C32(255, 255, 255, 18), barH * 0.5f, 1.0f, 0);
      if (p > 0.002f) {
        const ImVec2 f1(b0.x + colW * p, b1.y);
        Visual::FillGradient(d, b0, f1, barH * 0.5f, Visual::NavAt(theme, 0.0f),
                             Visual::NavAt(theme, 1.0f), 0.0f);
      }
      const float thumbX = b0.x + colW * p;
      const float thumbR = (seekHot || preview) ? 6.5f : 5.0f;
      d->AddCircleFilled(ImVec2(thumbX, (b0.y + b1.y) * 0.5f), thumbR, C32(255, 255, 255, 240), 16);
      d->AddCircle(ImVec2(thumbX, (b0.y + b1.y) * 0.5f), thumbR, WithA(Visual::Nav(theme), 220), 16, 1.5f);
      if (s.musicShowTimes) {
        const long long shown = preview && NP_Length(s) > 0
                                    ? (long long)(p * (float)NP_Length(s))
                                    : (long long)(g_smoothProg * (float)NP_Length(s));
        d->AddText(fMono, 10.5f, ImVec2(b0.x, b1.y + 5.0f), C32(176, 182, 194, 225),
                   FormatTime(shown).c_str());
        const std::string totT = NP_Length(s) > 0 ? FormatTime(NP_Length(s)) : "--:--";
        const ImVec2 tsz = fMono->CalcTextSizeA(10.5f, FLT_MAX, 0.0f, totT.c_str());
        d->AddText(fMono, 10.5f, ImVec2(b1.x - tsz.x, b1.y + 5.0f), C32(176, 182, 194, 225),
                   totT.c_str());
        cy = b1.y + 21.0f;
      } else {
        cy = b1.y + 12.0f;
      }
    } else if (!hasTrack) {
      cy += 10.0f;
    }

    // 4) Controles de reproduccion (interactivos) + volumen.
    if (hasTrack && s.musicShowControls) {
      const float rowY = cy + 22.0f;
      const float cxc = p0.x + mW * 0.5f;
      const float step = 48.0f;

      auto iconButton = [&](const char* id, float bx, ImWchar cp, float px, bool accentOn) -> bool {
        const float by = rowY - 15.0f;
        ImGui::SetCursorScreenPos(ImVec2(bx, by));
        ImGui::InvisibleButton(id, ImVec2(30.0f, 30.0f));
        const bool hv = ImGui::IsItemHovered();
        if (hv) {
          Sound::Hover(id);
          d->AddCircleFilled(ImVec2(bx + 15.0f, by + 15.0f), 15.0f, C32(255, 255, 255, 22), 24);
        }
        Glyph(d, cp, ImVec2(bx + 15.0f, by + 15.0f), px,
              accentOn ? Visual::Accent(theme, a) : C32(226, 231, 238, (int)(245 * a)), 0.0f);
        return ImGui::IsItemClicked(0);
      };

      // Aleatorio (estado REAL de la fuente; se guarda en la config).
      if (iconButton("##m_shuf", cxc - step * 2.0f - 15.0f, (ImWchar)0xf074, 13.0f, NP_Shuffle(s))) {
        if (UseSpotify(s)) {
          Spotify::SetShuffle(!NP_Shuffle(s));
        } else {
          Music::SetShuffle(!Music::Shuffle());
          s.musicShuffle = Music::Shuffle();
        }
        Sound::Play(Sound::Kind::Toggle);
      }
      if (iconButton("##m_prev", cxc - step - 15.0f, (ImWchar)0xf048, 17.0f, false)) {
        if (UseSpotify(s)) Spotify::Prev();
        else Music::Prev();
        Sound::Play(Sound::Kind::Click);
      }
      // PLAY: el boton de accion del cliente, circular.
      {
        const ImVec2 pb0(cxc - 22.0f, rowY - 22.0f);
        const ImVec2 pb1(cxc + 22.0f, rowY + 22.0f);
        ImGui::SetCursorScreenPos(pb0);
        ImGui::InvisibleButton("##m_play", ImVec2(44.0f, 44.0f));
        const bool hv = ImGui::IsItemHovered();
        if (hv) Sound::Hover("md_play");
        if (ImGui::IsItemClicked(0)) {
          if (UseSpotify(s)) Spotify::TogglePlay();
          else Music::Toggle();
          Sound::Play(Sound::Kind::Toggle);
        }
        Visual::DrawActionBar(d, pb0, pb1, theme, hv ? 1.0f : 0.0f, a, 22.0f);
        Glyph(d, NP_IsPlaying(s) ? (ImWchar)0xf04c : (ImWchar)0xf04b, ImVec2(cxc, rowY),
              17.0f, Visual::OnNav(C32(255, 255, 255, (int)(255 * a))), 0.0f);
      }
      if (iconButton("##m_next", cxc + step - 15.0f, (ImWchar)0xf051, 17.0f, false)) {
        if (UseSpotify(s)) Spotify::Next();
        else Music::Next();
        Sound::Play(Sound::Kind::Click);
      }
      // Repeticion: off -> toda la cola -> una pista (badge "1").
      if (iconButton("##m_rep", cxc + step * 2.0f - 15.0f, (ImWchar)0xf363, 13.0f,
                     NP_Repeat(s) != 0)) {
        const int mode = (NP_Repeat(s) + 1) % 3;
        if (UseSpotify(s)) Spotify::SetRepeat(mode);
        else Music::SetRepeat(mode);
        s.musicRepeat = mode;
        Sound::Play(Sound::Kind::Toggle);
      }
      if (NP_Repeat(s) == 2) {
        d->AddCircleFilled(ImVec2(cxc + step * 2.0f + 8.0f, rowY + 9.0f), 6.0f,
                           WithA(Visual::Nav(theme), 255), 14);
        d->AddText(fMono, 8.5f, ImVec2(cxc + step * 2.0f + 6.2f, rowY + 4.6f),
                   Visual::OnNav(C32(255, 255, 255, 255)), "1");
      }
      cy = rowY + 30.0f;
    }

    // Volumen de la fuente activa (local = motor MCI; Spotify = su API con
    // debounce en el worker). Mientras se arrastra manda la vista previa.
    // Es un CONTROL de reproduccion: solo aparece con "Controles de
    // reproduccion" activo (junto a prev/play/next) y SOLO aqui, en el modal.
    if (hasTrack && s.musicShowControls) {
      const float vrowY = cy + 8.0f;
      const Spotify::Snapshot spVol = UseSpotify(s) ? Spotify::Get() : Spotify::Snapshot();
      const float vol01 = UseSpotify(s)
                              ? (spVol.volumePct >= 0 ? spVol.volumePct / 100.0f : 1.0f)
                              : Music::Volume();
      static float s_volPreview = -1.0f;
      const ImWchar volCp = (s_volPreview >= 0.0f ? s_volPreview : vol01) < 0.02f
                                ? (ImWchar)0xf6a9
                                : ((s_volPreview >= 0.0f ? s_volPreview : vol01) < 0.5f
                                       ? (ImWchar)0xf027
                                       : (ImWchar)0xf028);
      Glyph(d, volCp, ImVec2(colX + 8.0f, vrowY + 6.0f), 12.0f, C32(200, 206, 216, 235));
      const ImVec2 t0(colX + 24.0f, vrowY + 3.0f);
      const ImVec2 t1(t0.x + 150.0f, t0.y + 6.0f);
      ImGui::SetCursorScreenPos(ImVec2(t0.x, t0.y - 6.0f));
      ImGui::InvisibleButton("##m_vol", ImVec2(150.0f, 18.0f));
      if ((ImGui::IsItemActive() || ImGui::IsItemHovered()) && ImGui::IsMouseDown(0)) {
        const ImVec2 mp = ImGui::GetIO().MousePos;
        float v = (mp.x - t0.x) / 150.0f;
        v = (std::max)(0.0f, (std::min)(1.0f, v));
        s_volPreview = v;
        if (UseSpotify(s)) {
          Spotify::SetVolume((int)(v * 100.0f + 0.5f));
        } else {
          Music::SetVolume(v);
          s.musicVolume = v;
        }
      } else if (!ImGui::IsMouseDown(0)) {
        s_volPreview = -1.0f;
      }
      const float volShow = (s_volPreview >= 0.0f) ? s_volPreview : vol01;
      d->AddRectFilled(t0, t1, C32(255, 255, 255, 26), 3.0f);
      const float vw = 150.0f * volShow;
      if (vw > 0.5f) {
        d->AddRectFilled(t0, ImVec2(t0.x + vw, t1.y), WithA(Visual::Nav(theme), 235), 3.0f);
      }
      d->AddCircleFilled(ImVec2(t0.x + vw, (t0.y + t1.y) * 0.5f), 4.5f, C32(255, 255, 255, 240), 12);
      char volBuf[16];
      snprintf(volBuf, sizeof(volBuf), "%d%%", (int)(volShow * 100.0f + 0.5f));
      d->AddText(fMono, 10.0f, ImVec2(t1.x + 10.0f, vrowY), C32(176, 182, 194, 220), volBuf);
      cy = vrowY + 24.0f;
    }

    // 5) En Spotify: tarjeta de CUENTA (estado, dispositivo y acciones). En
    //    local: la cola con las acciones de biblioteca y la lista con scroll.
    if (UseSpotify(s) && listMode) {
      // Con lista disponible la tarjeta de CUENTA se comprime a UNA franja
      // (estado + dispositivo + acciones) y el resto del modal es la lista.
      {
        const float fh = spModal.lastError.empty() ? 30.0f : 44.0f;
        const ImVec2 fb0(colX, cy);
        const ImVec2 fb1(colX + colW, cy + fh);
        d->AddRectFilled(fb0, fb1, C32(22, 24, 28, 242), 8.0f);
        d->AddRect(fb0, fb1, C32(255, 255, 255, 26), 8.0f, 1.0f, 0);
        const float rowCY = fb0.y + 15.0f;
        const ImU32 dot = spModal.linked ? C32(29, 185, 84, 255) : C32(170, 176, 188, 210);
        d->AddCircleFilled(ImVec2(fb0.x + 15.0f, rowCY), 4.0f, dot, 12);
        std::string line = spModal.status.empty() ? std::string(T("Sin conectar")) : spModal.status;
        if (spModal.linked && !spModal.device.empty()) line += "  ·  " + spModal.device;
        line = Elide(fBold, 11.5f, line, colW - 104.0f);
        d->AddText(fBold, 11.5f, ImVec2(fb0.x + 27.0f, rowCY - 7.5f), C32(230, 235, 242, 245),
                   line.c_str());
        if (!spModal.lastError.empty()) {
          const std::string errLine = Elide(fSmall, 10.0f, spModal.lastError, colW - 40.0f);
          d->AddText(fSmall, 10.0f, ImVec2(fb0.x + 27.0f, fb0.y + 26.0f),
                     C32(232, 168, 124, 220), errLine.c_str());
        }
        // Acciones al extremo derecho: abrir la app de Spotify / desconectar.
        auto miniBtn = [&](const char* id, float bx, ImWchar cp, bool warn) -> bool {
          const ImVec2 q0(bx, rowCY - 11.0f);
          const ImVec2 q1(bx + 30.0f, rowCY + 11.0f);
          ImGui::SetCursorScreenPos(q0);
          ImGui::InvisibleButton(id, ImVec2(30.0f, 22.0f));
          const bool hv = ImGui::IsItemHovered();
          if (hv) Sound::Hover(id);
          d->AddRectFilled(q0, q1, hv ? C32(38, 40, 47, 246) : C32(26, 28, 34, 242), 7.0f);
          d->AddRect(q0, q1, hv ? C32(255, 255, 255, 56) : C32(255, 255, 255, 26), 7.0f, 1.0f, 0);
          Glyph(d, cp, ImVec2((q0.x + q1.x) * 0.5f, rowCY - 1.0f), 11.0f,
                warn ? C32(232, 150, 124, 235) : C32(210, 216, 226, 235), 0.0f);
          return ImGui::IsItemClicked(0);
        };
        if (miniBtn("##m_ctx_open", fb1.x - 70.0f, (ImWchar)0xf08e, false)) {
          Spotify::OpenApp();
          Sound::Play(Sound::Kind::Click);
        }
        if (miniBtn("##m_ctx_disc", fb1.x - 36.0f, (ImWchar)0xf011, true)) {
          Spotify::Disconnect();
          s.musicSpotifyRefreshEnc.clear();
          Config::Save(s);
          Sound::Play(Sound::Kind::Warn);
        }
        cy += fh + 8.0f;
      }
      // --- LISTA DE REPRODUCCION (fuente actual: album/playlist/cola) -------
      SheetUI::DrawSectionDivider(d, colX, cy, colW, T("LISTA DE REPRODUCCION"), theme, a);
      cy += 22.0f;
      {
        const std::string srcName =
            (ctxList.kind == 0) ? std::string(T("Cola de reproduccion")) : ctxList.label;
        const std::string headName = Elide(fBold, 11.5f, srcName, colW - 104.0f);
        d->AddText(fBold, 11.5f, ImVec2(colX + 2.0f, cy), C32(230, 235, 242, 245),
                   headName.c_str());
        char cntBuf[48];
        snprintf(cntBuf, sizeof(cntBuf), "%d %s", (int)ctxList.items.size(),
                 T((int)ctxList.items.size() == 1 ? "cancion" : "canciones"));
        const ImVec2 csz = fSmall->CalcTextSizeA(10.0f, FLT_MAX, 0.0f, cntBuf);
        d->AddText(fSmall, 10.0f, ImVec2(colX + colW - csz.x - 2.0f, cy + 1.0f),
                   C32(150, 156, 168, 210), cntBuf);
        cy += 17.0f;
      }

      // Lista con scroll propio y SIN barra visible: el flag solo oculta la
      // barra, la rueda sigue moviendo el contenido (patron de la sheet).
      const float ctxListBottom = p1.y - 12.0f;
      const float ctxListH = (std::max)(40.0f, ctxListBottom - cy);
      ImGui::SetCursorScreenPos(ImVec2(colX, cy));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      if (ImGui::BeginChild("##music_ctxlist", ImVec2(colW, ctxListH), false,
                            ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar)) {
        ImDrawList* ld = ImGui::GetWindowDrawList();
        // Origen del CONTENIDO (ya incluye el desplazamiento del scroll): al
        // girar la rueda las filas (y su hit-test) se mueven con el contenido.
        const ImVec2 lo = ImGui::GetCursorScreenPos();
        const float rowH = 36.0f;
        const int count = (int)ctxList.items.size();
        // Reserva la altura TOTAL de la lista: con el culling (solo se crean
        // las filas visibles) el child no veria mas contenido y la rueda se
        // quedaria sin rango de scroll.
        ImGui::Dummy(ImVec2(colW, (float)count * rowH));
        for (int i = 0; i < count; ++i) {
          const Spotify::ContextTrack& t = ctxList.items[(size_t)i];
          const ImVec2 r0(lo.x, lo.y + (float)i * rowH);
          const ImVec2 r1(r0.x + colW, r0.y + rowH);
          if (r1.y < lo.y - 2.0f || r0.y > lo.y + ctxListH + 2.0f) continue;
          // Miniatura: se pide y se sube SOLO la de las filas visibles.
          int tw = 0, th = 0;
          const unsigned int tex = EnsureCtxThumb(t.thumbUrl, &tw, &th);
          ImGui::SetCursorScreenPos(ImVec2(r0.x, r0.y));
          char rid[32];
          snprintf(rid, sizeof(rid), "##mc_%d", i);
          ImGui::InvisibleButton(rid, ImVec2(colW, rowH - 2.0f));
          const bool hv = ImGui::IsItemHovered();
          if (hv) Sound::Hover(rid);
          const bool isCur = (!t.uri.empty() && t.uri == ctxList.currentUri);
          if (hv) ld->AddRectFilled(r0, ImVec2(r1.x, r1.y - 2.0f), C32(255, 255, 255, 16), 7.0f);
          if (isCur) {
            ld->AddRectFilled(r0, ImVec2(r1.x, r1.y - 2.0f), C32(255, 255, 255, 10), 7.0f);
            ld->AddRectFilled(ImVec2(r0.x + 2.0f, r0.y + 7.0f), ImVec2(r0.x + 4.5f, r1.y - 9.0f),
                              WithA(Visual::Nav(theme), 235), 1.2f);
          }
          const ImVec2 t0(r0.x + 6.0f, r0.y + 4.0f);
          const ImVec2 t1(t0.x + 26.0f, t0.y + 26.0f);
          DrawCoverTex(ld, tex, tw, th, t0, t1, 6.0f, 1.0f, ImDrawFlags_RoundCornersAll);
          if (isCur) {
            // La pista en curso: velo + glifo de transporte sobre la portada.
            ld->AddRectFilled(t0, t1, C32(8, 9, 12, 120), 6.0f);
            Glyph(ld, NP_IsPlaying(s) ? (ImWchar)0xf04c : (ImWchar)0xf04b,
                  ImVec2((t0.x + t1.x) * 0.5f, (t0.y + t1.y) * 0.5f - 1.0f), 11.0f,
                  Visual::Accent(theme, a), 0.0f);
          }
          const std::string label2 = Elide(fSmall, 11.0f, t.title, colW - 36.0f - 48.0f);
          const float labelY = t.artist.empty() ? (rowH * 0.5f - 7.0f) : (rowH * 0.5f - 12.5f);
          ld->AddText(fSmall, 11.0f, ImVec2(t1.x + 8.0f, r0.y + labelY),
                      isCur ? C32(255, 255, 255, 250) : C32(200, 206, 216, (int)(hv ? 235 : 205)),
                      label2.c_str());
          if (!t.artist.empty()) {
            const std::string ar = Elide(fSmall, 9.5f, t.artist, colW - 36.0f - 48.0f);
            ld->AddText(fSmall, 9.5f, ImVec2(t1.x + 8.0f, r0.y + rowH * 0.5f + 1.5f),
                        C32(130, 136, 148, 190), ar.c_str());
          }
          if (t.durationMs > 0) {
            const std::string dur = FormatTime(t.durationMs);
            const ImVec2 dsz = fMono->CalcTextSizeA(9.5f, FLT_MAX, 0.0f, dur.c_str());
            ld->AddText(fMono, 9.5f, ImVec2(r1.x - dsz.x - 8.0f, r0.y + rowH * 0.5f - 5.5f),
                        isCur ? Visual::Accent(theme, a) : C32(120, 126, 138, 170), dur.c_str());
          }
          if (ImGui::IsItemClicked(0)) {
            if (isCur) Spotify::TogglePlay();
            else Spotify::PlayContextTrack(t.uri);
            Sound::Play(Sound::Kind::Open);
          }
        }
      }
      ImGui::EndChild();
      ImGui::PopStyleVar();
    } else if (UseSpotify(s)) {
      SheetUI::DrawSectionDivider(d, colX, cy, colW, T("CUENTA DE SPOTIFY"), theme, a);
      cy += 22.0f;
      const Spotify::Snapshot sp = Spotify::Get();
      {
        const ImVec2 st0(colX, cy);
        const ImVec2 st1(colX + colW, cy + 44.0f);
        d->AddRectFilled(st0, st1, C32(22, 24, 28, 242), 8.0f);
        d->AddRect(st0, st1, C32(255, 255, 255, 26), 8.0f, 1.0f, 0);
        const ImU32 dot = sp.linked ? C32(29, 185, 84, 255) : C32(170, 176, 188, 210);
        d->AddCircleFilled(ImVec2(st0.x + 16.0f, (st0.y + st1.y) * 0.5f), 4.0f, dot, 12);
        std::string line = sp.status.empty() ? std::string(T("Detección automática")) : sp.status;
        if ((sp.linked || sp.desktop) && !sp.device.empty()) line += "  ·  " + sp.device;
        line = Elide(fBold, 11.5f, line, colW - 40.0f);
        d->AddText(fBold, 11.5f, ImVec2(st0.x + 28.0f, st0.y + 8.0f), C32(230, 235, 242, 245),
                   line.c_str());
        if (!sp.lastError.empty()) {
          const std::string errLine = Elide(fSmall, 10.0f, sp.lastError, colW - 40.0f);
          d->AddText(fSmall, 10.0f, ImVec2(st0.x + 28.0f, st0.y + 25.0f), C32(232, 168, 124, 220),
                     errLine.c_str());
        }
        cy += 44.0f + 8.0f;
      }
      {
        const float half = (colW - 8.0f) * 0.5f;
        if (DrawSheetAction(d, ImVec2(colX, cy), ImVec2(colX + half, cy + 36.0f),
                            "##mus_open_app", T("Abrir Spotify"), theme, a)) {
          Spotify::OpenApp();
          Sound::Play(Sound::Kind::Click);
        }
        const ImVec2 b0(colX + half + 8.0f, cy);
        const ImVec2 b1(colX + colW, cy + 36.0f);
        if (sp.linked) {
          if (DrawSheetAction(d, b0, b1, "##mus_acc_disc", T("Desconectar"), theme, a)) {
            Spotify::Disconnect();
            s.musicSpotifyRefreshEnc.clear();
            Config::Save(s);
            Sound::Play(Sound::Kind::Warn);
          }
        } else {
          if (DrawSheetAction(d, b0, b1, "##mus_acc_conn", T("Conectar"), theme, a)) {
            const std::string cid = s.musicSpotifyClientId.empty()
                                        ? std::string(Spotify::DefaultClientId())
                                        : s.musicSpotifyClientId;
            if (!cid.empty()) {
              Spotify::BeginConnect(cid);
            } else {
              HUD::Notify("Cloud Music",
                          T("Detección automática activa: abre la app de Spotify"), 2.5f);
            }
            Sound::Play(Sound::Kind::Toggle);
          }
        }
        cy += 36.0f + 10.0f;
      }
      {
        const std::string note = Elide(
            fSmall, 10.0f,
            T("La conexion (Client ID y pasos) se configura en Visual Settings > Fuente"),
            colW - 8.0f);
        d->AddText(fSmall, 10.0f, ImVec2(colX + 2.0f, cy), C32(140, 146, 158, 205), note.c_str());
        cy += 18.0f;
      }
    } else
    {
      SheetUI::DrawSectionDivider(d, colX, cy, colW, T("COLA DE REPRODUCCION"), theme, a);
      cy += 22.0f;

      auto headButton = [&](const char* id, float bx, ImWchar cp, const char* label2) -> bool {
        const ImVec2 q0(bx, cy);
        const ImVec2 q1(bx + 96.0f, cy + 26.0f);
        ImGui::SetCursorScreenPos(q0);
        ImGui::InvisibleButton(id, ImVec2(96.0f, 26.0f));
        const bool hv = ImGui::IsItemHovered();
        if (hv) Sound::Hover(id);
        d->AddRectFilled(q0, q1, hv ? C32(38, 40, 47, 246) : C32(26, 28, 34, 242), 7.0f);
        d->AddRect(q0, q1, hv ? C32(255, 255, 255, 56) : C32(255, 255, 255, 26), 7.0f, 1.0f, 0);
        Glyph(d, cp, ImVec2(q0.x + 14.0f, (q0.y + q1.y) * 0.5f), 11.0f, C32(210, 216, 226, 235));
        d->AddText(fSmall, 10.5f, ImVec2(q0.x + 26.0f, (q0.y + q1.y) * 0.5f - 6.0f),
                   C32(226, 231, 238, 240), label2);
        return ImGui::IsItemClicked(0);
      };

      const float bw = 96.0f;
      const float bg = 8.0f;
      float bxx = colX + (colW - (bw * 3.0f + bg * 2.0f)) * 0.5f;
      if (headButton("##m_scan", bxx, (ImWchar)0xf07c, T("ESCANEAR"))) {
        const int addedScan = Music::ScanDefaultDirs();
        HUD::Notify("Cloud Music",
                    addedScan > 0 ? T("Biblioteca actualizada") : T("Sin novedades en las carpetas"),
                    2.2f);
        Sound::Play(Sound::Kind::Toggle);
      }
      bxx += bw + bg;
      if (headButton("##m_files", bxx, (ImWchar)0xf1c7, T("ARCHIVOS"))) {
        const int addedFiles = AddFilesViaDialog(s);
        if (addedFiles > 0) {
          HUD::Notify("Cloud Music", std::to_string(addedFiles) + T(" pistas anadidas"), 2.2f,
                      HUD::ToastKind::Success);
        }
        Sound::Play(Sound::Kind::Toggle);
      }
      bxx += bw + bg;
      if (headButton("##m_clear", bxx, (ImWchar)0xf1f8, T("VACIAR"))) {
        Music::ClearPlaylist();
        Sound::Play(Sound::Kind::Warn);
      }
      cy += 32.0f;

      // Lista con scroll propio y SIN barra visible: el flag solo oculta la
      // barra, la rueda sigue moviendo el contenido (patron de la sheet).
      const float listBottom = p1.y - 12.0f;
      const float listH = (std::max)(40.0f, listBottom - cy);
      ImGui::SetCursorScreenPos(ImVec2(colX, cy));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      if (ImGui::BeginChild("##music_queue", ImVec2(colW, listH), false,
                            ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar)) {
        ImDrawList* ld = ImGui::GetWindowDrawList();
        // Origen del CONTENIDO (ya incluye el scroll) y reserva de la altura
        // total: sin ella el culling dejaria al child sin rango de rueda.
        const ImVec2 lo = ImGui::GetCursorScreenPos();
        const float rowH = 30.0f;
        const int count = Music::TrackCount();
        ImGui::Dummy(ImVec2(colW, (float)count * rowH));
        if (count == 0) {
          // Estado vacio: glifo + indicacion (las acciones viven arriba).
          const float ey = lo.y + 6.0f;
          Glyph(ld, (ImWchar)0xf025, ImVec2(lo.x + colW * 0.5f, ey + 22.0f), 32.0f,
                C32(150, 156, 168, 170));
          const char* eT = T("Tu biblioteca esta vacia");
          const ImVec2 ez = fBold->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, eT);
          ld->AddText(fBold, 12.5f, ImVec2(lo.x + (colW - ez.x) * 0.5f, ey + 44.0f),
                      C32(228, 233, 240, 240), eT);
          const std::string eD =
              Elide(fSmall, 10.5f, T("deja tu musica en la carpeta music junto al cliente"),
                    colW - 16.0f);
          const ImVec2 dz = fSmall->CalcTextSizeA(10.5f, FLT_MAX, 0.0f, eD.c_str());
          ld->AddText(fSmall, 10.5f, ImVec2(lo.x + (colW - dz.x) * 0.5f, ey + 62.0f),
                      C32(140, 146, 158, 210), eD.c_str());
        } else {
          const int curIdx = Music::CurrentIndex();
          for (int i = 0; i < count; ++i) {
            const Music::Track* ti = Music::TrackAt(i);
            if (!ti) continue;
            const ImVec2 r0(lo.x, lo.y + (float)i * rowH);
            const ImVec2 r1(r0.x + colW, r0.y + rowH);
            if (r1.y < lo.y - 2.0f || r0.y > lo.y + listH + 2.0f) continue;
            ImGui::SetCursorScreenPos(ImVec2(r0.x, r0.y));
            char rid[32];
            snprintf(rid, sizeof(rid), "##mq_%d", i);
            ImGui::InvisibleButton(rid, ImVec2(colW, rowH - 2.0f));
            const bool hv = ImGui::IsItemHovered();
            if (hv) Sound::Hover(rid);
            const bool isCur = (i == curIdx);
            if (hv) ld->AddRectFilled(r0, ImVec2(r1.x, r1.y - 2.0f), C32(255, 255, 255, 16), 7.0f);
            if (isCur) {
              ld->AddRectFilled(r0, ImVec2(r1.x, r1.y - 2.0f), C32(255, 255, 255, 10), 7.0f);
              ld->AddRectFilled(ImVec2(r0.x + 2.0f, r0.y + 6.0f), ImVec2(r0.x + 4.5f, r1.y - 8.0f),
                                WithA(Visual::Nav(theme), 235), 1.2f);
            }
            Glyph(ld, isCur ? (ImWchar)0xf04b : (ImWchar)0xf001,
                  ImVec2(r0.x + 16.0f, r0.y + rowH * 0.5f - 1.0f), 11.0f,
                  isCur ? Visual::Accent(theme, a) : C32(150, 156, 168, 200));
            const std::string label = Elide(fSmall, 11.0f, ti->title, colW - 78.0f);
            const float labelY = ti->artist.empty() ? (rowH * 0.5f - 7.0f) : (rowH * 0.5f - 12.5f);
            ld->AddText(fSmall, 11.0f, ImVec2(r0.x + 30.0f, r0.y + labelY),
                        isCur ? C32(255, 255, 255, 250) : C32(200, 206, 216, (int)(hv ? 235 : 205)),
                        label.c_str());
            if (!ti->artist.empty()) {
              const std::string ar = Elide(fSmall, 9.5f, ti->artist, colW - 116.0f);
              ld->AddText(fSmall, 9.5f, ImVec2(r0.x + 30.0f, r0.y + rowH * 0.5f + 1.5f),
                          C32(130, 136, 148, 190), ar.c_str());
            }
            char idxBuf[16];
            snprintf(idxBuf, sizeof(idxBuf), "%02d", i + 1);
            const ImVec2 isz = fMono->CalcTextSizeA(9.5f, FLT_MAX, 0.0f, idxBuf);
            ld->AddText(fMono, 9.5f, ImVec2(r1.x - isz.x - 10.0f, r0.y + rowH * 0.5f - 5.5f),
                        isCur ? Visual::Accent(theme, a) : C32(120, 126, 138, 170), idxBuf);
            if (ImGui::IsItemClicked(0)) {
              if (!Music::PlayIndex(i)) {
                HUD::Notify("Cloud Music", T("No se pudo reproducir ese archivo"), 2.5f,
                            HUD::ToastKind::Warning);
              } else {
                Sound::Play(Sound::Kind::Open);
              }
            }
          }
        }
      }
      ImGui::EndChild();
      ImGui::PopStyleVar();
    }

    FadeVertsFrom(d, v0, a);
    if (a < 0.999f) ImGui::EndDisabled();
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
}

// [MP-CHUNK-5]
// ---------------------------------------------------------------------------
// Sheet VISUAL SETTINGS: misma geometria y lenguaje que la del Dynamic Island
// (scrim, placa deslizante, cabecera con barra de accion y watermark, widgets
// compartidos de SheetUI). Secciones: reproduccion, portada, letras,
// controles, Dynamic Island y posicion.
// ---------------------------------------------------------------------------
void DrawSheet(Settings& s, float dt, const ImVec2& display) {
  const float targetA = s_sheetOpen ? 1.0f : 0.0f;
  s_sheetAnim += (targetA - s_sheetAnim) * (std::min)(1.0f, dt * 14.0f);

  // Cambios de los widgets compartidos: persistir al cerrar la sheet.
  static bool s_sheetDirty = false;
  if (SheetUI::ConsumeDirty()) s_sheetDirty = true;
  if (s_sheetAnim <= 0.002f) {
    if (s_sheetDirty) {
      s_sheetDirty = false;
      Config::Save(s);
    }
    return;
  }

  const float alpha = s_sheetAnim;
  const Visual::Theme theme = Visual::FromSettings(s);
  ImFont* fontBold = FntBold();
  ImFont* fontSmall = FntSmall();
  ImFont* fontIcon = IconFont();

  // ESC cierra (Hooks intercepta la tecla con el menu cerrado; este camino
  // cubre el frame con el feed de ImGui ya disponible, como en la sheet del DI).
  if (s_sheetOpen && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    CloseSheet();
    return;
  }

  // 1. Telon
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(display);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));
  if (ImGui::Begin("##music_sheet_scrim", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                       ImGuiWindowFlags_NoBringToFrontOnFocus)) {
    ImDrawList* scrimDraw = ImGui::GetWindowDrawList();
    scrimDraw->AddRectFilled(ImVec2(0, 0), display, FadeCol(C32(6, 9, 13, 140), alpha));
    ImGui::InvisibleButton("##music_sheet_scrim_click", display);
    // Con el modo "mover widget" el clic en la pantalla es para ARRASTRAR la
    // tarjeta: la sheet no se cierra (ESC sigue cerrándola).
    if (ImGui::IsItemClicked(0) && !s.musicMovable) CloseSheet();
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);

  // 2. Placa flotante que entra desde la izquierda (geometria exacta del DI).
  const float padX = 18.0f;
  const float padY = 16.0f;
  const float sheetW = (std::min)(410.0f, display.x - 36.0f);
  const float sheetH = (std::max)(300.0f, display.y - padY * 2.0f);
  const float sheetHomeX = -sheetW - 20.0f + Smooth01(s_sheetAnim) * (sheetW + 20.0f + padX);
  // Cambio de lado por la tarjeta: si la tarjeta entra en el area de la sheet
  // (borde izquierdo), la sheet se anima al BORDE DERECHO para dejar espacio;
  // cuando la tarjeta sale, regresa con la misma animacion a su sitio.
  // Solo aplica con la sheet ya desplegada (a medio abrir/cerrar no importa).
  const float swingTarget = (g_widgetOverSheet && s_sheetAnim > 0.35f) ? 1.0f : 0.0f;
  static float s_sheetSwing = 0.0f;
  s_sheetSwing += (swingTarget - s_sheetSwing) * (std::min)(1.0f, dt * 7.0f);
  const float sheetSwingX = display.x - sheetW - padX;
  const float sheetX = sheetHomeX + (sheetSwingX - sheetHomeX) * Smooth01(s_sheetSwing);
  const float sheetY = padY;
  // Rect pintado este frame: el arrastre de la tarjeta ignora los clics que
  // caen sobre la sheet (para tocar un switch sin mover la tarjeta).
  g_sheetRect[0] = sheetX; g_sheetRect[1] = sheetY;
  g_sheetRect[2] = sheetX + sheetW; g_sheetRect[3] = sheetY + sheetH;
  g_sheetRectValid = true;

  ImGui::SetNextWindowPos(ImVec2(sheetX, sheetY));
  ImGui::SetNextWindowSize(ImVec2(sheetW, sheetH));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));
  if (ImGui::Begin("##music_sheet", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetWindowPos();
    const ImVec2 p1(p0.x + sheetW, p0.y + sheetH);
    const float round = 14.0f;

    d->AddRectFilled(p0, p1, C32(12, 14, 18, (int)(248 * alpha)), round);

    // Cabecera (barra de accion + watermark + titulo tracked outlined).
    const float headH = 50.0f;
    const ImVec2 h0 = p0;
    const ImVec2 h1(p1.x, p0.y + headH);
    Visual::DrawActionBar(d, ImVec2(h0.x + 6.0f, h0.y + 6.0f), ImVec2(h1.x - 6.0f, h1.y - 2.0f),
                          theme, 0.0f, alpha, 10.0f);
    if (fontIcon) {
      d->PushClipRect(ImVec2(h0.x + 6.0f, h0.y + 6.0f), ImVec2(h1.x - 6.0f, h1.y - 2.0f), true);
      Visual::DrawIconGlyph(d, fontIcon, (ImWchar)0xf1de, ImVec2(h1.x - 36.0f, (h0.y + h1.y) * 0.5f),
                            38.0f, C32(255, 255, 255, (int)(24 * alpha)), 10.0f);
      d->PopClipRect();
    }
    ImFont* headFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : fontBold);
    if (headFont) ImGui::PushFont(headFont);
    {
      const std::string up = "CLOUD MUSIC STUDIO";
      const float tw = SheetUI::CalcTrackedWidth(up.c_str(), 0.5f);
      const float ty = h0.y + (headH - ImGui::GetTextLineHeight()) * 0.5f;
      SheetUI::DrawTrackedOutlinedText(d, ImVec2(h0.x + (sheetW - tw) * 0.5f, ty), up.c_str(),
                                       Visual::OnNav(C32(255, 255, 255, (int)(255 * alpha))),
                                       C32(10, 4, 6, (int)(230 * alpha)), 2, 0.5f);
    }
    if (headFont) ImGui::PopFont();

    // 3. Contenido con scroll propio (mismos margenes de la sheet del DI).
    const float contentPad = 14.0f;
    const float colW = sheetW - contentPad * 2.0f;
    ImGui::SetCursorScreenPos(ImVec2(p0.x + contentPad, h1.y + 10.0f));
    // Scroll real SIN barra visible (NoScrollbar solo oculta la barra: la
    // rueda sigue moviendo el contenido). El dibujo va anclado al cursor de
    // la child, que ya incluye el desplazamiento.
    ImGui::BeginChild("##music_sheet_scroll", ImVec2(colW, sheetH - headH - 24.0f), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
    {
      ImDrawList* cd = ImGui::GetWindowDrawList();
      const ImVec2 ccur = ImGui::GetCursorScreenPos();
      float curY = ccur.y + 4.0f;
      const float rowX = ccur.x;

      // SECTION 0: FUENTE (archivos locales / Spotify Web API). Todo el bloque
      // vive dentro de un DROPDOWN: se puede ocultar entero con su cabecera.
      SheetUI::DrawSectionDivider(cd, rowX, curY, colW, T("FUENTE"), theme, alpha);
      curY += 22.0f;

      SheetUI::DrawSheetCollapseHeader(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 40.0f),
                                       "mus_src_dd", T("Fuente y conexion"),
                                       (ImWchar)0xf0c1, &s.musicSourceOpen, theme, alpha, dt);
      curY += 40.0f + 8.0f;

      static float s_srcEased = 1.0f;   // revelado animado del dropdown
      s_srcEased += ((s.musicSourceOpen ? 1.0f : 0.0f) - s_srcEased) *
                    (std::min)(1.0f, dt * 12.0f);
      if (s_srcEased > 0.004f) {
        // Altura total del contenido (para el recorte animado del despliegue).
        const bool spSrc = (s.musicSource == 1);
        float cH = 64.0f + 6.0f;   // Reproductor
        if (spSrc) cH += (64.0f + 6.0f) + (44.0f + 6.0f);
        const float revealH = cH * Smooth01(s_srcEased);
        const float cTop = curY;
        ImGui::PushClipRect(ImVec2(rowX - 4.0f, cTop - 8.0f),
                            ImVec2(rowX + colW + 4.0f, cTop + revealH), true);
        {
          const char* srcNames[2] = { T("Archivos locales"), "Spotify" };
          SheetUI::DrawSegmentedCard(cd, ImVec2(rowX, cTop), ImVec2(rowX + colW, cTop + 64.0f),
                                     "mus_source", T("Reproductor"), &s.musicSource, srcNames, 2,
                                     theme, alpha, dt);
        }
        if (spSrc) {
          float cy = cTop + 64.0f + 6.0f;
          const Spotify::Snapshot sp = Spotify::Get();
          // DETECCION AUTOMATICA: no hay ningun token ni Client ID que rellenar.
          // El cliente encuentra la app de Spotify y muestra lo que suena.
          {
            const ImVec2 in0(rowX, cy);
            const ImVec2 in1(rowX + colW, cy + 64.0f);
            cd->AddRectFilled(in0, in1, SUB_CARD, 8.0f);
            cd->AddRect(in0, in1, SUB_EDGE, 8.0f, 1.0f, 0);
            const float bc = Visual::BevelCut(8.0f);
            cd->AddLine(ImVec2(in0.x + bc, in0.y + 0.5f), ImVec2(in1.x - bc, in0.y + 0.5f),
                        C32(255, 255, 255, (int)(9 * alpha)), 1.0f);
            const ImU32 dot = (sp.linked || sp.desktop) ? C32(29, 185, 84, 255)
                                                        : C32(170, 176, 188, 210);
            cd->AddCircleFilled(ImVec2(in0.x + 16.0f, in0.y + 18.0f), 4.0f, dot, 12);
            SheetUI::DrawTxt(cd, fontBold, SheetUI::kFontBoldSz,
                             ImVec2(in0.x + 28.0f, in0.y + 7.0f),
                             C32(240, 244, 248, (int)(245 * alpha)),
                             T("Detección automática de Spotify"));
            std::string line;
            if (sp.hasTrack && !sp.title.empty()) {
              line = sp.title;
              if (!sp.artist.empty()) line += "  ·  " + sp.artist;
            } else {
              line = sp.status.empty() ? std::string(T("Esperando a la app de Spotify")) : sp.status;
            }
            line = Elide(fontBold, 10.5f, line, colW - 44.0f);
            cd->AddText(fontBold, 10.5f, ImVec2(in0.x + 28.0f, in0.y + 24.0f),
                        C32(210, 216, 226, 240), line.c_str());
            cy += 64.0f + 6.0f;
          }
          // Auto-apertura de la app cuando haga falta.
          SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, cy), ImVec2(rowX + colW, cy + 44.0f),
                                      "mus_sp_autoopen", T("Abrir Spotify automaticamente"),
                                      T("si la app no esta abierta al empezar"),
                                      &s.musicSpotifyAutoOpen, (ImWchar)0xf0e2, theme, alpha, dt);
          cy += 44.0f + 6.0f;
        }
        ImGui::PopClipRect();
        curY = cTop + revealH;
      }

      SheetUI::DrawSectionDivider(cd, rowX, curY, colW, T("REPRODUCCION"), theme, alpha);
      curY += 22.0f;

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_widget", T("Widget en pantalla"),
                                  T("tarjeta flotante con la pista actual"), &s.musicShowWidget,
                                  (ImWchar)0xf108, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      {
        // Estilo de la tarjeta: ORIGINAL vertical (predeterminado) u
        // HORIZONTAL compacta (portada a la izquierda a toda altura).
        const char* wdNames[2] = { T("Original"), T("Horizontal") };
        SheetUI::DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                                   "mus_widget_style", T("Diseño del widget"), &s.musicWidgetStyle,
                                   wdNames, 2, theme, alpha, dt);
        curY += 64.0f + 12.0f;
      }

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_title_cover", T("Texto sobre la portada"),
                                  T("titulo y artista dentro de la portada (modo original)"),
                                  &s.musicTitleOnCover, (ImWchar)0xf03e, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      {
        // Texto sobre la portada: alineado a la izquierda o centrado ABAJO.
        int alSel = s.musicCoverTextCentered ? 1 : 0;
        const char* alNames[2] = { T("Izquierda"), T("Centrada") };
        if (SheetUI::DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                                       "mus_cover_text_align", T("Alineacion del texto"), &alSel,
                                       alNames, 2, theme, alpha, dt)) {
          s.musicCoverTextCentered = (alSel == 1);
        }
        curY += 64.0f + 12.0f;
      }

      if (SheetUI::DrawSheetToggleRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 40.0f),
                                      "mus_move", T("Mover widget"),
                                      (ImWchar)0xf0b2, &s.musicMovable, theme, alpha, dt)) {
        HUD::Notify(s.musicMovable ? T("Modo mover reproductor") : T("Reproductor fijado"),
                    s.musicMovable ? T("arrastra la tarjeta con la sheet abierta")
                                   : T("la tarjeta vuelve a su sitio"),
                    2.0f);
      }
      curY += 40.0f + 6.0f;

      // Glow de la tarjeta: SLIDER de intensidad (0-100 %).
      SheetUI::DrawSheetSliderRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 52.0f),
                                  "mus_glow", T("Glow de la tarjeta"), &s.musicWidgetGlow,
                                  0.0f, 100.0f, "%.0f%%", theme, alpha, dt);
      curY += 52.0f + 6.0f;

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_adaptive", T("Colores de la portada"),
                                  T("glow y acentos del widget con el color del album"),
                                  &s.musicAdaptiveColors, (ImWchar)0xf53f, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      // NOTA: aleatorio, repeticion, prev/play/next y volumen son CONTROLES de
      // reproduccion y viven SOLO dentro del Music Player (modal) — aqui ya no
      // se ofrecen para no poder usarlos fuera del reproductor.

      // SECTION 2: PORTADA
      SheetUI::DrawSectionDivider(cd, rowX, curY, colW, T("PORTADA"), theme, alpha);
      curY += 22.0f;

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_cover", T("Mostrar portada"),
                                  T("cover / folder / albumart de la carpeta de la pista"),
                                  &s.musicShowCover, (ImWchar)0xf03e, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      {
        const char* sizeNames[3] = { T("Compacta"), T("Normal"), T("Grande") };
        SheetUI::DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                                   "mus_cover_size", T("Tamaño"), &s.musicCoverSize, sizeNames, 3,
                                   theme, alpha, dt);
        curY += 64.0f + 12.0f;
      }

      // SECTION 3: LETRAS
      SheetUI::DrawSectionDivider(cd, rowX, curY, colW, T("LETRAS"), theme, alpha);
      curY += 22.0f;

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_lyrics", T("Mostrar letras"),
                                  T("linea actual sincronizada (.lrc)"), &s.musicShowLyrics,
                                  (ImWchar)0xf249, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      {
        int linesSel = s.musicLyricLines - 1;   // 1..3 -> 0..2
        if (linesSel < 0) linesSel = 0;
        if (linesSel > 2) linesSel = 2;
        const char* lineNames[3] = { "1", "2", "3" };
        if (SheetUI::DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                                       "mus_lyric_lines", T("Lineas visibles"), &linesSel,
                                       lineNames, 3, theme, alpha, dt)) {
          s.musicLyricLines = linesSel + 1;
        }
        curY += 64.0f + 12.0f;
      }

      {
        // Tipografia de la letra: Normal / Bold / Encabezados (Changa, ancha).
        const char* lfNames[3] = { T("Normal"), T("Bold"), T("Encabezados") };
        SheetUI::DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                                   "mus_lyric_font", T("Tipografia de la letra"),
                                   &s.musicLyricFont, lfNames, 3, theme, alpha, dt);
        curY += 64.0f + 12.0f;
      }

      // Glow de la letra: SLIDER de intensidad (0-100 %).
      SheetUI::DrawSheetSliderRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 52.0f),
                                  "mus_lyric_glow", T("Glow de la letra"), &s.musicLyricGlow,
                                  0.0f, 100.0f, "%.0f%%", theme, alpha, dt);
      curY += 52.0f + 6.0f;

      {
        // Color del glow: BLANCO (predeterminado) o el color del tema (con
        // chroma el del tema FLUYE con el tiempo).
        int gwSel = s.musicLyricGlowWhite ? 0 : 1;
        const char* gwNames[2] = { T("Blanco"), T("Tema") };
        if (SheetUI::DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                                       "mus_lyric_glowcol", T("Color del glow"), &gwSel, gwNames, 2,
                                       theme, alpha, dt)) {
          s.musicLyricGlowWhite = (gwSel == 0);
        }
        curY += 64.0f + 12.0f;
      }

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_lyric_follow", T("Seguimiento de letra"),
                                  T("la linea se ilumina progresivamente con la cancion"),
                                  &s.musicLyricFollow, (ImWchar)0xf0e7, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      // SECTION 4: CONTROLES
      SheetUI::DrawSectionDivider(cd, rowX, curY, colW, T("CONTROLES"), theme, alpha);
      curY += 22.0f;

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_title", T("Titulo de la pista"),
                                  T("nombre de la cancion"), &s.musicShowTitle,
                                  (ImWchar)0xf02d, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_artist", T("Artista"), T("autor de la pista"),
                                  &s.musicShowArtist, (ImWchar)0xf007, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_progress", T("Barra de progreso"),
                                  T("avance de la pista"), &s.musicShowProgress,
                                  (ImWchar)0xf0c9, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_times", T("Tiempos"), T("00:00 / 00:00 en mono"),
                                  &s.musicShowTimes, (ImWchar)0xf017, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_controls", T("Controles de reproduccion"),
                                  T("prev / play / next y volumen solo dentro del Music Player"),
                                  &s.musicShowControls, (ImWchar)0xf04b, theme, alpha, dt);
      curY += 44.0f + 12.0f;

      // SECTION 5: DYNAMIC ISLAND
      SheetUI::DrawSectionDivider(cd, rowX, curY, colW, T("DYNAMIC ISLAND"), theme, alpha);
      curY += 22.0f;

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_island", T("Integrar con Dynamic Island"),
                                  T("live activity con pista y progreso"), &s.musicIslandEnabled,
                                  (ImWchar)0xf10b, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_island_cover", T("Portada del album"),
                                  T("la caratula reemplaza al icono"), &s.musicIslandCover,
                                  (ImWchar)0xf03e, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_island_title", T("Nombre de la cancion"),
                                  T("el texto de la isla es solo el titulo"), &s.musicIslandShowTitle,
                                  (ImWchar)0xf02d, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_island_prog", T("Barra de progreso"),
                                  T("el avance de la pista al pie de la isla"),
                                  &s.musicIslandProgress, (ImWchar)0xf0c9, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      {
        const char* styleNames[2] = { T("Barras EQ"), T("Nota") };
        SheetUI::DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                                   "mus_island_style", T("Ondas de musica"),
                                   &s.musicIslandStyle, styleNames, 2, theme, alpha, dt);
        curY += 64.0f + 12.0f;
      }

      SheetUI::DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                                  "mus_island_clock", T("Ocultar hora y ping"),
                                  T("mientras la actividad de musica esta activa"),
                                  &s.musicIslandHideClock, (ImWchar)0xf017, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      // SECTION 6: POSICION
      SheetUI::DrawSectionDivider(cd, rowX, curY, colW, T("POSICION"), theme, alpha);
      curY += 22.0f;

      {
        // Accion: centrar la tarjeta (vuelve a la posicion automatica).
        const ImVec2 b0(rowX, curY);
        const ImVec2 b1(rowX + colW, curY + 40.0f);
        ImGui::SetCursorScreenPos(b0);
        ImGui::InvisibleButton("##mus_center", ImVec2(colW, 40.0f));
        const bool hot = ImGui::IsItemHovered();
        if (hot) Sound::Hover("mus_center");
        if (ImGui::IsItemClicked(0)) {
          s.musicWidgetX = -1.0f;
          s.musicWidgetY = -1.0f;
          Sound::Play(Sound::Kind::Toggle);
          HUD::Notify("Cloud Music", T("Tarjeta centrada"), 2.0f);
        }
        cd->AddRectFilled(b0, b1, FadeCol(Visual::Nav(theme, alpha), hot ? 0.34f : 0.16f), 8.0f);
        cd->AddRect(b0, b1, FadeCol(Visual::Nav(theme, alpha), hot ? 0.90f : 0.50f), 8.0f, 1.2f, 0);
        Glyph(cd, (ImWchar)0xf0b2, ImVec2(b0.x + 22.0f, (b0.y + b1.y) * 0.5f), 13.0f,
              Visual::OnNav(C32(255, 255, 255, 250)));
        SheetUI::DrawTxt(cd, fontBold, SheetUI::kFontBoldSz,
                         ImVec2(b0.x + 40.0f, (b0.y + b1.y - SheetUI::kFontBoldSz) * 0.5f),
                         Visual::OnNav(C32(255, 255, 255, 250)), T("Centrar tarjeta"));
        curY += 40.0f + 6.0f;
      }

      {
        // Tarjeta informativa con la posicion real (mono no; bold clara).
        const ImVec2 in0(rowX, curY);
        const ImVec2 in1(rowX + colW, curY + 44.0f);
        cd->AddRectFilled(in0, in1, SUB_CARD, 8.0f);
        cd->AddRect(in0, in1, SUB_EDGE, 8.0f, 1.0f, 0);
        char posBuf[96];
        if (s.musicWidgetX < 0.0f || s.musicWidgetY < 0.0f) {
          snprintf(posBuf, sizeof(posBuf), "%s", T("posicion automatica"));
        } else {
          snprintf(posBuf, sizeof(posBuf), "x %.0f  ·  y %.0f", s.musicWidgetX, s.musicWidgetY);
        }
        const ImVec2 psz = fontBold->CalcTextSizeA(11.0f, FLT_MAX, 0.0f, posBuf);
        cd->AddText(fontBold, 11.0f, ImVec2(in0.x + 14.0f, (in0.y + in1.y - psz.y) * 0.5f),
                    C32(176, 182, 194, 235), posBuf);
        curY += 44.0f + 16.0f;
      }

      // Dummy final: garantiza que la ultima pieza entre completa en el rango.
      ImGui::Dummy(ImVec2(colW, 2.0f));
    }
    ImGui::EndChild();
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);
}

} // namespace MusicPlayer
} // namespace Render