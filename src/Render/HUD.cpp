#include "Render/HUD.h"
#include "Media/Rewind.h"
#include "Render/DynamicIsland.h"
#include "Render/Indicators.h"
#include "Util/I18n.h"
#include "Render/Menu.h"
#include "Render/VisualSystem.h"
#include "Render/ThemeMode.h"   // C32: traduccion de color al modo claro
#include "Modules/CombatModules.h"
#include "Modules/PlayerModules.h"
#include "Modules/SlinkyCombat.h"
#include "Modules/SlinkyMovement.h"
#include "Modules/SlinkyPlayer.h"
#include "Modules/SlinkyVisual.h"
#include "Modules/SlinkyWorld.h"
#include "Client.h"
#include "Util/Config.h"
#include "Util/ModuleList.h"
#include "IconsFontAwesome6.h"
#include "Util/Sound.h"
#include "Util/Stats.h"
#include "Util/MouseInput.h"
#include "JNI_Bridge.h"
#include "imgui.h"

#include <windows.h>
#include <GL/gl.h>
#include <vector>
#include <string>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include "Util/ImageDecode.h"

namespace Render::HUD {

// ---------------------------------------------------------------------------
// Animaciones del HUD: aparicion por bloque (watermark, info, keystrokes) y
// progreso por modulo del arraylist. Sin ellas, los elementos aparecen y
// desaparecen de golpe al alternarlos en el menu o por teclado.
// ---------------------------------------------------------------------------
static float& HudAnim(const std::string& key) {
  static std::unordered_map<std::string, float> s_map;
  return s_map[key];
}

static float EaseHud(const std::string& key, bool on, float dt, float up = 9.0f, float dn = 12.0f) {
  float& v = HudAnim(key);
  const float want = on ? 1.0f : 0.0f;
  const float sp = (want > v) ? dt * up : dt * dn;
  v += (std::max)(-sp, (std::min)(sp, want - v));
  if (v < 0.0f) v = 0.0f;
  if (v > 1.0f) v = 1.0f;
  return v;
}

// Escala el alfa de los vertices emitidos desde `start`: permite fundir un
// bloque entero del HUD dibujado con colores literales en una sola pasada.
static void ScaleAlphaFrom(ImDrawList* d, int start, float a) {
  if (!d || a >= 0.999f) return;
  if (a < 0.0f) a = 0.0f;
  for (int i = start; i < d->VtxBuffer.Size; i++) {
    ImDrawVert& v = d->VtxBuffer[i];
    const ImU32 al = (v.col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
    v.col = (v.col & ~IM_COL32_A_MASK) | ((ImU32)(al * a) << IM_COL32_A_SHIFT);
  }
}

// ---------------------------------------------------------------------------
// Estrella de 4 puntas (recurso del watermark del HUD): octogono convexo con
// 4 puntas largas (N/E/S/O) y 4 cinturas interiores, rotado como los iconos.
// ---------------------------------------------------------------------------
static void DrawStar4(ImDrawList* draw, ImVec2 c, float size, ImU32 col, float rotDeg) {
  const float R = size * 0.5f;
  const float r = R * 0.36f;                      // cintura concava
  const float rot = rotDeg * (3.14159265f / 180.0f);
  ImVec2 pts[8];
  for (int i = 0; i < 8; i++) {
    const float ang = rot + (float)i * (3.14159265f / 4.0f);
    const float rad = (i % 2 == 0) ? R : r;
    pts[i] = ImVec2(c.x + cosf(ang) * rad, c.y + sinf(ang) * rad);
  }
  draw->AddConvexPolyFilled(pts, 8, col);
}

// ---------------------------------------------------------------------------
// Placa SOLIDA del HUD (el lenguaje del modal de Keybinds / Config Manager):
// nada de vidrio. Sombra negra + relleno 8,8,8,214 + filo blanco 22 +
// outline gris oscuro 58,60,66,210 (1.5px) + filo cenital.
// ---------------------------------------------------------------------------
static void DrawSolidHudCard(ImDrawList* draw, ImVec2 pMin, ImVec2 pMax, float rounding, const Visual::Theme& theme) {
  (void)theme;   // la placa solida no depende del acento (como los modales)
  // Sombra en 2 niveles (contacto nítido + difusa), como el navbar.
  draw->AddRectFilled(ImVec2(pMin.x + 1.0f, pMin.y + 3.0f), ImVec2(pMax.x + 2.0f, pMax.y + 5.0f), C32(0, 0, 0, 72), rounding);
  draw->AddRectFilled(ImVec2(pMin.x + 2.0f, pMin.y + 4.0f), ImVec2(pMax.x + 3.0f, pMax.y + 6.0f), C32(0, 0, 0, 46), rounding + 2.0f);

  // Relleno solido (8,8,8,214 = la placa de los modales).
  draw->AddRectFilled(pMin, pMax, C32(8, 8, 8, 214), rounding);

  // Filo cenital + contorno blanco tenue + outline gris oscuro AL FINAL.
  const float cut = Visual::BevelCut(rounding);
  if (pMax.x - pMin.x > cut * 2.0f) {
    draw->AddLine(ImVec2(pMin.x + cut, pMin.y + 0.5f), ImVec2(pMax.x - cut, pMin.y + 0.5f),
                  C32(255, 255, 255, 22), 1.0f);
  }
  draw->AddRect(pMin, pMax, C32(255, 255, 255, 22), rounding, 1.0f, 0);
  draw->AddRect(pMin, pMax, C32(58, 60, 66, 210), rounding, 1.5f, 0);
}

struct Toast {
  std::string title;
  std::string message;
  float duration;
  float elapsed;
  float anim;   // 0.0 -> 1.0 (slide in) -> 0.0 (slide out)
  ToastKind kind;
  bool beeped;  // el sonido de llegada se dispara UNA vez, al mostrarse
};

static std::vector<Toast> g_toasts;
// Notify() se invoca desde el hilo del tick (Client::TickLoop) mientras Draw()
// recorre el vector en el hilo de render. Sin mutex habria race condition y
// crashes esporadicos al iterar un vector modificado en paralelo.
static std::mutex g_toastMutex;
static constexpr size_t MAX_TOASTS = 6;

void Notify(const std::string& title, const std::string& message, float duration, ToastKind kind) {
  std::lock_guard<std::mutex> lock(g_toastMutex);
  if (g_toasts.size() >= MAX_TOASTS) {
    g_toasts.erase(g_toasts.begin()); // descarta el mas antiguo
  }
  g_toasts.push_back({ title, message, duration, 0.0f, 0.0f, kind, false });
}

// ---------------------------------------------------------------------------
// NOTIFICACIONES (2026-09-18) — mismo lenguaje que el navbar y los modales.
//   - Fuera el vidrio: placa solida 8,8,8 + filo cenital + outline 58,60,66,
//     igual que los modales de Keybinds / Config Manager / Ajustes.
//   - Encabezado = barra de ACCION (Visual::DrawActionBar): titulo en Changa
//     One italic con outline (estilo sticker) e icono FA girado a la derecha,
//     GRANDE y RECORTADO por el clip del encabezado.
//   - Barra de vida ENTREcortada por segmentos que pasa de verde a ambar y a
//     rojo a medida que se agota el tiempo.
// ---------------------------------------------------------------------------
static float HudSmooth01(float v) {
  v = (std::max)(0.0f, (std::min)(1.0f, v));
  return v * v * (3.0f - 2.0f * v);
}

// Color de la barra de vida segun el tiempo RESTANTE: verde al principio,
// ambar a la mitad y rojo al final, encadenado con smoothstep (sin saltos).
static ImU32 HudLifeColor(float frac, int alpha) {
  const ImVec4 green(0.361f, 0.886f, 0.612f, 1.0f);
  const ImVec4 amber(1.000f, 0.757f, 0.369f, 1.0f);
  const ImVec4 red  (1.000f, 0.361f, 0.361f, 1.0f);
  frac = (std::max)(0.0f, (std::min)(1.0f, frac));
  ImVec4 a = red, b = amber;
  float k = frac / 0.5f;
  if (frac >= 0.5f) { a = amber; b = green; k = (frac - 0.5f) / 0.5f; }
  k = HudSmooth01(k);
  return C32((int)((a.x + (b.x - a.x) * k) * 255.0f + 0.5f),
                  (int)((a.y + (b.y - a.y) * k) * 255.0f + 0.5f),
                  (int)((a.z + (b.z - a.z) * k) * 255.0f + 0.5f), alpha);
}

// Texto "sticker": relleno + outline de radio r, caracter a caracter y con
// tracking. Es el tratamiento de los encabezados de las listas y de los modales.
static void HudStickerText(ImDrawList* d, ImFont* font, float size, ImVec2 pos, const char* text,
                           ImU32 fill, ImU32 outline, int r, float tracking) {
  if (!d || !font || !text || !*text) return;
  if (r < 1) r = 1;
  if (r > 2) r = 2;
  // En modo claro el contorno se elige como el CONTRARIO del relleno (misma
  // regla que el Menu): el sticker vive sobre la barra de accion o sobre la
  // placa clara del HUD y tiene que leer en los dos casos.
  const ImU32 edge = Visual::OutlineFor(fill, outline);
  float x = pos.x;
  for (const char* p = text; *p; p++) {
    char b[2] = { *p, 0 };
    const float cw = font->CalcTextSizeA(size, FLT_MAX, 0.0f, b).x;
    for (int oy = -r; oy <= r; oy++) {
      for (int ox = -r; ox <= r; ox++) {
        if (!ox && !oy) continue;
        d->AddText(font, size, ImVec2(x + (float)ox, pos.y + (float)oy), edge, b);
      }
    }
    d->AddText(font, size, ImVec2(x, pos.y), fill, b);
    d->AddText(font, size, ImVec2(x + 1.0f, pos.y), fill, b);
    x += cw + tracking;
  }
}

// Ancho de un texto con tracking (ASCII: un byte por caracter). Se necesita para
// centrar el titulo igual que en el encabezado de la referencia.
static float HudTrackedWidth(ImFont* font, float size, const std::string& text, float tracking) {
  if (!font || text.empty()) return 0.0f;
  float w = 0.0f;
  for (size_t i = 0; i < text.size(); i++) {
    char b[2] = { text[i], 0 };
    w += font->CalcTextSizeA(size, FLT_MAX, 0.0f, b).x;
  }
  return w + tracking * (float)(text.size() - 1);
}

// Recorta un texto con puntos suspensivos para que nunca desborde su caja.
static std::string HudFitText(ImFont* font, float size, const std::string& text, float maxW) {
  if (!font) return text;
  if (font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x <= maxW) return text;
  std::string out = text;
  while (!out.empty() &&
         font->CalcTextSizeA(size, FLT_MAX, 0.0f, (out + "...").c_str()).x > maxW) {
    out.pop_back();
  }
  return out + "...";
}

// Elige el mayor tamaño de titulo que cabe en `maxW`: el nombre del modulo sale
// a 20px (grande) y los titulos largos (T("Keybinds restauradas")) encogen por
// pasos en vez de cortarse con puntos suspensivos. Solo si ni el minimo cabe se
// recorta. Primero se prueban los pasos grandes, que son el caso comun.
static void HudFitTitleSize(ImFont* font, const std::string& text, float maxW,
                            float& outSize, std::string& outText) {
  outText = text;
  outSize = 20.0f;
  if (!font) return;
  const float steps[4] = { 20.0f, 17.0f, 15.0f, 13.0f };
  for (int i = 0; i < 4; i++) {
    outSize = steps[i];
    if (HudTrackedWidth(font, steps[i], text, 0.5f) <= maxW) return;
  }
  // Ni a 13px cabe: se recorta a ese tamano (y el ancho se recalcula).
  outText = HudFitText(font, outSize, text, maxW);
}

// Glifo Font Awesome por tipo de notificacion. El COLOR no depende del tipo: el
// icono va en blanco watermark, como los de los encabezados de las listas y de
// los modales. La forma del glifo es la que comunica el tipo.
static ImWchar HudKindGlyph(ToastKind k) {
  switch (k) {
  case ToastKind::Success: case ToastKind::Enabled: return (ImWchar)0xf00c; // CHECK
  case ToastKind::Warning:                          return (ImWchar)0xf071; // TRIANGLE_EXCLAMATION
  case ToastKind::Error:                            return (ImWchar)0xf057; // CIRCLE_XMARK
  case ToastKind::Disabled:                         return (ImWchar)0xf05e; // BAN
  default:                                          return (ImWchar)0xf05a; // CIRCLE_INFO
  }
}

// Tinta del icono del encabezado: el mismo blanco de los watermarks de los
// encabezados (nada de verde/ambar/rojo por tipo).
// Tinta de los glifos del encabezado de las notificaciones (barra de ACCION).
// Nunca un blanco fijo: en claro con el celeste de marca es tinta oscura, y con
// un color de accion oscuro sigue siendo blanco.
static inline ImU32 HudIconInk(float fade) {
  return Visual::OnNav(IM_COL32(255, 255, 255, (int)(132 * fade)));
}

// Reserva vectorial si falta fa-solid-900.ttf (misma convencion que el Menu).
static void HudKindFallback(ImDrawList* d, ToastKind k, ImVec2 c, float sz, ImU32 col) {
  const float s = sz / 20.0f;
  const float th = (std::max)(1.6f, 2.0f * s);
  switch (k) {
  case ToastKind::Success: case ToastKind::Enabled: {
    d->PathClear();
    d->PathLineTo(ImVec2(c.x - 6.0f * s, c.y + 0.5f * s));
    d->PathLineTo(ImVec2(c.x - 1.5f * s, c.y + 5.5f * s));
    d->PathLineTo(ImVec2(c.x + 6.5f * s, c.y - 5.5f * s));
    d->PathStroke(col, th, 0);
    break; }
  case ToastKind::Warning: {
    d->AddTriangle(ImVec2(c.x, c.y - 7.0f * s), ImVec2(c.x - 7.5f * s, c.y + 6.0f * s),
                   ImVec2(c.x + 7.5f * s, c.y + 6.0f * s), col, th);
    d->AddLine(ImVec2(c.x, c.y - 2.5f * s), ImVec2(c.x, c.y + 1.5f * s), col, th);
    d->AddCircleFilled(ImVec2(c.x, c.y + 4.0f * s), (std::max)(1.0f, 1.2f * s), col);
    break; }
  case ToastKind::Error: case ToastKind::Disabled: {
    d->AddCircle(c, 7.0f * s, col, 22, th);
    if (k == ToastKind::Error) {
      d->AddLine(ImVec2(c.x - 3.4f * s, c.y - 3.4f * s), ImVec2(c.x + 3.4f * s, c.y + 3.4f * s), col, th);
      d->AddLine(ImVec2(c.x + 3.4f * s, c.y - 3.4f * s), ImVec2(c.x - 3.4f * s, c.y + 3.4f * s), col, th);
    } else {
      d->AddLine(ImVec2(c.x - 4.6f * s, c.y + 4.6f * s), ImVec2(c.x + 4.6f * s, c.y - 4.6f * s), col, th);
    }
    break; }
  default: {
    d->AddCircle(c, 7.0f * s, col, 22, th);
    d->AddCircleFilled(ImVec2(c.x, c.y - 3.6f * s), (std::max)(1.0f, 1.15f * s), col);
    d->AddLine(ImVec2(c.x, c.y - 1.2f * s), ImVec2(c.x, c.y + 3.8f * s), col, th);
    break; }
  }
}

// ===========================================================================
//  Modulos VISUAL con dibujo de HUD (spec JAR module.visual)
//  Lote 3: CoordsHUD y Watermark. Se dibujan con el draw list de fondo desde el
//  hook de overlay (Hooks.cpp) justo despues de Draw().
// ===========================================================================

// CPS real: clics REALES en la ventana de 1 s -fisicos y los que genera el
// propio cliente (LeftClicker/AutoClickerV2/Triggerbot)-. Es la MISMA fuente que
// la puerta "Click aim" de AimAssist (Util/MouseInput), asi el numero del HUD y
// el comportamiento del modulo no pueden discrepar. Antes se sondeaba
// GetAsyncKeyState, que se pierde los pulsos cortos inyectados.
static int HudCpsValue() {
  return MouseInput::LeftClicksInWindow(1000);
}

// Direccion cardinal desde el yaw del jugador.
static const char* HudDirection(float yaw) {
  float y = fmodf(yaw, 360.0f);
  if (y < 0.0f) y += 360.0f;
  if (y < 22.5f || y >= 337.5f) return "S";
  if (y < 67.5f) return "SW";
  if (y < 112.5f) return "W";
  if (y < 157.5f) return "NW";
  if (y < 202.5f) return "N";
  if (y < 247.5f) return "NE";
  if (y < 292.5f) return "E";
  return "SE";
}

// Velocidad en bloques/segundo (motion horizontal por tick x 20).
static float HudSpeedBps() {
  double mx = 0.0, my = 0.0, mz = 0.0;
  if (!JNI::GetMotion(mx, my, mz)) return 0.0f;
  return (float)(sqrt(mx * mx + mz * mz) * 20.0);
}

// Color por modo del Watermark (Rise Cyan/Purple, Astolfo, Rainbow, Chroma).
static ImU32 HudModeColor(int mode, float phase) {
  const float t = (float)ImGui::GetTime();
  switch (mode) {
    case 1:
      return C32(168, 108, 255, 255);
    case 2: {
      const float k = 0.5f + 0.5f * sinf(t * 2.2f + phase);
      return C32((int)(255 * (1.0f - k) + 120 * k),
                      (int)(120 * (1.0f - k) + 190 * k),
                      (int)(170 * (1.0f - k) + 255 * k), 255);
    }
    case 3:
    case 4: {
      const float h = fmodf(t * (mode == 3 ? 0.35f : 0.2f) + phase, 1.0f);
      ImVec4 c;
      ImGui::ColorConvertHSVtoRGB(h, mode == 3 ? 0.75f : 0.85f, 1.0f, c.x, c.y, c.z);
      return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, 1.0f));
    }
    default:
      return C32(110, 214, 255, 255);
  }
}

// Linea de texto con sombra de 1px para que se lea sobre el mundo.
static void HudTextShadow(ImDrawList* d, ImFont* font, float size, ImVec2 pos,
                          ImU32 color, const std::string& text) {
  if (!d || !font || text.empty()) return;
  d->AddText(font, size, ImVec2(pos.x + 1.0f, pos.y + 1.0f), C32(0, 0, 0, 190), text.c_str());
  d->AddText(font, size, pos, color, text.c_str());
}

// ===========================================================================
//  Lote 4c: TargetESP (spec JAR visual.TargetESP)
//  Marca el objetivo mas cercano (jugadores) en el punto elegido (Cabeza/Cuerpo/
//  Pies) con circulo + cruz, ancho, alcance, color y filtro de visibilidad.
// ===========================================================================
static ImU32 TargetColor(int mode) {
  switch (mode) {
    case 1:  return C32(255, 60, 60, 255);     // Red
    case 2:  return C32(70, 120, 255, 255);    // Blue
    case 3:  return C32(255, 230, 60, 255);    // Yellow
    case 4:  return C32(245, 245, 245, 255);   // White
    case 5:  return C32(60, 255, 245, 255);    // Aqua
    case 6:  return C32(190, 90, 255, 255);    // Purple
    default: return C32(60, 255, 120, 255);    // Green
  }
}

static void DrawTargetEsp(const Settings& s) {
  if (!s.targetEspEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  JNI::EspPlayerInfo players[64];
  for (int i = 0; i < 64; ++i) players[i].dist = -1.0;
  JNI::GetEspPlayers(players, 64, s.targetEspRange, true);
  int count = 0;
  while (count < 64 && players[count].dist >= 0.0) ++count;
  if (count <= 0) return;
  int best = -1;
  for (int i = 0; i < count; ++i) {
    if (s.targetEspOnlyVisible && !players[i].visible) continue;
    if (best < 0 || players[i].dist < players[best].dist) best = i;
  }
  if (best < 0) return;
  const JNI::EspPlayerInfo& p = players[best];
  double ty = (p.minY + p.maxY) * 0.5;
  if (s.targetEspPoint == 0) ty = p.maxY - 0.15;
  else if (s.targetEspPoint == 2) ty = p.minY + 0.1;
  float sx = 0.0f, sy = 0.0f;
  if (!Visual::ProjectToScreen(cam, (p.minX + p.maxX) * 0.5, ty,
                               (p.minZ + p.maxZ) * 0.5, sx, sy)) return;
  const ImU32 col = TargetColor(s.targetEspColor);
  const float w = (s.targetEspWidth < 0.5f) ? 0.5f : s.targetEspWidth;
  const float r = 8.0f + w * 3.0f;
  draw->AddCircle(ImVec2(sx, sy), r, col, 24, w);
  draw->AddLine(ImVec2(sx - r - 4.0f, sy), ImVec2(sx - r + 2.0f, sy), col, w);
  draw->AddLine(ImVec2(sx + r - 2.0f, sy), ImVec2(sx + r + 4.0f, sy), col, w);
  draw->AddLine(ImVec2(sx, sy - r - 4.0f), ImVec2(sx, sy - r + 2.0f), col, w);
  draw->AddLine(ImVec2(sx, sy + r - 2.0f), ImVec2(sx, sy + r + 4.0f), col, w);
  (void)s.targetEspThroughWalls;
}

// Tracers (definido mas abajo).
static void DrawTracers(const Settings& s);
// MobESP / ItemESP (Lote 4d, definidos mas abajo).
static void DrawMobEsp(const Settings& s);
static void DrawItemEsp(const Settings& s);
// ChestESP (Lote 4e, definido mas abajo).
static void DrawChestEsp(const Settings& s);
// SignESP / BedESP / TNTTimer (Lote 4f, definidos mas abajo).
static void DrawSignEsp(const Settings& s);
static void DrawBedEsp(const Settings& s);
static void DrawTntTimer(const Settings& s);
// BreadCrumbs / PlayerTrail / JumpCircles (Lote 4h, definidos mas abajo).
static void DrawBreadCrumbs(const Settings& s);
static void DrawPlayerTrail(const Settings& s);
static void DrawJumpCircles(const Settings& s);
// Trajectories / Explosions (Lote 4i, definidos mas abajo).
static void DrawTrajectories(const Settings& s);
static void DrawExplosions(const Settings& s);
// BedPlates (Lote 4j, definido mas abajo).
static void DrawBedPlates(const Settings& s);
// Nametags Cloud Client (visual.NameTags): etiqueta propia con armadura/mano/vida.
static void DrawNametags(const Settings& s);
static void DrawPlayers(const Settings& s);
static void DrawBlockEsp(const Settings& s);
static void DrawPointers(const Settings& s);

// ---------------------------------------------------------------------------
//  DETALLE DEL MODULO EN EL ARRAYLIST (equivalente a Mod Overlay > Show details)
// ---------------------------------------------------------------------------
// Slinky pinta el `statusText()` de cada modulo al lado del nombre. El cliente
// no recupera Mod Overlay, asi que se reproduce lo util de esa idea dentro del
// arraylist propio: mismo dato (modo elegido o cifra principal) y el mismo
// lenguaje visual del HUD.
#define SLINKY_STATUS_CHOICE(NS)                                                   \
  {                                                                               \
    int n = 0;                                                                    \
    const NS::OptionDef* os = NS::OptionsFor(id, n);                              \
    for (int i = 0; i < n; ++i) {                                                 \
      const NS::OptionDef& o = os[i];                                             \
      if (o.type != NS::OptType::Choice || !o.key) continue;                       \
      if (std::strcmp(o.key, key) != 0) continue;                                  \
      int lc = 0;                                                                  \
      const char* const* labels = NS::Choices(o, lc);                              \
      const int ci = NS::GetChoice(o);                                             \
      if (labels && ci >= 0 && ci < lc) { out = labels[ci]; return true; }         \
    }                                                                              \
  }

static bool SlinkyStatusChoice(const char* id, const char* key, std::string& out) {
  if (!id || !key) return false;
  SLINKY_STATUS_CHOICE(SlinkyCombat)
  SLINKY_STATUS_CHOICE(SlinkyMovement)
  SLINKY_STATUS_CHOICE(SlinkyPlayer)
  SLINKY_STATUS_CHOICE(SlinkyVisual)
  SLINKY_STATUS_CHOICE(SlinkyWorld)
  return false;
}

#define SLINKY_STATUS_NUMBER(NS)                                                   \
  {                                                                               \
    if (NS::FindModule(id)) {                                                      \
      int n = 0;                                                                   \
      const NS::OptionDef* os = NS::OptionsFor(id, n);                             \
      for (int i = 0; i < n; ++i) {                                                \
        const NS::OptionDef& o = os[i];                                            \
        if (o.type == NS::OptType::Float && o.key && std::strcmp(o.key, key) == 0) {\
          value = NS::Get(o);                                                      \
          return true;                                                             \
        }                                                                          \
      }                                                                            \
    }                                                                              \
  }

static bool SlinkyStatusNumber(const char* id, const char* key, float& value) {
  if (!id || !key) return false;
  SLINKY_STATUS_NUMBER(SlinkyCombat)
  SLINKY_STATUS_NUMBER(SlinkyMovement)
  SLINKY_STATUS_NUMBER(SlinkyPlayer)
  SLINKY_STATUS_NUMBER(SlinkyVisual)
  SLINKY_STATUS_NUMBER(SlinkyWorld)
  return false;
}

#undef SLINKY_STATUS_CHOICE
#undef SLINKY_STATUS_NUMBER

static std::string SlinkyModuleStatus(const char* id) {
  struct NumStatus { const char* id; const char* key; const char* fmt; float mul; };
  static const NumStatus kNum[] = {
    { "fastplace",         "max_cps",      "%.1f",     1.0f },
    { "reach",             "distance",     "%.2f",     1.0f },
    { "timer",             "speed",        "%.2fx",    1.0f },
    { "hitboxes",          "expand",       "%.2f",     1.0f },
    { "backtrack",         "delay",        "%.0fms",   1.0f },
    { "keepsprint",        "motion_mult",  "%.0f%%",   100.0f },
    { "lagrange",          "delay",        "%.0fms",   1.0f },
    { "fastmine",          "speed",        "%.2fx",    1.0f },
    { "knockbackdelay",    "max_delay",    "%.0fms",   1.0f },
    { "knockbackdisplace", "angle",        "%.0f\xC2\xB0", 1.0f },
  };
  if (!id) return {};
  for (const NumStatus& n : kNum) {
    if (std::strcmp(id, n.id) != 0) continue;
    float v = 0.0f;
    if (!SlinkyStatusNumber(id, n.key, v)) continue;
    char buf[48];
    snprintf(buf, sizeof(buf), n.fmt, (double)(v * n.mul));
    return buf;
  }
  static const char* kChoiceKeys[] = { "mode", "style", "pattern", "direction" };
  for (const char* key : kChoiceKeys) {
    std::string out;
    if (SlinkyStatusChoice(id, key, out)) return out;
  }
  return {};
}

void DrawVisualModules(const Settings& s) {
  // Modulos RENDER integrados de Slinky (mod_overlay/notifications/gui fuera).
  // Los renderers historicos se reutilizan con una copia de Settings mapeada
  // desde las opciones Slinky.
  // Player ESP (overlay). El Chams ya NO se dibuja aqui: es el pase GL real
  // (glPolygonOffset -3000000) enganchado en Hooks.cpp, como en SlinkyFX.
  if (SlinkyVisual::IsEnabled(s, "player_esp")) {
    DrawPlayers(SlinkyVisual::BuildMapped("player_esp", s));
  }
  if (SlinkyVisual::IsEnabled(s, "chest_esp")) {
    DrawChestEsp(SlinkyVisual::BuildMapped("chest_esp", s));
  }
  if (SlinkyVisual::IsEnabled(s, "item_esp")) {
    DrawItemEsp(SlinkyVisual::BuildMapped("item_esp", s));
  }
  if (s.nametagEnabled) {
    DrawNametags(s);
  }
  if (SlinkyVisual::IsEnabled(s, "name_tags")) {
    DrawNametags(SlinkyVisual::BuildMapped("name_tags", s));
  }
  if (SlinkyVisual::IsEnabled(s, "trajectories")) {
    DrawTrajectories(SlinkyVisual::BuildMapped("trajectories", s));
  }
  if (SlinkyVisual::IsEnabled(s, "indicators")) {
    ImDrawList* bgDraw = ImGui::GetBackgroundDrawList();
    if (bgDraw) {
      const ImGuiIO& io = ImGui::GetIO();
      Settings local = SlinkyVisual::BuildMapped("indicators", s);
      Render::Indicators::Render(bgDraw, local, io.DisplaySize.x, io.DisplaySize.y);
    }
  }
  if (SlinkyVisual::IsEnabled(s, "block_esp")) {
    DrawBlockEsp(s);
  }
  if (SlinkyVisual::IsEnabled(s, "pointers")) {
    DrawPointers(s);
  }
  
  // BridgeAssist: Contador de bloques colocados (Vape 4.21 / Rise style)
  if (s.bridgeAssistEnabled && s.bridgeAssistShowCounter) {
    int bCount = Modules::Player::BridgeAssist::GetManualPlacedCount();
    if (bCount > 0) {
      ImDrawList* bgDraw = ImGui::GetBackgroundDrawList();
      if (bgDraw) {
        ImFont* bold = Render::BoldFont() ? Render::BoldFont() : Render::BodyFont();
        if (bold) {
          const ImGuiIO& io = ImGui::GetIO();
          char bBuf[32];
          snprintf(bBuf, sizeof(bBuf), "%d blocks", bCount);
          const float fSize = 13.0f;
          ImVec2 tSz = bold->CalcTextSizeA(fSize, FLT_MAX, 0.0f, bBuf);
          const float cx = io.DisplaySize.x * 0.5f;
          const float cy = io.DisplaySize.y * 0.5f + 30.0f;
          const ImVec2 p0(cx - tSz.x * 0.5f - 6.0f, cy - 2.0f);
          const ImVec2 p1(cx + tSz.x * 0.5f + 6.0f, cy + tSz.y + 2.0f);
          bgDraw->AddRectFilled(p0, p1, C32(18, 20, 24, 210), 4.0f);
          bgDraw->AddRect(p0, p1, C32(255, 255, 255, 25), 4.0f);
          HudTextShadow(bgDraw, bold, fSize, ImVec2(cx - tSz.x * 0.5f, cy), C32(255, 255, 255, 245), bBuf);
        }
      }
    }
  }
  if (!s.visualCoordsEnabled && !s.visualWmEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  ImFont* body = Render::BodyFont();
  ImFont* bold = Render::BoldFont();
  if (!body) return;

  // --- CoordsHUD (spec JAR visual.CoordsHUD) ------------------------------
  if (s.visualCoordsEnabled) {
    double px = 0.0, py = 0.0, pz = 0.0;
    float yaw = 0.0f, pitch = 0.0f;
    std::vector<std::string> lines;
    if (JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
      char buf[112];
      if (s.visualCoordsShowCoords) {
        snprintf(buf, sizeof(buf), "XYZ: %.1f / %.1f / %.1f", px, py, pz);
        lines.push_back(buf);
      }
      if (s.visualCoordsShowDirection) lines.push_back(std::string("Facing: ") + HudDirection(yaw));
      if (s.visualCoordsShowBiome) {
        std::string biome;
        if (JNI::GetBiomeName(biome)) lines.push_back(std::string("Biome: ") + biome);
      }
      if (s.visualCoordsShowFps) {
        int fps = 0;
        if (JNI::GetFps(fps)) {
          snprintf(buf, sizeof(buf), "FPS: %d", fps);
          lines.push_back(buf);
        }
      }
      if (s.visualCoordsShowCps) {
        snprintf(buf, sizeof(buf), "CPS: %d", HudCpsValue());
        lines.push_back(buf);
      }
      if (s.visualCoordsShowSpeed) {
        snprintf(buf, sizeof(buf), "Speed: %.2f b/s", HudSpeedBps());
        lines.push_back(buf);
      }
    }
    if (!lines.empty()) {
      const float size = ImGui::GetFontSize();
      const float lineH = size + 1.0f;
      const float pad = 3.0f;
      float maxW = 0.0f;
      for (const auto& l : lines) {
        const float w = body->CalcTextSizeA(size, FLT_MAX, 0.0f, l.c_str()).x;
        if (w > maxW) maxW = w;
      }
      const float x = s.visualCoordsX;
      const float y = s.visualCoordsY;
      if (s.visualCoordsBackground) {
        draw->AddRectFilled(ImVec2(x - pad, y - pad),
                            ImVec2(x + maxW + pad, y + lineH * (float)lines.size() + pad),
                            C32(0, 0, 0, 120), 3.0f);
      }
      float ty = y;
      for (const auto& l : lines) {
        HudTextShadow(draw, body, size, ImVec2(x, ty), C32(255, 255, 255, 240), l);
        ty += lineH;
      }
    }
  }

  // --- Watermark (spec JAR visual.Watermark) ------------------------------
  if (s.visualWmEnabled) {
    float scale = s.visualWmScale;
    if (scale < 0.5f) scale = 0.5f;
    if (scale > 2.0f) scale = 2.0f;
    const float size = ImGui::GetFontSize() * scale;
    const ImU32 col = HudModeColor(s.visualWmColor, 0.0f);
    const ImU32 colB = HudModeColor(s.visualWmColor, 0.5f);
    std::string main;
    switch (s.visualWmStyle) {
      case 1: main = "Cloud Client"; break;
      case 2: main = "Cloud"; break;
      default: main = "Cloud Client 1.8.9"; break;
    }
    std::vector<std::string> badges;
    char buf[64];
    if (s.visualWmShowFps) {
      int fps = 0;
      if (JNI::GetFps(fps)) {
        snprintf(buf, sizeof(buf), "%d FPS", fps);
        badges.push_back(buf);
      }
    }
    if (s.visualWmShowBps) {
      snprintf(buf, sizeof(buf), "%.1f b/s", HudSpeedBps());
      badges.push_back(buf);
    }
    ImFont* f = (bold && s.visualWmStyle != 2) ? bold : body;
    const float x = s.visualWmX;
    const float y = s.visualWmY;
    float tx = x;
    HudTextShadow(draw, f, size, ImVec2(tx, y), col, main);
    tx += f->CalcTextSizeA(size, FLT_MAX, 0.0f, main.c_str()).x + 6.0f * scale;
    for (const auto& b : badges) {
      HudTextShadow(draw, body, size * 0.8f, ImVec2(tx, y + scale), colB, b);
      tx += body->CalcTextSizeA(size * 0.8f, FLT_MAX, 0.0f, b.c_str()).x + 6.0f * scale;
    }
  }
}

// ===========================================================================
//  Lote 4: Tracers (spec JAR visual.Tracers)
//  Lineas desde el centro-abajo de la pantalla hasta el punto elegido del
//  objetivo (Head/Body/Feet), con ancho, alcance, filtro de vision ("Only
//  Visible") y color predefinido (Green/Red/Blue/Yellow/White/Aqua/Purple).
// ===========================================================================
static ImU32 TracerColor(int mode) {
  switch (mode) {
    case 1:  return C32(255, 60, 60, 255);     // Red
    case 2:  return C32(70, 120, 255, 255);    // Blue
    case 3:  return C32(255, 230, 60, 255);    // Yellow
    case 4:  return C32(245, 245, 245, 255);   // White
    case 5:  return C32(60, 255, 245, 255);    // Aqua
    case 6:  return C32(190, 90, 255, 255);    // Purple
    default: return C32(60, 255, 120, 255);    // Green
  }
}

static void DrawTracers(const Settings& s) {
  if (!s.tracersEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  JNI::EspPlayerInfo players[64];
  for (int i = 0; i < 64; ++i) players[i].dist = -1.0;
  JNI::GetEspPlayers(players, 64, s.tracersRange, true);
  int count = 0;
  while (count < 64 && players[count].dist >= 0.0) ++count;
  if (count <= 0) return;
  const ImU32 col = TracerColor(s.tracersColor);
  const ImVec2 origin(cam.w * 0.5f, (float)cam.h);
  const float width = (s.tracersWidth < 0.5f) ? 0.5f : s.tracersWidth;
  for (int i = 0; i < count; ++i) {
    const JNI::EspPlayerInfo& p = players[i];
    if (s.tracersOnlyVisible && !p.visible) continue;
    double ty = p.maxY - 0.1;
    if (s.tracersPoint == 0) ty = p.maxY - 0.15;             // Head
    else if (s.tracersPoint == 1) ty = (p.minY + p.maxY) * 0.5; // Body
    else ty = p.minY + 0.1;                                  // Feet
    const double tx = (p.minX + p.maxX) * 0.5;
    const double tz = (p.minZ + p.maxZ) * 0.5;
    float sx = 0.0f, sy = 0.0f;
    if (!Visual::ProjectToScreen(cam, tx, ty, tz, sx, sy)) continue;
    draw->AddLine(origin, ImVec2(sx, sy), col, width);
  }
  (void)s.tracersThroughWalls;
}

// ===========================================================================
//  Lote 4d: MobESP (spec JAR visual.MobESP)
//  Aristas (12 edges del drawEdges del JAR) de mobs/jugadores con filtros por
//  tipo (Hostile/Passive/Players), rango, color RGB o Rainbow.
// ===========================================================================
static ImU32 EspBoxPoints(const Visual::Camera& cam, float minX, float minY, float minZ,
                          float maxX, float maxY, float maxZ, float sx[8], float sy[8]) {
  const float cx[8] = { minX, maxX, minX, maxX, minX, maxX, minX, maxX };
  const float cy[8] = { minY, minY, minY, minY, maxY, maxY, maxY, maxY };
  const float cz[8] = { minZ, minZ, maxZ, maxZ, minZ, minZ, maxZ, maxZ };
  int proj = 0;
  for (int k = 0; k < 8; ++k) {
    if (Visual::ProjectToScreen(cam, cx[k], cy[k], cz[k], sx[k], sy[k])) ++proj;
  }
  return (proj > 0) ? C32(255, 255, 255, 255) : 0u;
}

static void EspDrawEdges(ImDrawList* draw, const float sx[8], const float sy[8], ImU32 col, float lw) {
  static const int edges[12][2] = {
    {0,1},{1,3},{3,2},{2,0}, {4,5},{5,7},{7,6},{6,4}, {0,4},{1,5},{2,6},{3,7}
  };
  for (int e = 0; e < 12; ++e) {
    draw->AddLine(ImVec2(sx[edges[e][0]], sy[edges[e][0]]),
                  ImVec2(sx[edges[e][1]], sy[edges[e][1]]), col, lw);
  }
}

static ImU32 EspRgb(int r, int g, int b) {
  return C32(r & 255, g & 255, b & 255, 255);
}

// Tinte rainbow estilo JAR (ciclo de color por tiempo + indice).
static ImU32 EspRainbow(float phase) {
  const float h = phase - floorf(phase);
  const float x = 1.0f - fabsf(fmodf(h * 6.0f, 2.0f) - 1.0f);
  int r = 0, g = 0, b = 0;
  if (h < 1.0f / 6.0f)      { r = 255; g = (int)(255 * x); }
  else if (h < 2.0f / 6.0f) { r = (int)(255 * x); g = 255; }
  else if (h < 3.0f / 6.0f) { g = 255; b = (int)(255 * x); }
  else if (h < 4.0f / 6.0f) { g = (int)(255 * x); b = 255; }
  else if (h < 5.0f / 6.0f) { r = (int)(255 * x); b = 255; }
  else                      { r = 255; b = (int)(255 * x); }
  return IM_COL32(r, g, b, 255);
}

// --- SlinkyVisual: Block ESP ------------------------------------------------
// Escanea minerales/obsidiana cada 2 s (cache) y dibuja sus aristas con color
// por tipo. El tipo se resuelve en el bridge (BlockOre + nombre del bloque).
static void DrawBlockEsp(const Settings& s) {
  static JNI::OreBlockInfo cache[512];
  static int cacheCount = 0;
  static double lastScan = -1.0e9;
  static float lastRange = -1.0f;

  const float range = SlinkyVisual::GetFloat("block_esp", "range");
  const double now = ImGui::GetTime();
  if (now - lastScan > 2.0 || range != lastRange) {
    lastScan = now;
    lastRange = range;
    // Slinky mide el rango en CHUNKS (default 2 ≈ 32 bloques); el escaneo del
    // bridge trabaja en bloques, asi que se multiplica por 16.
    cacheCount = JNI::FindOreBlocks(range * 16.0f, 512, cache, 48, 24);
  }
  if (cacheCount <= 0) return;

  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;

  float lineWidth = SlinkyVisual::GetFloat("block_esp", "line_width");
  if (lineWidth < 1.0f) lineWidth = 1.0f;
  if (lineWidth > 4.0f) lineWidth = 4.0f;

  int cap = cacheCount;
  if (SlinkyVisual::GetBool("block_esp", "should_limit_block_render")) {
    const int limit = (int)SlinkyVisual::GetFloat("block_esp", "block_render_limit");
    if (limit > 0 && limit < cap) cap = limit;
  }

  for (int i = 0; i < cap; ++i) {
    const JNI::OreBlockInfo& b = cache[i];
    float sx[8], sy[8];
    if (EspBoxPoints(cam, (float)b.x, (float)b.y, (float)b.z,
                     (float)b.x + 1.0f, (float)b.y + 1.0f, (float)b.z + 1.0f,
                     sx, sy) == 0u) {
      continue;
    }
    int r = 255, g = 255, bl = 255;
    switch (b.kind) {
      case 1: r = 0;   g = 255; bl = 255; break;  // diamante
      case 2: r = 255; g = 215; bl = 0;   break;  // oro
      case 3: r = 220; g = 220; bl = 220; break;  // hierro
      case 4: r = 40;  g = 40;  bl = 40;  break;  // carbon
      case 5: r = 0;   g = 255; bl = 80;  break;  // esmeralda
      case 6: r = 255; g = 40;  bl = 40;  break;  // redstone
      case 7: r = 40;  g = 90;  bl = 255; break;  // lapis
      case 8: r = 240; g = 240; bl = 255; break;  // cuarzo
      case 9: r = 150; g = 60;  bl = 220; break;  // obsidiana
      default: break;
    }
    EspDrawEdges(draw, sx, sy, C32(r, g, bl, 255), lineWidth);
  }
}

// --- SlinkyVisual: Pointers -------------------------------------------------
// Flechas perimetrales hacia jugadores fuera del FOV de la camara.
static void DrawPointers(const Settings& s) {
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;

  const float range = SlinkyVisual::GetFloat("pointers", "range");
  const float ignoreFov = SlinkyVisual::GetFloat("pointers", "ignore_fov");
  const float scale = (std::max)(0.25f, SlinkyVisual::GetFloat("pointers", "scale"));
  float radius = (std::max)(4.0f, SlinkyVisual::GetFloat("pointers", "radius"));
  const bool scaleRadius = SlinkyVisual::GetBool("pointers", "scale_radius");
  const bool hideFriendlies = SlinkyVisual::GetBool("pointers", "hide_friendlies");
  const int style = SlinkyVisual::GetChoice("pointers", "style");
  const int colorMode = SlinkyVisual::GetChoice("pointers", "color_mode");
  const float nfLow = SlinkyVisual::GetFloat("pointers", "near_far_range.min");
  const float nfHigh = SlinkyVisual::GetFloat("pointers", "near_far_range.max");
  float span = nfHigh - nfLow;
  if (span <= 0.001f) span = 1.0f;

  float cNear[3], cFar[3], cEnemy[3], cFriendly[3];
  SlinkyVisual::GetColor("pointers", "color_near", cNear);
  SlinkyVisual::GetColor("pointers", "color_far", cFar);
  SlinkyVisual::GetColor("pointers", "color_enemies", cEnemy);
  SlinkyVisual::GetColor("pointers", "color_friendlies", cFriendly);

  // Estilo 3D: Slinky rota el plano del anillo `90 - max(30, pitch)` grados
  // sobre X; proyectado a pantalla eso equivale a `sin(max(30, pitch))` de
  // escala vertical (no `|cos(pitch)|`, que esta invertido).
  float ringYScale = 1.0f;
  if (style != 0) {
    float m = (cam.pitch > 30.0f) ? cam.pitch : 30.0f;
    const float mRad = m * 3.141592653589793f / 180.0f;
    ringYScale = sinf(mRad);
    if (ringYScale < 0.0f) ringYScale = 0.0f;
  }

  JNI::EspPlayerInfo players[64];
  for (int i = 0; i < 64; ++i) players[i].dist = -1.0;
  JNI::GetEspPlayers(players, 64, range, true);
  int count = 0;
  while (count < 64 && players[count].dist >= 0.0) ++count;
  if (count <= 0) return;

  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  const ImVec2 center(disp.x * 0.5f, disp.y * 0.5f);
  const float arrowLen = 15.0f * scale;
  const float halfW = 8.0f * scale;

  for (int i = 0; i < count; ++i) {
    const JNI::EspPlayerInfo& p = players[i];
    if (p.dead) continue;
    if (hideFriendlies && p.friendly) continue;
    const double ccx = ((double)p.minX + (double)p.maxX) * 0.5;
    const double ccz = ((double)p.minZ + (double)p.maxZ) * 0.5;
    const double dx = ccx - cam.x;
    const double dz = ccz - cam.z;
    double rel = atan2(-dx, dz) * 180.0 / 3.141592653589793 - (double)cam.yaw;
    while (rel > 180.0) rel -= 360.0;
    while (rel < -180.0) rel += 360.0;
    if ((float)fabs(rel) < ignoreFov) continue;

    const double rad = rel * 3.141592653589793 / 180.0;
    float vx = (float)sin(rad);
    float vy = (float)-cos(rad);
    const float len = sqrtf(vx * vx + vy * vy);
    if (len < 0.001f) continue;
    vx /= len; vy /= len;

    float factor = ((float)p.dist - nfLow) / span;
    if (factor < 0.0f) factor = 0.0f;
    if (factor > 1.0f) factor = 1.0f;
    // Slinky escala la flecha por `size * 10` y luego la traslada por `radius`
    // dentro de esa matriz: el offset en pantalla es `radius * size * 10`.
    float useRadius = radius * scale * 10.0f;
    if (scaleRadius) useRadius *= (factor + 1.0f);

    // Modos de Slinky: 0 = degradado por distancia, 2 = manual por relacion.
    // El modo 1 (color del name tag) se aproxima con los colores de relacion:
    // no hay acceso al color del equipo sin otra llamada JNI por jugador.
    const float* relCol = p.friendly ? cFriendly : cEnemy;
    float r = relCol[0], g = relCol[1], b = relCol[2];
    if (colorMode == 0) {
      r = cNear[0] + (cFar[0] - cNear[0]) * factor;
      g = cNear[1] + (cFar[1] - cNear[1]) * factor;
      b = cNear[2] + (cFar[2] - cNear[2]) * factor;
    }
    const int ca = 255;
    const ImU32 col = IM_COL32((int)(r * 255.0f + 0.5f), (int)(g * 255.0f + 0.5f),
                               (int)(b * 255.0f + 0.5f), ca);
    const ImU32 outline = IM_COL32(0, 0, 0, 200);

    const float rx = vx * useRadius;
    const float ry = vy * useRadius * ringYScale;
    const float bx = vx * (useRadius - arrowLen);
    const float by = vy * (useRadius - arrowLen) * ringYScale;
    const ImVec2 tip(center.x + rx, center.y + ry);
    const ImVec2 base(center.x + bx, center.y + by);
    // Perpendicular a la direccion ya aplanada: las puntas siguen el anillo.
    ImVec2 dir(tip.x - base.x, tip.y - base.y);
    const float dl = sqrtf(dir.x * dir.x + dir.y * dir.y);
    if (dl < 0.001f) continue;
    dir.x /= dl; dir.y /= dl;
    const ImVec2 perp(-dir.y, dir.x);
    const ImVec2 l(base.x + perp.x * halfW, base.y + perp.y * halfW);
    const ImVec2 rr(base.x - perp.x * halfW, base.y - perp.y * halfW);
    draw->AddTriangleFilled(tip, l, rr, col);
    draw->AddTriangle(tip, l, rr, outline, 1.5f);
  }
}

static void DrawMobEsp(const Settings& s) {
  if (!s.mobEspEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  JNI::EspEntityInfo ents[160];
  for (int i = 0; i < 160; ++i) ents[i].dist = -1.0;
  JNI::GetEspEntities(ents, 160, s.mobEspRange, false);
  int count = 0;
  while (count < 160 && ents[count].dist >= 0.0) ++count;
  if (count <= 0) return;
  const float t = (float)ImGui::GetTime();
  for (int i = 0; i < count; ++i) {
    const JNI::EspEntityInfo& e = ents[i];
    // Filtros por tipo: 0=jugador, 1=hostil, 2=pasivo.
    if (e.kind == 0 && !s.mobEspPlayers) continue;
    if (e.kind == 1 && !s.mobEspHostile) continue;
    if (e.kind == 2 && !s.mobEspPassive) continue;
    float sx[8], sy[8];
    if (EspBoxPoints(cam, e.minX, e.minY, e.minZ, e.maxX, e.maxY, e.maxZ, sx, sy) == 0u) continue;
    const ImU32 col = s.mobEspRainbow ? EspRainbow(t * 0.35f + (float)i * 0.05f)
                                      : EspRgb((int)s.mobEspR, (int)s.mobEspG, (int)s.mobEspB);
    EspDrawEdges(draw, sx, sy, col, 1.5f);
  }
}

// ===========================================================================
//  Lote 4d: ItemESP (spec JAR visual.ItemESP)
//  Cajas de objetos en el suelo con relleno opcional, color RGB o Rainbow.
// ===========================================================================
static void DrawItemEsp(const Settings& s) {
  if (!s.itemEspEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  JNI::EspEntityInfo ents[256];
  for (int i = 0; i < 256; ++i) ents[i].dist = -1.0;
  JNI::GetEspEntities(ents, 256, s.itemEspRange, true, false, true);
  int count = 0;
  while (count < 256 && ents[count].dist >= 0.0) ++count;
  if (count <= 0) return;
  const float t = (float)ImGui::GetTime();
  const bool showCount = SlinkyVisual::GetBool("item_esp", "show_count");
  ImFont* font = Render::BodyFont();
  // Slinky agrupa pilas del mismo item a menos de 0.25 bloques (0.0625 al
  // cuadrado) y muestra el total en una sola etiqueta. `consumed` evita repetir
  // el contador en cada pila.
  bool consumed[256] = { false };
  for (int i = 0; i < count; ++i) {
    if (consumed[i]) continue;
    const JNI::EspEntityInfo& e = ents[i];
    if (e.kind != 3) continue;   // solo EntityItem
    float sx[8], sy[8];
    if (EspBoxPoints(cam, e.minX, e.minY, e.minZ, e.maxX, e.maxY, e.maxZ, sx, sy) == 0u) continue;
    const ImU32 col = s.itemEspRainbow ? EspRainbow(t * 0.35f + (float)i * 0.05f)
                                       : EspRgb((int)s.itemEspR, (int)s.itemEspG, (int)s.itemEspB);
    if (s.itemEspFilled) {
      float x0 = sx[0], x1 = sx[0], y0 = sy[0], y1 = sy[0];
      for (int k = 1; k < 8; ++k) {
        if (sx[k] < x0) x0 = sx[k];
        if (sx[k] > x1) x1 = sx[k];
        if (sy[k] < y0) y0 = sy[k];
        if (sy[k] > y1) y1 = sy[k];
      }
      const ImU32 fill = (col & 0x00FFFFFFu) | ((ImU32)0x3C << 24);
      draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill);
    }
    EspDrawEdges(draw, sx, sy, col, 1.5f);

    int total = (e.itemCount > 0) ? e.itemCount : 1;
    if (showCount) {
      for (int j = i + 1; j < count; ++j) {
        if (consumed[j]) continue;
        const JNI::EspEntityInfo& o = ents[j];
        if (o.kind != 3 || o.itemId != e.itemId) continue;
        const double ddx = o.x - e.x, ddy = o.y - e.y, ddz = o.z - e.z;
        // Slinky: `threshold_0_0625` sobre la distancia AL CUADRADO (0.25 bloques).
        if (ddx * ddx + ddy * ddy + ddz * ddz > 0.0625) continue;
        consumed[j] = true;
        total += (o.itemCount > 0) ? o.itemCount : 1;
      }
      if (total > 99) total = 99;
      if (total > 1 && font) {
        float tx = 0.0f, ty = 0.0f;
        if (Visual::ProjectToScreen(cam, e.x, (double)e.maxY + 0.35, e.z, tx, ty)) {
          char lbl[16];
          snprintf(lbl, sizeof(lbl), "%d", total);
          const float fs = 11.0f * (float)ImGui::GetIO().FontGlobalScale;
          const float w = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, lbl).x;
          HudTextShadow(draw, font, fs, ImVec2(tx - w * 0.5f, ty), col, lbl);
        }
      }
    }
  }
}







// ===========================================================================
//  Chest ESP (Slinky ChestEspModule)
//  Cofre normal / cofre trampa / cofre de ender / beacon, con toggles por tipo,
//  color por tipo, rango, grosor de linea y relleno. El tipo lo resuelve el
//  bridge desde `loadedTileEntityList` (el cofre trampa se distingue por bloque).
// ===========================================================================
static void DrawChestEsp(const Settings& s) {
  if (!s.chestEspEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;

  const float range = (std::max)(10.0f, SlinkyVisual::GetFloat("chest_esp", "range"));
  const float lineW = (std::max)(1.0f, SlinkyVisual::GetFloat("chest_esp", "line_width"));
  const bool filled = SlinkyVisual::GetBool("chest_esp", "filled");

  // Indice por kind del bridge: 1 cofre, 5 ender, 6 trampa, 7 beacon.
  bool show[8] = { false, false, false, false, false, false, false, false };
  show[1] = SlinkyVisual::GetBool("chest_esp", "render_chest");
  show[5] = SlinkyVisual::GetBool("chest_esp", "render_ender_chest");
  show[6] = SlinkyVisual::GetBool("chest_esp", "render_trapped_chest");
  show[7] = SlinkyVisual::GetBool("chest_esp", "render_beacon");
  if (!show[1] && !show[5] && !show[6] && !show[7]) return;

  float colors[8][3] = {};
  SlinkyVisual::GetColor("chest_esp", "color_chest", colors[1]);
  SlinkyVisual::GetColor("chest_esp", "color_ender_chest", colors[5]);
  SlinkyVisual::GetColor("chest_esp", "color_trapped_chest", colors[6]);
  SlinkyVisual::GetColor("chest_esp", "color_beacon", colors[7]);

  JNI::EspTileInfo tiles[192];
  for (int i = 0; i < 192; ++i) tiles[i].dist = -1.0;
  JNI::GetEspTileEntities(tiles, 192, range);
  int count = 0;
  while (count < 192 && tiles[count].dist >= 0.0) ++count;

  for (int i = 0; i < count; ++i) {
    const JNI::EspTileInfo& e = tiles[i];
    if (e.kind < 1 || e.kind > 7 || !show[e.kind]) continue;
    if (e.dist > (double)range) continue;
    float sx[8], sy[8];
    if (EspBoxPoints(cam, e.minX, e.minY, e.minZ, e.maxX, e.maxY, e.maxZ, sx, sy) == 0u) continue;
    const float* c = colors[e.kind];
    const ImU32 col = C32((int)(c[0] * 255.0f + 0.5f), (int)(c[1] * 255.0f + 0.5f),
                          (int)(c[2] * 255.0f + 0.5f), 255);
    if (filled) {
      float x0 = sx[0], x1 = sx[0], y0 = sy[0], y1 = sy[0];
      for (int k = 1; k < 8; ++k) {
        if (sx[k] < x0) x0 = sx[k];
        if (sx[k] > x1) x1 = sx[k];
        if (sy[k] < y0) y0 = sy[k];
        if (sy[k] > y1) y1 = sy[k];
      }
      const ImU32 fill = (col & 0x00FFFFFFu) | ((ImU32)64 << 24);
      draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fill);
    }
    EspDrawEdges(draw, sx, sy, col, lineW);
  }
}

// ===========================================================================
//  Lote 4f: BedESP (spec JAR visual.BedESP)
//  En 1.8 las camas son BLOQUES (`BlockBed`), no tile entities: el JAR guarda una
//  lista de camas y la revalida. Aqui se escanea cada `rate` segundos y se cachea,
//  dibujando cada mitad como caja 1 x 0.5625 x 1 (la altura real de la cama) con
//  color RGB + Alpha o Rainbow (el JAR cicla el tono cada 5000 ms).
// ===========================================================================
static JNI::EspBlockInfo s_bedCache[64];
static int s_bedCount = 0;
static double s_bedLastScan = -1.0e9;
static bool s_bedWasOn = false;

static ImU32 BedRainbow() {
  const double t = ImGui::GetTime();
  float hue = (float)(t / 5.0 - floor(t / 5.0));   // ciclo de 5 s como el JAR
  if (hue < 0.0f) hue = 0.0f;
  if (hue >= 1.0f) hue = 0.999f;
  float r = 1.0f, g = 1.0f, b = 1.0f;
  const float i = floorf(hue * 6.0f);
  const float f = hue * 6.0f - i;
  const float q = 1.0f - f;
  const float t2 = f;
  switch ((int)i) {
    case 0: r = 1.0f; g = t2; b = 0.0f; break;
    case 1: r = q;    g = 1.0f; b = 0.0f; break;
    case 2: r = 0.0f; g = 1.0f; b = t2; break;
    case 3: r = 0.0f; g = q;    b = 1.0f; break;
    case 4: r = t2;   g = 0.0f; b = 1.0f; break;
    default: r = 1.0f; g = 0.0f; b = q; break;
  }
  return C32((int)(r * 255.0f), (int)(g * 255.0f), (int)(b * 255.0f), 255);
}

static void DrawBedEsp(const Settings& s) {
  if (!s.bedEspEnabled) {
    s_bedWasOn = false;
    return;
  }
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  const double now = ImGui::GetTime();
  float rate = s.bedEspRate;
  if (rate < 0.1f) rate = 0.1f;
  if (!s_bedWasOn || now - s_bedLastScan >= (double)rate) {
    s_bedWasOn = true;
    s_bedLastScan = now;
    for (int i = 0; i < 64; ++i) s_bedCache[i].dist = -1.0;
    s_bedCount = 0;
    JNI::EspBlockInfo found[64];
    for (int i = 0; i < 64; ++i) found[i].dist = -1.0;
    JNI::FindBedBlocks(s.bedEspRange, 64, found);
    while (s_bedCount < 64 && found[s_bedCount].dist >= 0.0) ++s_bedCount;
    for (int i = 0; i < s_bedCount; ++i) s_bedCache[i] = found[i];
  }
  if (s_bedCount <= 0) return;
  int alpha = (int)s.bedEspAlpha;
  if (alpha < 0) alpha = 0;
  if (alpha > 255) alpha = 255;
  const bool rainbow = s.bedEspRainbow;
  const ImU32 flat = C32((int)s.bedEspR & 255, (int)s.bedEspG & 255, (int)s.bedEspB & 255, alpha);
  // "Only render first bed": solo la cama mas cercana (sus dos mitades).
  int nearest = 0;
  for (int i = 1; i < s_bedCount; ++i) {
    if (s_bedCache[i].dist < s_bedCache[nearest].dist) nearest = i;
  }
  for (int i = 0; i < s_bedCount; ++i) {
    if (s.bedEspFirstOnly) {
      const JNI::EspBlockInfo& n = s_bedCache[nearest];
      const JNI::EspBlockInfo& c = s_bedCache[i];
      const int dx = c.x - n.x, dz = c.z - n.z;
      const bool half = (c.y == n.y) && (dx * dx + dz * dz) <= 2;
      if (!half) continue;
    }
    const JNI::EspBlockInfo& b = s_bedCache[i];
    float sx[8], sy[8];
    if (EspBoxPoints(cam, (float)b.x, (float)b.y, (float)b.z,
                     (float)b.x + 1.0f, (float)b.y + 0.5625f, (float)b.z + 1.0f, sx, sy) == 0u) continue;
    ImU32 col = rainbow ? ((BedRainbow() & 0x00FFFFFFu) | ((ImU32)alpha << 24)) : flat;
    EspDrawEdges(draw, sx, sy, col, 2.0f);
  }
}

// ===========================================================================
//  Lote 4f: SignESP (spec JAR visual.SignESP)
//  Caja de los carteles (`TileEntitySign`) con su texto encima, color RGB o
//  Rainbow, rango configurable.
// ===========================================================================
static void DrawSignEsp(const Settings& s) {
  if (!s.signEspEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  ImFont* body = Render::BodyFont();
  if (!body) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  JNI::EspTileInfo tiles[128];
  for (int i = 0; i < 128; ++i) tiles[i].dist = -1.0;
  JNI::GetEspTileEntities(tiles, 128, s.signEspRange);
  int count = 0;
  while (count < 128 && tiles[count].dist >= 0.0) ++count;
  if (count <= 0) return;
  const float size = ImGui::GetFontSize() * 0.85f;
  int idx = 0;
  for (int i = 0; i < count; ++i) {
    const JNI::EspTileInfo& e = tiles[i];
    if (e.kind != 4) continue;
    float sx[8], sy[8];
    if (EspBoxPoints(cam, e.minX, e.minY, e.minZ, e.maxX, e.maxY, e.maxZ, sx, sy) == 0u) continue;
    ImU32 col = s.signEspRainbow ? EspRainbow((float)ImGui::GetTime() * 0.2f + (float)idx * 0.05f)
                                 : EspRgb((int)s.signEspR, (int)s.signEspG, (int)s.signEspB);
    EspDrawEdges(draw, sx, sy, col, 1.5f);
    ++idx;
    float tx = 0.0f, ty = 0.0f;
    if (!Visual::ProjectToScreen(cam, e.x + 0.5, e.y + 1.15, e.z + 0.5, tx, ty)) continue;
    for (int l = 0; l < 4; ++l) {
      if (e.lines[l][0] == '\0') continue;
      const std::string line(e.lines[l]);
      const float w = body->CalcTextSizeA(size, FLT_MAX, 0.0f, line.c_str()).x;
      HudTextShadow(draw, body, size, ImVec2(tx - w * 0.5f, ty + (float)l * (size + 0.5f)),
                    C32(255, 255, 255, 240), line);
    }
  }
}

// ===========================================================================
//  Lote 4f: TNTTimer (spec JAR visual.TNTTimer)
//  Cuenta atras de cada `EntityTNTPrimed` en rango: el JAR escribe
//  `(int)Math.ceil(fuse / 20.0)` (segundos, sin sufijo) en `y + heightOffset` y
//  colorea por tiempo: <20 ticks rojo (255,48,48), <40 naranja (255,165,0) y el
//  resto verde (50,210,50); con Color by time off usa el RGB del usuario.
// ===========================================================================
static ImU32 TntTextColor(int fuse, const Settings& s) {
  if (s.tntTimerColorByTime) {
    if (fuse < 20) return C32(255, 48, 48, 255);
    if (fuse < 40) return C32(255, 165, 0, 255);
    return C32(50, 210, 50, 255);
  }
  return C32((int)s.tntTimerR & 255, (int)s.tntTimerG & 255, (int)s.tntTimerB & 255, 255);
}

static void DrawTntTimer(const Settings& s) {
  if (!s.tntTimerEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  ImFont* bold = Render::BoldFont();
  if (!bold) bold = Render::BodyFont();
  if (!bold) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  JNI::EspEntityInfo ents[128];
  for (int i = 0; i < 128; ++i) ents[i].dist = -1.0;
  JNI::GetEspEntities(ents, 128, s.tntTimerRange, true);
  int count = 0;
  while (count < 128 && ents[count].dist >= 0.0) ++count;
  if (count <= 0) return;
  const float size = ImGui::GetFontSize() * 1.1f;
  for (int i = 0; i < count; ++i) {
    const JNI::EspEntityInfo& e = ents[i];
    if (e.kind != 5) continue;                      // EntityTNTPrimed
    if (e.dist > (double)s.tntTimerRange) continue;
    float sx = 0.0f, sy = 0.0f;
    if (!Visual::ProjectToScreen(cam, e.x, e.y + (double)s.tntTimerHeight, e.z, sx, sy)) continue;
    const int fuse = (e.fuse > 0) ? e.fuse : 0;
    const int secs = (int)ceil((double)fuse / 20.0);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", secs);
    const ImU32 col = TntTextColor(fuse, s);
    const float w = bold->CalcTextSizeA(size, FLT_MAX, 0.0f, buf).x;
    if (s.tntTimerBackground) {
      draw->AddRectFilled(ImVec2(sx - w * 0.5f - 3.0f, sy - 2.0f),
                          ImVec2(sx + w * 0.5f + 3.0f, sy + size + 1.0f),
                          C32(0, 0, 0, 130), 2.0f);
    }
    HudTextShadow(draw, bold, size, ImVec2(sx - w * 0.5f, sy), col, std::string(buf));
  }
}

// ===========================================================================
//  Lote 4h: BreadCrumbs + PlayerTrail (spec JAR visual.BreadCrumbs /
//  visual.PlayerTrail)
//  Los dos siguen al jugador local: el JAR guarda un punto por tick
//  (`onPlayerTick`/`onUpdate`) y limpia en `onDisable`. BreadCrumbs filtra por
//  duracion (3.5 s) y suaviza con Catmull-Rom (`catmullRom(...)` del JAR);
//  PlayerTrail guarda los ultimos `Max points` y desvanece el color.
// ===========================================================================
struct VisTrailPoint { double x, y, z, t; };
static VisTrailPoint s_crumbs[600];
static int s_crumbCount = 0;
static double s_crumbLastSample = 0.0;
static VisTrailPoint s_ptrail[600];
static int s_ptrailCount = 0;
static double s_ptrailLastSample = 0.0;

// Empuja un punto (muestreo por tick: 50 ms) y poda por edad / numero de puntos.
static int TrailSample(VisTrailPoint* buf, int& count, double& lastSample, int cap,
                       bool enabled, int keep, double maxAge) {
  if (!enabled) {
    count = 0;
    return 0;
  }
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return count;
  const double now = ImGui::GetTime();
  if (now - lastSample >= 0.05 || count == 0) {
    lastSample = now;
    if (count >= cap) {
      for (int i = 1; i < cap; ++i) buf[i - 1] = buf[i];
      count = cap - 1;
    }
    buf[count].x = px; buf[count].y = py; buf[count].z = pz; buf[count].t = now;
    ++count;
  }
  int drop = 0;
  while (drop < count && maxAge > 0.0 && (now - buf[drop].t) > maxAge) ++drop;
  if (keep > 0 && count - drop > keep) drop = count - keep;
  if (drop > 0) {
    for (int i = drop; i < count; ++i) buf[i - drop] = buf[i];
    count -= drop;
  }
  return count;
}

// Catmull-Rom del JAR entre p1 y p2 (con p0/p3 como tangentes).
static void CatmullRomPoint(const VisTrailPoint& p0, const VisTrailPoint& p1,
                            const VisTrailPoint& p2, const VisTrailPoint& p3, float t,
                            double& ox, double& oy, double& oz) {
  const float t2 = t * t;
  const float t3 = t2 * t;
  const float a = 2.0f * t2 - t3 - t;
  const float b = 3.0f * t3 - 5.0f * t2 + 2.0f;
  const float c = -3.0f * t3 + 4.0f * t2 + t;
  const float d = t3 - t2;
  ox = 0.5 * ((double)a * p0.x + (double)b * p1.x + (double)c * p2.x + (double)d * p3.x);
  oy = 0.5 * ((double)a * p0.y + (double)b * p1.y + (double)c * p2.y + (double)d * p3.y);
  oz = 0.5 * ((double)a * p0.z + (double)b * p1.z + (double)c * p2.z + (double)d * p3.z);
}

// Dibuja una polilinea proyectada, con suavizado opcional (Catmull-Rom), color
// por segmento (rainbow) y desvanecido hacia el punto mas antiguo.
static void DrawTrailSegments(ImDrawList* draw, const Visual::Camera& cam,
                             const VisTrailPoint* buf, int count, bool smooth,
                             float lineWidth, bool fade, bool rainbow, ImU32 flatCol) {
  if (count < 2) return;
  const double tt = ImGui::GetTime();
  const float timePhase = (float)(tt / 5.0 - floor(tt / 5.0));
  for (int i = 0; i < count - 1; ++i) {
    const VisTrailPoint& a = buf[i];
    const VisTrailPoint& b = buf[i + 1];
    const float frac = (float)i / (float)(count - 1);
    ImU32 col = flatCol;
    if (rainbow) {
      float hue = timePhase + frac * 0.5f;
      hue -= floorf(hue);
      col = EspRainbow(hue);
    }
    if (fade) {
      const int base = (int)((col >> 24) & 0xFF);
      int alpha = (int)((float)base * (0.15f + 0.85f * frac));
      if (alpha > 255) alpha = 255;
      col = (col & 0x00FFFFFFu) | ((ImU32)(alpha & 0xFF) << 24);
    }
    const int sub = smooth ? 6 : 1;
    const VisTrailPoint& p0 = buf[(i > 0) ? (i - 1) : i];
    const VisTrailPoint& p3 = buf[(i + 2 < count) ? (i + 2) : (i + 1)];
    for (int k = 0; k < sub; ++k) {
      double x0 = a.x, y0 = a.y, z0 = a.z, x1 = b.x, y1 = b.y, z1 = b.z;
      if (smooth) {
        CatmullRomPoint(p0, a, b, p3, (float)k / (float)sub, x0, y0, z0);
        CatmullRomPoint(p0, a, b, p3, (float)(k + 1) / (float)sub, x1, y1, z1);
      }
      float sxa = 0.0f, sya = 0.0f, sxb = 0.0f, syb = 0.0f;
      if (!Visual::ProjectToScreen(cam, x0, y0, z0, sxa, sya)) continue;
      if (!Visual::ProjectToScreen(cam, x1, y1, z1, sxb, syb)) continue;
      draw->AddLine(ImVec2(sxa, sya), ImVec2(sxb, syb), col, lineWidth);
    }
  }
}

static void DrawBreadCrumbs(const Settings& s) {
  const int count = TrailSample(s_crumbs, s_crumbCount, s_crumbLastSample, 600,
                               s.breadCrumbsEnabled, 0, (double)s.breadCrumbsDuration);
  if (!s.breadCrumbsEnabled || count < 2) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  float lw = s.breadCrumbsLineWidth;
  if (lw < 1.0f) lw = 1.0f;
  if (lw > 6.0f) lw = 6.0f;
  const ImU32 flat = C32((int)s.breadCrumbsR & 255, (int)s.breadCrumbsG & 255,
                              (int)s.breadCrumbsB & 255, 255);
  DrawTrailSegments(draw, cam, s_crumbs, count, s.breadCrumbsSmooth, lw, false,
                    s.breadCrumbsRainbow, flat);
}

static void DrawPlayerTrail(const Settings& s) {
  int keep = (int)s.playerTrailMaxPoints;
  if (keep < 10) keep = 10;
  if (keep > 500) keep = 500;
  const int count = TrailSample(s_ptrail, s_ptrailCount, s_ptrailLastSample, 600,
                                s.playerTrailEnabled, keep, 0.0);
  if (!s.playerTrailEnabled || count < 2) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  float lw = s.playerTrailLineWidth;
  if (lw < 0.5f) lw = 0.5f;
  if (lw > 8.0f) lw = 8.0f;
  const ImU32 flat = C32((int)s.playerTrailR & 255, (int)s.playerTrailG & 255,
                              (int)s.playerTrailB & 255, 255);
  DrawTrailSegments(draw, cam, s_ptrail, count, false, lw, s.playerTrailFade,
                    s.playerTrailRainbow, flat);
}

// ===========================================================================
//  Lote 4h: JumpCircles (spec JAR visual.JumpCircles)
//  `onPlayerTick` (fase START) del JAR: si `!player.onGround && !wasAirborne`
//  crea un `Circle` en `(posX, posY + 0.02, posZ)` y luego
//  `wasAirborne = !player.onGround`. En cada frame (`onRenderWorld`) el circulo
//  crece `radius += 0.04` y `alpha -= fadeSpeed * 0.0035`, y se elimina cuando
//  `radius >= maxRadius` o `alpha <= 0`. El anillo se dibuja con el grosor
//  `Ring Width` y color fijo o rainbow (ciclo HSB de 5000 ms del JAR).
// ===========================================================================
struct VisJumpCircle { double x, y, z, radius; float alpha; };
static VisJumpCircle s_jumpCircles[32];
static int s_jumpCount = 0;
static bool s_wasAirborne = false;
static double s_jumpLastPoll = 0.0;

static void UpdateJumpCircles(const Settings& s) {
  if (!s.jumpCirclesEnabled) {
    s_jumpCount = 0;
    s_wasAirborne = false;
    return;
  }
  // Sondeo por tick del estado onGround (el JAR lo hace en PlayerTickEvent).
  const double now = ImGui::GetTime();
  if (now - s_jumpLastPoll >= 0.05) {
    s_jumpLastPoll = now;
    const bool onGround = JNI::IsOnGround();
    double px = 0.0, py = 0.0, pz = 0.0;
    float yaw = 0.0f, pitch = 0.0f;
    if (JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) {
      if (!onGround && !s_wasAirborne) {
        if (s_jumpCount < 32) {
          VisJumpCircle& c = s_jumpCircles[s_jumpCount++];
          c.x = px; c.y = py + 0.02; c.z = pz;   // el JAR suma 0.02
          c.radius = 0.0;
          c.alpha = 1.0f;
        } else {
          // Cola llena: descarta el mas antiguo.
          for (int i = 1; i < 32; ++i) s_jumpCircles[i - 1] = s_jumpCircles[i];
          VisJumpCircle& c = s_jumpCircles[31];
          c.x = px; c.y = py + 0.02; c.z = pz;
          c.radius = 0.0;
          c.alpha = 1.0f;
        }
      }
      s_wasAirborne = !onGround;
    }
  }
  // Avance por frame (el JAR lo hace en onRenderWorld).
  const double fade = (double)s.jumpCirclesFadeSpeed;
  const double maxRadius = (double)s.jumpCirclesMaxRadius;
  for (int i = 0; i < s_jumpCount;) {
    s_jumpCircles[i].radius += 0.04;
    s_jumpCircles[i].alpha -= (float)(fade * 0.0035);
    if (s_jumpCircles[i].radius >= maxRadius || s_jumpCircles[i].alpha <= 0.0f) {
      for (int k = i + 1; k < s_jumpCount; ++k) s_jumpCircles[k - 1] = s_jumpCircles[k];
      --s_jumpCount;
    } else {
      ++i;
    }
  }
}

static void DrawJumpCircles(const Settings& s) {
  if (!s.jumpCirclesEnabled) {
    s_jumpCount = 0;
    return;
  }
  UpdateJumpCircles(s);
  if (s_jumpCount <= 0) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  const double tt = ImGui::GetTime();
  const float hue = (float)(tt / 5.0 - floor(tt / 5.0));   // ciclo de 5000 ms
  const ImU32 flat = C32((int)s.jumpCirclesR & 255, (int)s.jumpCirclesG & 255,
                              (int)s.jumpCirclesB & 255, 255);
  const ImU32 base = s.jumpCirclesRainbow ? EspRainbow(hue) : flat;
  for (int i = 0; i < s_jumpCount; ++i) {
    const VisJumpCircle& c = s_jumpCircles[i];
    if (c.radius <= 0.01) continue;
    int alpha = (int)((c.alpha < 0.0f ? 0.0f : c.alpha) * 255.0f);
    if (alpha <= 3) continue;
    if (alpha > 255) alpha = 255;
    const ImU32 col = (base & 0x00FFFFFFu) | ((ImU32)alpha << 24);
    // Grosor en px a partir del radio proyectado (Ring Width en metros).
    float cx0 = 0.0f, cy0 = 0.0f, cx1 = 0.0f, cy1 = 0.0f;
    if (!Visual::ProjectToScreen(cam, c.x, c.y, c.z, cx0, cy0)) continue;
    if (!Visual::ProjectToScreen(cam, c.x + c.radius, c.y, c.z, cx1, cy1)) continue;
    const float dx = cx1 - cx0, dy = cy1 - cy0;
    const float rPx = sqrtf(dx * dx + dy * dy);
    if (rPx < 1.0f) continue;
    float thickness = (rPx / (float)c.radius) * s.jumpCirclesRingWidth;
    if (thickness < 1.0f) thickness = 1.0f;
    if (thickness > 14.0f) thickness = 14.0f;
    const int segs = 40;
    float prevX = 0.0f, prevY = 0.0f;
    bool havePrev = false;
    for (int k = 0; k <= segs; ++k) {
      const double ang = (double)k / (double)segs * 6.283185307179586;
      const double wx = c.x + cos(ang) * c.radius;
      const double wz = c.z + sin(ang) * c.radius;
      float sxp = 0.0f, syp = 0.0f;
      if (!Visual::ProjectToScreen(cam, wx, c.y, wz, sxp, syp)) { havePrev = false; continue; }
      if (havePrev) draw->AddLine(ImVec2(prevX, prevY), ImVec2(sxp, syp), col, thickness);
      prevX = sxp; prevY = syp;
      havePrev = true;
    }
  }
}

// ===========================================================================
//  Trajectories (Slinky TrajectoriesModule)
//  Arco, perlas de ender y arrojadizos (bola de nieve/huevo) con las opciones
//  render_bow / render_uncharged_bow / render_pearls / render_throwables,
//  line_width y color_hit / color_miss. `color_hit` = impacto (entidad para
//  arco/arrojadizos, bloque para perlas), igual que Slinky.
// ===========================================================================
namespace {
struct TrajTarget {
  float minX, minY, minZ, maxX, maxY, maxZ;
};
TrajTarget s_trajBoxes[128];
int s_trajBoxCount = 0;
double s_trajBoxStamp = -1.0e9;

// Cajas de entidades colisionables en cache (0.12 s): evita recorrer la lista
// de entidades en cada frame mientras se apunta con un arco/perla.
void RefreshTrajTargets() {
  const double now = ImGui::GetTime();
  if (now - s_trajBoxStamp < 0.12) return;
  s_trajBoxStamp = now;
  JNI::EspEntityInfo ents[160];
  for (int i = 0; i < 160; ++i) ents[i].dist = -1.0;
  JNI::GetEspEntities(ents, 160, 96.0f, true, false);
  int n = 0;
  for (int i = 0; i < 160 && n < 128; ++i) {
    const JNI::EspEntityInfo& e = ents[i];
    if (e.dist < 0.0) break;
    // canBeCollidedWith: jugadores, mobs, animales y soportes de armadura.
    if (e.kind != 0 && e.kind != 1 && e.kind != 2 && e.kind != 6) continue;
    s_trajBoxes[n++] = TrajTarget{ e.minX - 0.1f, e.minY - 0.1f, e.minZ - 0.1f,
                                   e.maxX + 0.1f, e.maxY + 0.1f, e.maxZ + 0.1f };
  }
  s_trajBoxCount = n;
}

bool PointInTrajTarget(double x, double y, double z) {
  for (int i = 0; i < s_trajBoxCount; ++i) {
    const TrajTarget& b = s_trajBoxes[i];
    if (x >= b.minX && x <= b.maxX && y >= b.minY && y <= b.maxY &&
        z >= b.minZ && z <= b.maxZ) return true;
  }
  return false;
}
}  // namespace

static void DrawTrajectories(const Settings& s) {
  if (!s.trajectoriesEnabled) return;
  JNI::ItemInfo held;
  if (!JNI::GetHeldItem(held) || held.empty) return;
  const int id = held.itemId;
  const bool pearl = (id == 368);
  const bool throwable = (id == 332 || id == 344);
  const bool bow = (id == 261) || held.isBow;
  double speed = 0.0;
  double gravity = 0.03;
  if (pearl) {
    if (!SlinkyVisual::GetBool("trajectories", "render_pearls")) return;
    speed = 1.5;
  } else if (throwable) {
    if (!SlinkyVisual::GetBool("trajectories", "render_throwables")) return;
    speed = 1.5;
  } else if (bow) {
    gravity = 0.05;
    if (JNI::IsUsingItem()) {
      if (!SlinkyVisual::GetBool("trajectories", "render_bow")) return;
      const int d = JNI::GetItemInUseCount();
      float charge = ((float)d / 20.0f);
      charge = (charge * charge + charge * 2.0f) / 3.0f;
      if (charge > 1.0f) charge = 1.0f;
      if (charge < 0.15f) return;   // Slinky no dibuja carga insuficiente
      speed = (double)charge * 3.0;
    } else {
      if (!SlinkyVisual::GetBool("trajectories", "render_uncharged_bow")) return;
      speed = 3.0;
    }
  } else {
    return;
  }
  double ex = 0.0, ey = 0.0, ez = 0.0;
  if (!JNI::GetEyePosition(ex, ey, ez)) return;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return;
  const double ry = yaw * 3.14159265358979 / 180.0;
  const double rp = pitch * 3.14159265358979 / 180.0;
  double mx = -sin(ry) * cos(rp) * speed;
  double my = -sin(rp) * speed;
  double mz = cos(ry) * cos(rp) * speed;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;

  RefreshTrajTargets();

  // Puntos del recorrido: se dibujan al final porque el color depende de si
  // impacta (color_hit) o no (color_miss), como en Slinky.
  float ptsX[300], ptsY[300];
  int nPts = 0;
  bool hitEntity = false;
  bool hitBlock = false;
  double x = ex, y = ey, z = ez;
  for (int step = 0; step < 300; ++step) {
    x += mx; y += my; z += mz;
    if (PointInTrajTarget(x, y, z)) { hitEntity = true; break; }
    if (!JNI::IsAirAtBlock(x, y, z)) { hitBlock = true; break; }
    mx *= 0.99; my = my * 0.99 - gravity; mz *= 0.99;
    float sx = 0.0f, sy = 0.0f;
    if (!Visual::ProjectToScreen(cam, x, y, z, sx, sy)) continue;
    ptsX[nPts] = sx;
    ptsY[nPts] = sy;
    ++nPts;
    if (nPts >= 300) break;
  }
  if (nPts < 2) return;

  // Perl: impactar un bloque es acierto; arco/arrojadizos: impactar entidad.
  const bool hitColor = pearl ? hitBlock : hitEntity;
  float col[3];
  SlinkyVisual::GetColor("trajectories", hitColor ? "color_hit" : "color_miss", col);
  const ImU32 lineCol = C32((int)(col[0] * 255.0f + 0.5f), (int)(col[1] * 255.0f + 0.5f),
                            (int)(col[2] * 255.0f + 0.5f), 255);
  const float lineW = (std::max)(1.0f, SlinkyVisual::GetFloat("trajectories", "line_width"));
  for (int i = 1; i < nPts; ++i) {
    draw->AddLine(ImVec2(ptsX[i - 1], ptsY[i - 1]), ImVec2(ptsX[i], ptsY[i]), lineCol, lineW);
  }
}

// ===========================================================================
//  Lote 4i: Explosions (spec JAR visual.Explosions)
//  ---------------------------------------------------------------------------
//  CAUSA REAL de "los anillos no se parecen al JAR" (2026-09-23)
//  ---------------------------------------------------------------------------
//  El JAR NO dibuja anillos: dibuja ESFERAS con LWJGL `org.lwjgl.util.glu.Sphere`
//  (`renderRing(radius, slices, damage)`):
//    - Blast ring (inner) : `sphere.draw(4.0F, 24, 24)` con drawStyle GLU_LINE
//      (100011) => ESFERA DE ALAMBRE de radio 4, 24 meridianos/paralelos, con el
//      color al 60 %.
//    - Damage ring (outer): `sphere.draw(8.0F, 32, 32)` con drawStyle
//      GLU_SILHOUETTE (100013) => solo la SILUETA de la esfera de radio 8: el
//      circulo donde la superficie pasa de frente a dorso, que es justo la
//      circunferencia del contorno vista desde la camara (desplazada hacia el
//      centro segun d = R^2/dist y con radio aparente R*sqrt(1 - R^2/dist^2)).
//    - Ambas con blend SRC_ALPHA/ONE_MINUS_SRC_ALPHA, textura desactivada y
//      DEPTH TEST DESACTIVADO => se ven a traves de bloques (por eso sirven como
//      "rango de explosion").
//    - `2D Mode`: `renderCircle(radius)` = circulo PLANO en el plano XZ (64
//      segmentos, lineWidth 2), sin esfera.
//  Lo anterior dibujaba un circulo horizontal en el plano XZ tambien con el modo
//  2D apagado (o sea, la esfera no existia) y en el modo 2D pintaba un circulo de
//  PANTALLA: los dos casos distintos del JAR quedaban cruzados.
// ===========================================================================
static ImU32 ExplosionColor(const Settings& s, float factor) {
  int r, g, b;
  if (s.explosionsRainbow) {
    const double t = ImGui::GetTime();
    const float hue = (float)(t / 5.0 - floor(t / 5.0));
    const ImU32 rb = EspRainbow(hue);
    r = (int)((rb >> 16) & 0xFFu); g = (int)((rb >> 8) & 0xFFu); b = (int)(rb & 0xFFu);
  } else {
    r = (int)s.explosionsR & 255; g = (int)s.explosionsG & 255; b = (int)s.explosionsB & 255;
  }
  int alpha = (int)s.explosionsA;
  if (alpha < 0) alpha = 0;
  if (alpha > 255) alpha = 255;
  const float f = (factor < 0.0f) ? 0.0f : factor;
  r = (int)((float)r * f); g = (int)((float)g * f); b = (int)((float)b * f);
  return C32(r, g, b, alpha);
}

// Circulo PLANO (renderCircle del JAR): 64 segmentos en el plano XZ centrado en
// la entidad, trazado con lineWidth 2.
static void ExploCircleFlat(ImDrawList* draw, const Visual::Camera& cam, double x, double y,
                            double z, double radius, int segs, ImU32 col) {
  float prevX = 0.0f, prevY = 0.0f;
  bool have = false;
  for (int q = 0; q <= segs; ++q) {
    const double ang = 6.283185307179586 * (double)q / (double)segs;
    float sx = 0.0f, sy = 0.0f;
    if (!Visual::ProjectToScreen(cam, x + cos(ang) * radius, y, z + sin(ang) * radius, sx, sy)) {
      have = false;
      continue;
    }
    if (have) draw->AddLine(ImVec2(prevX, prevY), ImVec2(sx, sy), col, 2.0f);
    prevX = sx; prevY = sy; have = true;
  }
}

// ESFERA DE ALAMBRE: lo que dibuja gluSphere con drawStyle GLU_LINE, o sea
// `slices` paralelos + `slices` meridianos con la MISMA subdivision (el JAR pasa
// slices tanto en stacks como en slices: sphere.draw(4.0F, 24, 24)).
static void ExploSphereWire(ImDrawList* draw, const Visual::Camera& cam, double x, double y,
                            double z, double radius, int slices, ImU32 col) {
  const double twoPi = 6.283185307179586;
  const double halfPi = 1.5707963267948966;
  // Paralelos (los polos son puntos: i de 1 a slices-1).
  for (int i = 1; i < slices; ++i) {
    const double phi = -halfPi + 3.141592653589793 * (double)i / (double)slices;
    const double latR = radius * cos(phi);
    const double latY = radius * sin(phi);
    float prevX = 0.0f, prevY = 0.0f;
    bool have = false;
    for (int q = 0; q <= slices; ++q) {
      const double ang = twoPi * (double)q / (double)slices;
      float sx = 0.0f, sy = 0.0f;
      if (!Visual::ProjectToScreen(cam, x + cos(ang) * latR, y + latY, z + sin(ang) * latR, sx, sy)) {
        have = false;
        continue;
      }
      if (have) draw->AddLine(ImVec2(prevX, prevY), ImVec2(sx, sy), col, 1.0f);
      prevX = sx; prevY = sy; have = true;
    }
  }
  // Meridianos: `slices` semicirculos de polo a polo.
  for (int j = 0; j < slices; ++j) {
    const double lon = twoPi * (double)j / (double)slices;
    const double cosLon = cos(lon), sinLon = sin(lon);
    float prevX = 0.0f, prevY = 0.0f;
    bool have = false;
    for (int i = 0; i <= slices; ++i) {
      const double phi = -halfPi + 3.141592653589793 * (double)i / (double)slices;
      const double cp = cos(phi);
      const double px = cp * cosLon, py = sin(phi), pz = cp * sinLon;
      float sx = 0.0f, sy = 0.0f;
      if (!Visual::ProjectToScreen(cam, x + px * radius, y + py * radius, z + pz * radius, sx, sy)) {
        have = false;
        continue;
      }
      if (have) draw->AddLine(ImVec2(prevX, prevY), ImVec2(sx, sy), col, 1.0f);
      prevX = sx; prevY = sy; have = true;
    }
  }
}

// GLU_SILHOUETTE: el JAR dibuja la esfera exterior (radio 8, 32) en modo silueta,
// que es solo la frontera entre caras de frente y de dorso. Geometricamente es el
// circulo de la esfera donde el radio es perpendicular a la vista: su centro esta
// a R^2/dist del centro (hacia dentro) y su radio es R*sqrt(1 - (R/dist)^2). Se
// traza en el plano perpendicular a la direccion camara->centro.
static void ExploSilhouette(ImDrawList* draw, const Visual::Camera& cam, double x, double y,
                            double z, double radius, int segs, ImU32 col) {
  const double dx = x - cam.x, dy = y - cam.y, dz = z - cam.z;
  const double dist = sqrt(dx * dx + dy * dy + dz * dz);
  if (dist <= radius || dist < 1.0e-4) return;      // camara dentro de la esfera
  const double ux = dx / dist, uy = dy / dist, uz = dz / dist;
  const double k = (radius * radius) / dist;
  const double cx = x - ux * k, cy = y - uy * k, cz = z - uz * k;
  const double rApp = radius * sqrt((std::max)(0.0, 1.0 - (radius / dist) * (radius / dist)));
  if (rApp < 0.01) return;
  // Base perpendicular a u.
  double ax = -uz, ay = 0.0, az = ux;
  double al = sqrt(ax * ax + ay * ay + az * az);
  if (al < 1.0e-4) { ax = 1.0; ay = 0.0; az = 0.0; al = 1.0; }
  ax /= al; ay /= al; az /= al;
  const double bx = uy * az - uz * ay;
  const double by = uz * ax - ux * az;
  const double bz = ux * ay - uy * ax;
  float prevX = 0.0f, prevY = 0.0f;
  bool have = false;
  for (int q = 0; q <= segs; ++q) {
    const double ang = 6.283185307179586 * (double)q / (double)segs;
    const double ca = cos(ang) * rApp, sa = sin(ang) * rApp;
    float sx = 0.0f, sy = 0.0f;
    if (!Visual::ProjectToScreen(cam, cx + ax * ca + bx * sa, cy + ay * ca + by * sa,
                                 cz + az * ca + bz * sa, sx, sy)) {
      have = false;
      continue;
    }
    if (have) draw->AddLine(ImVec2(prevX, prevY), ImVec2(sx, sy), col, 1.0f);
    prevX = sx; prevY = sy; have = true;
  }
}

static void DrawExplosions(const Settings& s) {
  if (!s.explosionsEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  JNI::EspEntityInfo ents[64];
  for (int i = 0; i < 64; ++i) ents[i].dist = -1.0;
  JNI::GetEspEntities(ents, 64, 128.0f, true);
  int count = 0;
  while (count < 64 && ents[count].dist >= 0.0) ++count;
  if (count <= 0) return;

  const float blastR = 4.0f;      // JAR: renderRing(4.0F, 24, false)
  const int blastSlices = 24;
  const float dmgR = 8.0f;        // JAR: renderRing(8.0F, 32, true)
  const int dmgSlices = 32;
  const ImU32 blastCol = ExplosionColor(s, 0.6f);   // setColor(0.6F)
  const ImU32 dmgCol = ExplosionColor(s, 1.0f);     // setColor(1.0F)
  for (int i = 0; i < count; ++i) {
    const JNI::EspEntityInfo& e = ents[i];
    if (e.kind != 5) continue;               // EntityTNTPrimed
    if (s.explosions2D) {
      // 2D Mode: circulo PLANO (plano XZ) de 64 segmentos, lineWidth 2.
      if (s.explosionsBlastRing) {
        ExploCircleFlat(draw, cam, e.x, e.y, e.z, (double)blastR, 64, blastCol);
      }
      if (s.explosionsDamageRing) {
        ExploCircleFlat(draw, cam, e.x, e.y, e.z, (double)dmgR, 64, dmgCol);
      }
      continue;
    }
    if (s.explosionsBlastRing) {
      // ESFERA DE ALAMBRE (GLU_LINE): `slices` meridianos + `slices` paralelos.
      ExploSphereWire(draw, cam, e.x, e.y, e.z, (double)blastR, blastSlices, blastCol);
    }
    if (s.explosionsDamageRing) {
      // GLU_SILHOUETTE de la esfera de radio 8 (el contorno visto desde la
      // camara: misma silueta que dibuja gluSphere con drawStyle SILHOUETTE).
      ExploSilhouette(draw, cam, e.x, e.y, e.z, (double)dmgR, dmgSlices, dmgCol);
    }
  }
}

// ===========================================================================
//  Lote 4j: BedPlates (spec JAR visual.BedPlates)
//  Escanea camas dentro de `Distance` (cache con `lastScan`), calcula por cama las
//  defensas (bloques solidos alrededor), la mejor herramienta con el
//  `getBestTool(Block)` del JAR (Shears para lana, Axe para tablones, Pickaxe para
//  obsidiana/piedra/end stone, Hand si no) y la distancia. Dibuja la placa de texto
//  (Scale) y la caja 3D de la cama con color de EQUIPO (de la lana vecina, con los
//  16 colores del JAR), de tema o rainbow.
// ===========================================================================
static const int kTeamWoolRgb[16][3] = {
  {249,255,254}, {249,128,29}, {199,78,189}, {58,179,218},
  {254,216,61},  {128,199,31}, {243,139,170}, {71,79,82},
  {157,157,151}, {22,156,156}, {137,50,184},  {60,68,170},
  {131,84,50},   {94,124,22},  {176,46,38},   {29,29,33}
};
static const char* kTeamWoolName[16] = {
  "White","Orange","Magenta","Light Blue","Yellow","Lime","Pink","Gray",
  "Silver","Cyan","Purple","Blue","Brown","Green","Red","Black"
};

struct VisBedPlate {
  int x, y, z;
  double dist;
  int defense;
  int teamMeta;
  bool valid;
  char tool[16];
};
static VisBedPlate s_bedPlates[64];
static int s_bedPlateCount = 0;
static double s_bedPlateLastScan = -1.0e9;

// getBestTool(Block) del JAR, via el nombre sin ofuscar (robusto en Lunar).
static void BedPlateToolFromBlock(const JNI::BlockInfo& b, char* out, int cap) {
  out[0] = '\0';
  const std::string n(b.name);
  const char* tool = "Hand";
  if (n.find("wool") != std::string::npos) tool = "Shears";
  else if (n.find("planks") != std::string::npos || n.find("wood") != std::string::npos ||
           n.find("log") != std::string::npos) tool = "Axe";
  else if (n.find("obsidian") != std::string::npos || n.find("stone") != std::string::npos) tool = "Pickaxe";
  int w = 0;
  for (int i = 0; tool[i] != '\0' && w < cap - 1; ++i) out[w++] = tool[i];
  out[w] = '\0';
}

static void ScanBedPlates(const Settings& s) {
  s_bedPlateCount = 0;
  JNI::EspBlockInfo beds[64];
  for (int i = 0; i < 64; ++i) beds[i].dist = -1.0;
  JNI::FindBedBlocks(s.bedPlatesDistance, 64, beds);
  int found = 0;
  while (found < 64 && beds[found].dist >= 0.0) ++found;
  for (int i = 0; i < found && s_bedPlateCount < 64; ++i) {
    VisBedPlate& p = s_bedPlates[s_bedPlateCount];
    p.x = beds[i].x; p.y = beds[i].y; p.z = beds[i].z;
    p.dist = beds[i].dist;
    p.defense = 0;
    p.teamMeta = 0;
    p.valid = true;
    p.tool[0] = '\0';
    bool toolDone = false;
    for (int dy = 0; dy <= 1; ++dy) {
      for (int dz = -2; dz <= 2; ++dz) {
        for (int dx = -2; dx <= 2; ++dx) {
          if (dx == 0 && dz == 0 && dy == 0) continue;
          JNI::BlockInfo b;
          if (!JNI::GetBlockInfoAt(p.x + dx, p.y + dy, p.z + dz, b)) continue;
          if (!b.valid || b.air) continue;
          ++p.defense;
          if (std::string(b.name).find("wool") != std::string::npos) p.teamMeta = b.meta & 15;
          if (!toolDone && dy == 1 && dx == 0 && dz == 0) {
            BedPlateToolFromBlock(b, p.tool, (int)sizeof(p.tool));
            toolDone = true;
          }
        }
      }
    }
    if (!toolDone) {
      JNI::BlockInfo b;
      if (JNI::GetBlockInfoAt(p.x + 1, p.y, p.z, b) && b.valid && !b.air) {
        BedPlateToolFromBlock(b, p.tool, (int)sizeof(p.tool));
      } else if (JNI::GetBlockInfoAt(p.x - 1, p.y, p.z, b) && b.valid && !b.air) {
        BedPlateToolFromBlock(b, p.tool, (int)sizeof(p.tool));
      } else {
        BedPlateToolFromBlock(b, p.tool, (int)sizeof(p.tool));
      }
    }
    ++s_bedPlateCount;
  }
}

static void DrawBedPlates(const Settings& s) {
  if (!s.bedPlatesEnabled) {
    s_bedPlateCount = 0;
    return;
  }
  const double now = ImGui::GetTime();
  if (now - s_bedPlateLastScan >= 0.5) {   // cache con lastScan (el JAR lo cachea)
    s_bedPlateLastScan = now;
    ScanBedPlates(s);
  }
  if (s_bedPlateCount <= 0) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  ImFont* body = Render::BodyFont();
  if (!body) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  const Visual::Theme theme = Visual::FromSettings(s);
  float scale = s.bedPlatesScale;
  if (scale < 0.5f) scale = 0.5f;
  if (scale > 2.5f) scale = 2.5f;
  const float size = ImGui::GetFontSize() * scale;
  for (int i = 0; i < s_bedPlateCount; ++i) {
    const VisBedPlate& p = s_bedPlates[i];
    if (!p.valid) continue;
    const int m = (p.teamMeta < 0 || p.teamMeta > 15) ? 0 : p.teamMeta;
    ImU32 boxCol = C32(kTeamWoolRgb[m][0], kTeamWoolRgb[m][1], kTeamWoolRgb[m][2], 235);
    if (s.bedPlatesBoxColor == 1) boxCol = Visual::Accent(theme);
    else if (s.bedPlatesBoxColor == 2) {
      const double tt = ImGui::GetTime();
      boxCol = EspRainbow((float)(tt / 5.0 - floor(tt / 5.0)));
    }
    if (s.bedPlatesShowBox) {
      float sx[8], sy[8];
      if (EspBoxPoints(cam, (float)p.x, (float)p.y, (float)p.z,
                       (float)p.x + 1.0f, (float)p.y + 0.5625f, (float)p.z + 1.0f, sx, sy) != 0u) {
        EspDrawEdges(draw, sx, sy, boxCol, 2.0f);
      }
    }
    if (!s.bedPlatesShowPlates) continue;
    float tx = 0.0f, ty = 0.0f;
    if (!Visual::ProjectToScreen(cam, (double)p.x + 0.5, (double)p.y + 1.35,
                                 (double)p.z + 0.5, tx, ty)) continue;
    std::vector<std::string> lines;
    std::vector<ImU32> cols;
    char buf[96];
    snprintf(buf, sizeof(buf), "%s bed", kTeamWoolName[m]);
    lines.push_back(buf);
    cols.push_back(boxCol);
    if (s.bedPlatesShowDefense) {
      snprintf(buf, sizeof(buf), "Defense: %d", p.defense);
      lines.push_back(buf);
      cols.push_back(C32(255, 255, 255, 240));
    }
    if (s.bedPlatesShowTool && p.tool[0] != '\0') {
      snprintf(buf, sizeof(buf), "Tool: %s", p.tool);
      lines.push_back(buf);
      cols.push_back(C32(220, 220, 220, 235));
    }
    if (s.bedPlatesShowDistance) {
      snprintf(buf, sizeof(buf), "%.1fm", p.dist);
      lines.push_back(buf);
      cols.push_back(C32(200, 200, 200, 235));
    }
    float maxW = 0.0f;
    for (std::size_t k = 0; k < lines.size(); ++k) {
      const float w = body->CalcTextSizeA(size, FLT_MAX, 0.0f, lines[k].c_str()).x;
      if (w > maxW) maxW = w;
    }
    const float lineH = size + 1.0f;
    draw->AddRectFilled(ImVec2(tx - maxW * 0.5f - 3.0f, ty - 2.0f),
                        ImVec2(tx + maxW * 0.5f + 3.0f, ty + lineH * (float)lines.size() + 1.0f),
                        C32(0, 0, 0, 130), 2.0f);
    for (std::size_t k = 0; k < lines.size(); ++k) {
      const float w = body->CalcTextSizeA(size, FLT_MAX, 0.0f, lines[k].c_str()).x;
      HudTextShadow(draw, body, size, ImVec2(tx - w * 0.5f, ty + (float)k * lineH), cols[k], lines[k]);
    }
  }
}

// ===========================================================================
//  Nametags Cloud Client (visual.NameTags)
//  Placa solida estilo navbar + icono de jugador IMPORTADO (no dibujado) +
//  nombre en la fuente de los encabezados (Changa One italic) + barra de vida
//  segmentada de las notificaciones + franja superior estilo categoria con
//  armadura (iconos Webisso minecraft-item-icons) y objeto en mano.
//  Iconos: assets/nametags/player.png y assets/items/*.png (Webisso:
//  https://github.com/Webisso/minecraft-item-icons). Si falta el PNG, fallback
//  a FA / caja con inicial (nunca rompe el frame).
// ===========================================================================
static std::string NtDllDir() {
  HMODULE hm = nullptr;
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         (LPCSTR)&NtDllDir, &hm) && hm) {
    char p[MAX_PATH] = {};
    if (GetModuleFileNameA(hm, p, MAX_PATH)) {
      std::string d = p;
      const size_t s = d.find_last_of("\\/");
      if (s != std::string::npos) return d.substr(0, s + 1);
    }
  }
  return std::string();
}

static unsigned int NtTexFor(const std::string& base) {
  // base sin extension ("diamond_sword", "player"). "" = sin icono.
  if (base.empty()) return 0;
  static std::unordered_map<std::string, unsigned int> cache;
  static std::unordered_map<std::string, bool> missed;
  auto it = cache.find(base);
  if (it != cache.end()) return it->second;
  if (missed.count(base)) return 0;
  const std::string dllDir = NtDllDir();
  std::vector<std::string> cands;
  if (base == "player") {
    if (!dllDir.empty()) {
      cands.push_back(dllDir + "assets\\nametags\\player.png");
      cands.push_back(dllDir + "player.png");
    }
    cands.push_back("assets/nametags/player.png");
    cands.push_back("./assets/nametags/player.png");
  } else {
    // Webisso usa guiones (diamond-sword.png); aqui se guarda con '_' para que
    // el lookup del JNI sea directo. Se prueban las dos variantes.
    std::string hyphen = base;
    for (char& c : hyphen) if (c == '_') c = '-';
    if (!dllDir.empty()) {
      cands.push_back(dllDir + "assets\\items\\" + base + ".png");
      cands.push_back(dllDir + "assets\\items\\" + hyphen + ".png");
      cands.push_back(dllDir + "assets\\nametags\\" + base + ".png");
    }
    cands.push_back("assets/items/" + base + ".png");
    cands.push_back("assets/items/" + hyphen + ".png");
    cands.push_back("./assets/items/" + base + ".png");
    cands.push_back("assets/nametags/" + base + ".png");
  }
  for (const std::string& path : cands) {
    std::ifstream in(path, std::ios::binary);
    if (!in) continue;
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) continue;
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;
    std::string err;
    if (!ImageDecode::FromMemory(bytes, &w, &h, &rgba, &err)) continue;
    if (w <= 0 || h <= 0 || rgba.empty()) continue;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) continue;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, 0x812F);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, 0x812F);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    cache[base] = tex;
    return tex;
  }
  missed[base] = true;
  return 0;
}

// Normaliza el unlocalized corto del JNI ("diamondsword", "diamond_sword",
// "item.diamondHelmet" ya limpio) al nombre base Webisso ("diamond_sword").
// `meta` (0..15) resuelve variantes por metadata (lana y bloques de colores);
// `isBlock` distingue la lana ("cloth" en bloque) del cuero ("cloth" en item).
static std::string NtItemBase(const char* kind, int meta = -1, bool isBlock = false) {
  if (!kind || !*kind) return std::string();
  std::string s = kind;
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
  }
  // Quita restos de prefijo por si acaso.
  const char* prefixes[] = { "item_", "tile_", "item.", "tile." };
  for (const char* p : prefixes) {
    const size_t n = strlen(p);
    if (s.rfind(p, 0) == 0) { s = s.substr(n); break; }
  }
  auto has = [&](const char* sub) { return s.find(sub) != std::string::npos; };
  // Lana: 16 colores por metadata (0=blanca..15=negra). Cubre todos los tipos
  // sin vender logica por color: el meta sale directo del ItemStack.
  if (has("wool") || (isBlock && has("cloth"))) {
    static const char* kWool[16] = { "white", "orange", "magenta", "light_blue",
      "yellow", "lime", "pink", "gray", "light_gray", "cyan", "purple", "blue",
      "brown", "green", "red", "black" };
    const char* c = (meta >= 0 && meta < 16) ? kWool[meta] : "white";
    return std::string(c) + "_wool";
  }
  // Mapeo completo al catalogo Webisso (assets/items/*.png, guion->'_').
  // Cubre armaduras, armas, herramientas, bloques comunes, comida y miscelanea
  // de 1.8. Lo desconocido devuelve "" y el slot usa fallback con inicial.
  // NOTA 1.8: la armadura de cuero (teñida o no) usa unlocalized "cloth"
  // (helmetCloth, chestplateCloth...), asi que "cloth" = cuero de cualquier color.
  const bool isArmor = has("helmet") || has("helm") || has("cap") || has("chest") ||
                       has("tunic") || has("plate") || has("legging") || has("pants") ||
                       has("leg") || has("boot") || has("cloth");
  const bool isSword = has("sword") || has("sabre") || has("katana") || has("spear") ||
                       has("mace") || has("trident");
  const bool isTool = has("pickaxe") || has("pick") || has("axe") || has("shovel") ||
                      has("spade") || has("hoe");
  std::string mat;
  if (has("diamond")) mat = "diamond";
  else if (has("netherite")) mat = "netherite";
  else if (has("iron")) mat = "iron";
  else if (has("gold")) mat = "golden";
  else if (has("chain")) mat = "chainmail";
  else if (has("leather") || has("cloth")) mat = "leather";
  else if (has("copper")) mat = "copper";
  else if (has("stone") || has("cobble")) mat = "stone";
  else if (has("wood") || has("plank") || has("oak") || has("birch") ||
           has("spruce") || has("jungle") || has("acacia")) mat = "wooden";
  if (isArmor && !mat.empty()) {
    if (has("helmet") || has("helm") || has("cap")) return mat + "_helmet";
    if (has("chest") || has("tunic") || has("plate")) return mat + "_chestplate";
    if (has("legging") || has("pants") || has("leg")) return mat + "_leggings";
    if (has("boot")) return mat + "_boots";
  }
  if ((isSword || isTool) && !mat.empty()) {
    if (has("sword") || has("sabre") || has("katana") || has("spear") ||
        has("mace") || has("trident")) return mat + "_sword";
    if (has("pickaxe") || (has("pick") && !has("pickaxe"))) return mat + "_pickaxe";
    if (has("axe") && !has("pickaxe")) return mat + "_axe";
    if (has("shovel") || has("spade")) return mat + "_shovel";
    if (has("hoe")) return mat + "_hoe";
  }
  // Bloques y objetos sin material (nombre directo Webisso).
  if (s == "stick") return "stick";
  if (has("splash")) return "splash_potion";
  if (has("glass")) return "glass";
  if (has("cobble") && has("wall")) return "cobblestone_wall";
  if (has("cobble")) return "cobblestone";
  if (has("iron") && has("door")) return "iron_door";
  if (has("oak") && has("plank")) return "oak_planks";
  if (has("plank")) return "oak_planks";
  if (has("obsidian")) return "obsidian";
  if (has("dirt") && !has("coarse")) return "dirt";
  if (has("sand") && !has("sandstone")) return "sand";
  if (has("wool")) return "white_wool";
  if (has("stone") && !has("sword") && !has("pick") && !has("axe") &&
      !has("shovel") && !has("hoe")) return "stone";
  if (has("bow")) return "bow";
  if (has("arrow") && !has("bow")) return "arrow";
  if (has("rod") || has("fishing")) return "fishing_rod";
  if (has("applegold") || has("goldenapple") || has("godapple") ||
      (has("golden") && has("apple")) || (has("enchanted") && has("apple"))) return "golden_apple";
  if (has("apple")) return "apple";
  if (has("pearl")) return "ender_pearl";
  if (has("potion") || has("bottle")) return "potion";
  if (has("bread")) return "bread";
  if (has("beef") || has("steak") || has("meat") || has("chicken") ||
      has("pork") || has("mutton")) return "cooked_beef";
  return std::string();
}

static const char* NtRoman(int n) {
  switch (n) {
  case 1: return "I";
  case 2: return "II";
  case 3: return "III";
  case 4: return "IV";
  case 5: return "V";
  default: return "";
  }
}

// Contador del stack (x64, x6...): mismo font, tamano, color y visibilidad que
// los niveles I-IV. Abajo-izquierda del icono para no chocar con el
// encantamiento (abajo-derecha). Solo si hay mas de 1.
static void NtCountBadge(ImDrawList* draw, ImFont* headFont, float enchPx,
                         const ImVec2& i0, const ImVec2& i1, int count, float scale) {
  if (!draw || !headFont || count <= 1) return;
  char buf[8];
  snprintf(buf, sizeof(buf), "x%d", count > 64 ? 64 : count);
  const ImVec2 tp(i0.x + 1.0f * scale, i1.y - enchPx - 1.0f * scale);
  HudStickerText(draw, headFont, enchPx, ImVec2(tp.x + 1.0f, tp.y + 1.0f),
                 buf, C32(0, 0, 0, 200), C32(0, 0, 0, 200), 1, 0.0f);
  HudStickerText(draw, headFont, enchPx, tp,
                 buf, C32(255, 255, 255, 255), C32(10, 4, 6, 230), 1, 0.0f);
}

// ===========================================================================
//  Player ESP (port 1:1 de SlinkyFX `player_esp`).
//  Caja 0.8 x 2.0 x 0.8 (player_esp_flat_scale 0.4, alto 2) anclada a los pies.
//    mode 0 = caja 2D: bounding box de las 8 esquinas proyectadas.
//    mode 1 = caja 3D: aristas (y caras) de la caja de mundo proyectadas.
//  Opciones EXACTAS de Slinky: range, hide_friendlies (mascara skip =
//  hide_friendlies*5 + 2: 2 = bot se omite SIEMPRE, 1|4 = amigo),
//  color_mode / override_target_color, line_width, filled (2D 0.25 / 3D 0.20),
//  show_2d_box (gatea las DOS cajas; el objetivo se dibuja siempre),
//  show_health_bar y hurt_effect (x = hurt - partial; k = min(10, x) * 0.1).
//  El acabado (paleta del tema + tarjeta de vida segmentada) es el de
//  Cloud Client; la logica, la geometria y los parametros son los de Slinky.
// ===========================================================================
static void DrawPlayers(const Settings& s) {
  if (!s.playersEnabled) return;
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  const Visual::Theme theme = Visual::FromSettings(s);
  const float dt = ImGui::GetIO().DeltaTime;
  const float fade = EaseHud("players", true, dt, 9.0f, 12.0f);
  if (fade <= 0.01f) return;
  const int v0 = draw->VtxBuffer.Size;

  // --- Opciones del modulo (Slinky) ----------------------------------------
  const bool hideFriendlies = SlinkyVisual::GetBool("player_esp", "hide_friendlies");
  const int mode = SlinkyVisual::GetChoice("player_esp", "mode");   // 0 2D, 1 3D
  const bool show2DBox = SlinkyVisual::GetBool("player_esp", "show_2d_box");
  const bool filled = SlinkyVisual::GetBool("player_esp", "filled");
  const bool healthBar = SlinkyVisual::GetBool("player_esp", "show_health_bar");
  const bool hurtEffect = SlinkyVisual::GetBool("player_esp", "hurt_effect");
  const bool overrideTarget = SlinkyVisual::GetBool("player_esp", "override_target_color");
  const bool manualColors = SlinkyVisual::GetChoice("player_esp", "color_mode") != 0;
  float lineW = SlinkyVisual::GetFloat("player_esp", "line_width");
  if (lineW < 1.0f) lineW = 1.0f;
  if (lineW > 4.0f) lineW = 4.0f;
  float range = SlinkyVisual::GetFloat("player_esp", "range");
  if (range < 5.0f) range = 5.0f;
  if (range > 300.0f) range = 300.0f;
  float op = s.playersOpacity / 100.0f;
  if (op < 0.0f) op = 0.0f;
  if (op > 1.0f) op = 1.0f;

  const ImU32 accent = Visual::Accent(theme);
  float colEnemy[3] = { 1.0f, 1.0f, 1.0f };
  float colFriendly[3] = { 0.35f, 0.90f, 0.45f };
  float colTarget[3] = { 1.0f, 0.35f, 0.35f };
  SlinkyVisual::GetColor("player_esp", "color_enemies", colEnemy);
  SlinkyVisual::GetColor("player_esp", "color_friendlies", colFriendly);
  SlinkyVisual::GetColor("player_esp", "color_target", colTarget);
  auto optionColor = [&](const float c[3]) -> ImU32 {
    auto q = [](float v) { return (int)((v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)) * 255.0f + 0.5f); };
    return C32(q(c[0]), q(c[1]), q(c[2]), (int)(255.0f * op));
  };
  // Automatico = paleta del tema (Slinky usa el color de equipo del nombre;
  // Cloud Client conserva su acento). Manual = colores del menu.
  const ImU32 autoCol = Visual::ScaleAlpha(accent, op);

  // Objetivo actual para override_target_color (el mismo target de las auras).
  double targetX = 0.0, targetY = 0.0, targetZ = 0.0;
  bool hasTarget = false;
  if (overrideTarget) {
    hasTarget = JNI::GetBestTarget(targetX, targetY, targetZ, range, 180.0f);
  }

  JNI::EspPlayerInfo players[100];
  for (int i = 0; i < 100; ++i) players[i].dist = -1.0;
  // Slinky recoge hasta 100 jugadores del mundo (invisibles incluidos).
  JNI::GetEspPlayers(players, 100, range, true, false);
  int count = 0;
  while (count < 100 && players[count].dist >= 0.0) ++count;
  if (count <= 0) { ScaleAlphaFrom(draw, v0, fade); return; }
  // Lejos primero (Slinky: qsort por dist2 descendente).
  std::sort(players, players + count, [](const JNI::EspPlayerInfo& a, const JNI::EspPlayerInfo& b) {
    return a.dist > b.dist;
  });

  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  const float half = 0.4f;    // player_esp_flat_scale: 0.8 de ancho
  const float height = 2.0f;  // alto de la caja
  const double partial = (double)cam.partialTicks;

  // Caras del cubo (misma indexacion bit0=X, bit1=Z, bit2=Y que EspDrawEdges).
  static const int faces[6][4] = {
    {0, 2, 6, 4}, {1, 3, 7, 5}, {0, 1, 5, 4},
    {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 5, 7, 6},
  };

  for (int i = 0; i < count; ++i) {
    const JNI::EspPlayerInfo& p = players[i];
    if (p.dist < 0.0 || p.dist > (double)range) continue;
    if (p.dead) continue;
    // Mascara de Slinky: bot SIEMPRE; amigo solo con hide_friendlies.
    if (p.bot) continue;
    if (hideFriendlies && p.friendly) continue;

    bool isTarget = false;
    if (hasTarget) {
      const double ddx = p.x - targetX, ddy = p.y - targetY, ddz = p.z - targetZ;
      isTarget = (ddx * ddx + ddy * ddy + ddz * ddz) < 1.44;  // 1.2 bloques
    }

    ImU32 col = autoCol;
    if (isTarget) col = optionColor(colTarget);
    else if (manualColors) col = optionColor(p.friendly ? colFriendly : colEnemy);

    // Hurt effect: tinte hacia rojo puro, k = min(10, hurt - partial) * 0.1.
    if (hurtEffect && p.hurtTime > 0) {
      const float x = (float)p.hurtTime - (float)partial;
      float k = (x < 10.0f ? x : 10.0f) * 0.1f;
      if (k < 0.0f) k = 0.0f;
      if (k > 1.0f) k = 1.0f;
      col = Visual::LerpRgb(col, C32(255, 0, 0, 255), k, 1.0f);
    }

    // 8 esquinas del mundo (base = posicion de los pies del jugador).
    float sx[8], sy[8];
    bool ok = true;
    for (int k = 0; k < 8 && ok; ++k) {
      const double wx = p.x + ((k & 1) ? half : -half);
      const double wy = p.y + ((k & 4) ? height : 0.0);
      const double wz = p.z + ((k & 2) ? half : -half);
      ok = Visual::ProjectToScreen(cam, wx, wy, wz, sx[k], sy[k]);
    }
    if (!ok) continue;   // Slinky descarta la caja si una esquina queda detras

    float x0 = sx[0], x1 = sx[0], y0 = sy[0], y1 = sy[0];
    for (int k = 1; k < 8; ++k) {
      if (sx[k] < x0) x0 = sx[k];
      if (sx[k] > x1) x1 = sx[k];
      if (sy[k] < y0) y0 = sy[k];
      if (sy[k] > y1) y1 = sy[k];
    }
    // En pantalla (Slinky): al menos uno de los dos extremos de la caja visible.
    const bool minOn = (x0 >= 0.0f && y0 >= 0.0f && x0 <= disp.x && y0 <= disp.y);
    const bool maxOn = (x1 >= 0.0f && x1 <= disp.x && y1 >= 0.0f && y1 <= disp.y);
    if (!minOn && !maxOn) continue;
    // Cordura: un jugador pegado al plano cercano no debe estirar la caja.
    if (!(x1 - x0 < disp.x && y1 - y0 < disp.y)) continue;

    const ImU32 fillCol = Visual::ScaleAlpha(col, (mode == 1) ? 0.20f : 0.25f);
    // show_2d_box gatea las DOS cajas; el objetivo se dibuja siempre.
    const bool drawBox = show2DBox || isTarget;

    if (drawBox) {
      if (mode == 1) {
        if (filled) {
          for (int f = 0; f < 6; ++f) {
            ImVec2 q[4];
            for (int k = 0; k < 4; ++k) q[k] = ImVec2(sx[faces[f][k]], sy[faces[f][k]]);
            draw->AddConvexPolyFilled(q, 4, fillCol);
          }
        }
        EspDrawEdges(draw, sx, sy, col, lineW);
      } else {
        if (filled) draw->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fillCol, 0.0f);
        draw->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), col, 0.0f, lineW, 0);
      }
    }

    if (healthBar) {
      // Tarjeta de vida de Cloud Client anclada a la izquierda de la caja, con la
      // fraccion EXACTA de Slinky: (hp + absorb) / (maxHp + absorb).
      const float maxHp = (p.maxHp > 0.1f) ? p.maxHp : 20.0f;
      const float abs = (p.absorb > 0.0f) ? p.absorb : 0.0f;
      float frac = (p.hp + abs) / (maxHp + abs);
      if (frac < 0.0f) frac = 0.0f;
      if (frac > 1.0f) frac = 1.0f;
      float barW = s.playersEspHealthWidth;
      if (barW < 3.0f) barW = 3.0f;
      if (barW > 10.0f) barW = 10.0f;
      const float off = lineW + 1.0f + 4.0f;   // hueco de Slinky (lineW + 1 + 4)
      const ImVec2 bp0(x0 - off - barW, y0 - 3.0f);
      const ImVec2 bp1(x0 - off, y1 + 3.0f);
      DrawSolidHudCard(draw, bp0, bp1, 2.5f, theme);
      draw->AddRect(ImVec2(bp0.x - 1.5f, bp0.y - 1.5f), ImVec2(bp1.x + 1.5f, bp1.y + 1.5f),
                    C32(5, 6, 8, (int)(235.0f * op)), 4.0f, 2.5f, 0);
      const float ix0 = bp0.x + 2.0f, ix1 = bp1.x - 2.0f;
      const float iy0 = bp0.y + 2.0f, iy1 = bp1.y - 2.0f;
      int segs = (int)((iy1 - iy0) / 9.0f);
      if (segs < 5) segs = 5;
      if (segs > 13) segs = 13;
      const float gap = 2.0f;
      const float segH = ((iy1 - iy0) - gap * (float)(segs - 1)) / (float)segs;
      if (segH >= 1.5f) {
        const ImU32 lifeCol = HudLifeColor(frac, (int)(255.0f * op));
        const float segFilled = frac * (float)segs;
        for (int sgI = 0; sgI < segs; ++sgI) {
          const float sy1 = iy1 - (float)sgI * (segH + gap);
          const float sy0 = sy1 - segH;
          draw->AddRectFilled(ImVec2(ix0, sy0), ImVec2(ix1, sy1),
                              C32(255, 255, 255, (int)(20.0f * op)), 1.5f);
          const float f = segFilled - (float)sgI;
          if (f <= 0.02f) continue;
          float fh = segH * (f > 1.0f ? 1.0f : f);
          if (fh < 0.0f) fh = 0.0f;
          const float fy0 = sy1 - fh;
          if (sy1 > fy0 + 0.5f) {
            draw->AddRectFilled(ImVec2(ix0, fy0), ImVec2(ix1, sy1), lifeCol, 1.5f);
            draw->AddLine(ImVec2(ix0 + 1.0f, fy0 + 1.0f), ImVec2(ix0 + 1.0f, sy1 - 1.0f),
                          C32(255, 255, 255, (int)(70.0f * op)), 1.0f);
          }
        }
      }
    }
  }
  ScaleAlphaFrom(draw, v0, fade);
}

static void DrawNametags(const Settings& s) {
  static bool s_wasHidden = false;
  static double s_lastHide = -1.0e9;
  if (!s.nametagEnabled) {
    if (s_wasHidden) {
      JNI::SetVanillaNameTagsHidden(false);
      s_wasHidden = false;
    }
    // El fade global debe volver a 0 al apagar para la proxima aparicion suave.
    const float dtOff = ImGui::GetIO().DeltaTime;
    EaseHud("nametags", false, dtOff, 9.0f, 12.0f);
    return;
  }
  // Ocultar vanilla: se reaplica cada 0.5 s (entran jugadores nuevos) y no una
  // sola vez al activar. Antes la logica estaba invertida y solo se llamaba al
  // togglear, por eso se veian las DOS etiquetas ("2DUser" grande vanilla +
  // placa propia).
  if (s.nametagHideVanilla) {
    const double nowHide = ImGui::GetTime();
    if (!s_wasHidden || nowHide - s_lastHide >= 0.5) {
      if (JNI::SetVanillaNameTagsHidden(true)) s_wasHidden = true;
      s_lastHide = nowHide;
    }
  } else if (s_wasHidden) {
    JNI::SetVanillaNameTagsHidden(false);
    s_wasHidden = false;
  }

  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;
  ImFont* bodyFont = Render::BodyFont();
  ImFont* boldFont = Render::BoldFont();
  ImFont* monoFont = Render::MonoBoldFont();
  if (!monoFont) monoFont = Render::MonoFont();
  ImFont* iconFont = Render::IconFont();
  ImFont* headFont = Render::HeadFont();
  if (!headFont) headFont = Render::LogoFont();
  if (!headFont) headFont = boldFont;
  if (!headFont || !bodyFont) return;
  Visual::Camera cam;
  if (!Visual::ReadCamera(cam)) return;
  const Visual::Theme theme = Visual::FromSettings(s);

  const float dt = ImGui::GetIO().DeltaTime;
  const float fade = EaseHud("nametags", true, dt, 9.0f, 12.0f);
  if (fade <= 0.01f) return;
  const int v0 = draw->VtxBuffer.Size;

  float baseScale = s.nametagScale;
  if (baseScale < 0.5f) baseScale = 0.5f;
  if (baseScale > 2.0f) baseScale = 2.0f;
  float range = s.nametagRange;
  if (range < 8.0f) range = 8.0f;
  if (range > 128.0f) range = 128.0f;

  // El nombre es siempre blanco (diseno actual del modulo). El color
  // Tema/Custom del picker vive en el Glow y los acentos de la placa.
  const ImU32 nameCol = C32(255, 255, 255, 255);
  ImU32 glowBase = Visual::Accent(theme);
  if (s.nametagColorMode == 1) {
    int r = (int)s.nametagR, g = (int)s.nametagG, b = (int)s.nametagB;
    if (r < 0) r = 0; if (r > 255) r = 255;
    if (g < 0) g = 0; if (g > 255) g = 255;
    if (b < 0) b = 0; if (b > 255) b = 255;
    glowBase = C32(r, g, b, 255);
  }

  JNI::EspPlayerInfo players[64];
  for (int i = 0; i < 64; ++i) players[i].dist = -1.0;
  // show_own_name_tag de Slinky: la etiqueta propia solo en tercera persona.
  const bool showOwn = SlinkyVisual::GetBool("name_tags", "show_own_name_tag") &&
                       cam.thirdPersonView != 0;
  JNI::GetEspPlayers(players, 64, range, true, true, showOwn);
  int count = 0;
  while (count < 64 && players[count].dist >= 0.0) ++count;
  if (count <= 0) { ScaleAlphaFrom(draw, v0, fade); return; }

  // Salud suavizada por jugador (lag como PlayerESP, sin saltos).
  static std::unordered_map<std::string, float> s_hpShown;
  const float hpLerp = (std::min)(1.0f, dt * 7.0f);
  std::vector<std::string> seen;
  seen.reserve((size_t)count);

  const unsigned int playerTex = NtTexFor("player");
  const ImVec2 disp = ImGui::GetIO().DisplaySize;
  // health_fmt de Slinky: 0 = HP (0-20), 1 = corazones (0.0-10.0).
  auto fmtHealth = [](float hp, char* buf, size_t cap) {
    if (SlinkyVisual::GetChoice("name_tags", "health_fmt") == 1) {
      snprintf(buf, cap, " %.1f", hp * 0.5f);
    } else {
      snprintf(buf, cap, " %d", (int)ceilf(hp));
    }
  };

  // use_display_name de Slinky: solo cuando no hay salud ni distancia en la
  // etiqueta (si no, el formato lo construye el modulo).
  auto chooseName = [&](const JNI::EspPlayerInfo& q) {
    if (SlinkyVisual::GetBool("name_tags", "use_display_name") &&
        !s.nametagShowHealthNumber && !s.nametagShowDistance && q.displayName[0]) {
      return std::string(q.displayName);
    }
    return std::string(q.name);
  };

  // Medidas de una placa con una escala dada (pura: sin efectos ni GL).
  // Los objetos usan el mismo modulo de escala que el encabezado, asi todo el
  // tag crece/encoge junto y siempre se ve proporcionado.
  auto measureCard = [&](const JNI::EspPlayerInfo& q, const std::string& nm, float sc,
                         float& outW, float& outH) {
    int nA = 0;
    if (s.nametagShowArmor) {
      for (int a = 0; a < 4; ++a) {
        if (q.armorDur[a] >= 0.0f) ++nA;
      }
    }
    const bool hH = (s.nametagShowHeld && q.heldKind[0] != '\0');
    const int nS = nA + (hH ? 1 : 0);
    const bool hR = (nS > 0);
    char hb2[24] = { 0 };
    if (s.nametagShowHealthNumber) fmtHealth(q.hp, hb2, sizeof(hb2));
    char db2[24] = { 0 };
    if (s.nametagShowDistance) snprintf(db2, sizeof(db2), " %.0fm", q.dist);
    const float nW = HudTrackedWidth(headFont, 15.0f * sc, nm, 0.5f);
    const float hW = hb2[0] ? monoFont->CalcTextSizeA(11.0f * sc, FLT_MAX, 0.0f, hb2).x : 0.0f;
    const float dW = db2[0] ? bodyFont->CalcTextSizeA(11.0f * sc, FLT_MAX, 0.0f, db2).x : 0.0f;
    float w = (18.0f * sc + 6.0f * sc + nW + hW + dW) + 24.0f * sc;
    const float mW = 150.0f * sc;
    if (w < mW) w = mW;
    if (hR && nS > 0) {
      const float need = (float)nS * (22.0f * sc) + (float)(nS - 1) * (4.0f * sc) + 6.0f * sc;
      if (need > w) w = need;
    }
    const float aH = hR ? (22.0f * sc + 6.0f * sc) : 0.0f;
    outW = w;
    outH = aH + 22.0f * sc + (s.nametagShowHealthBar ? 10.0f * sc : 0.0f) + 6.0f * sc;
  };

  struct NtCand { int idx; float sx, sy, sc, w, h, dist; };
  NtCand cands[64];
  int nC = 0;
  // Pass 1: filtrar + proyectar + medir con escala atenuada por distancia (el
  // tag lejano encoge entero: encabezado, slots y barra juntos).
  for (int i = 0; i < count && nC < 64; ++i) {
    const JNI::EspPlayerInfo& q = players[i];
    if (q.dist < 0.0 || q.dist > (double)range) continue;
    if (q.dead) continue;
    if (s.nametagOnlyVisible && !q.visible) continue;
    if (!q.name[0]) continue;
    const double cx0 = (q.minX + q.maxX) * 0.5;
    const double cz0 = (q.minZ + q.maxZ) * 0.5;
    const double topY0 = (double)q.maxY + 0.55;
    float qx = 0.0f, qy = 0.0f;
    if (!Visual::ProjectToScreen(cam, cx0, topY0, cz0, qx, qy)) continue;
    float df = (float)(q.dist / (double)range);
    if (df < 0.0f) df = 0.0f;
    if (df > 1.0f) df = 1.0f;
    // distance_scaling: sin atenuacion por distancia (Slinky nunca encoge por
    // debajo del tamano base cuando esta activo).
    float psc = baseScale;
    if (!SlinkyVisual::GetBool("name_tags", "distance_scaling")) {
      psc = baseScale * (1.0f - 0.45f * df);
    }
    if (psc < 0.5f) psc = 0.5f;
    if (psc > 2.0f) psc = 2.0f;
    float cW = 0.0f, cH = 0.0f;
    const std::string candName = chooseName(q);
    measureCard(q, candName, psc, cW, cH);
    // Estrictamente pegado: la base de la placa ES la cabeza proyectada. Sin
    // clamp a bordes (eso pegaba tags fuera de vista al filo). Fuera de
    // frustum = fuera.
    // Solo se descarta lo totalmente fuera de pantalla (ImGui recorta el resto):
    // un tag a medio salir sigue siendo informacion valida del borde.
    if (qx + cW * 0.5f < 0.0f || qx - cW * 0.5f > disp.x) continue;
    if (qy < 0.0f || qy - cH > disp.y) continue;
    cands[nC++] = NtCand{ i, qx, qy, psc, cW, cH, (float)q.dist };
  }
  if (nC <= 0) { ScaleAlphaFrom(draw, v0, fade); return; }

  // Pass 2: ordenar lejos-primero con desempate por indice (orden total
  // determinista: el apilado no parpadea entre frames). Se dibujan TODOS los
  // candidatos (tope 64 = lo que trae el bridge): ninguna omision dentro del
  // rango. La atenuacion por distancia ya compacta al grupo lejano y el
  // cercano queda encima al dibujarse el ultimo.
  std::sort(cands, cands + nC, [](const NtCand& a, const NtCand& b) {
    if (a.dist != b.dist) return a.dist > b.dist;
    return a.idx < b.idx;
  });

  // Pass 3: dibujar en ese orden (lejos primero, cerca encima). Las placas
  // pueden solaparse libremente: cada una queda estrictamente pegada a su
  // jugador, sin omitir a nadie ni desplazar nada.
  for (int si = 0; si < nC; ++si) {
    const JNI::EspPlayerInfo& p = players[cands[si].idx];
    const float scale = cands[si].sc;
    const float cardW = cands[si].w;
    const float cardH = cands[si].h;
    const float sx = cands[si].sx;
    const float sy = cands[si].sy;
    const float headPx = 15.0f * scale;
    const float subPx = 11.0f * scale;
    const float iconSz = 18.0f * scale;
    const float itemSz = 22.0f * scale;
    const float itemGap = 4.0f * scale;
    const float innerPad = 3.0f * scale;
    const float rounding = 7.0f * scale;
    const float enchPx = 12.0f * scale;
    const float mainH = 22.0f * scale;

    const std::string pname = chooseName(p);
    const bool showEnch = SlinkyVisual::GetBool("name_tags", "show_enchants");
    const bool textShadow = SlinkyVisual::GetBool("name_tags", "text_shadow");
    seen.push_back(pname);
    const float maxHp = (p.maxHp > 0.1f) ? p.maxHp : 20.0f;
    const float realFrac = (std::max)(0.0f, (std::min)(1.0f, (p.hp + p.absorb) / maxHp));
    auto hIt = s_hpShown.find(pname);
    float shownHp = (hIt == s_hpShown.end()) ? realFrac : hIt->second;
    shownHp += (realFrac - shownHp) * hpLerp;
    if (fabsf(realFrac - shownHp) < 0.002f) shownHp = realFrac;
    s_hpShown[pname] = shownHp;

    // Solo piezas REALES: si no hay nada, la fila superior se omite entera.
    int armorIdx[4];
    int nArmor = 0;
    if (s.nametagShowArmor) {
      for (int a = 0; a < 4; ++a) {
        if (p.armorDur[a] >= 0.0f) armorIdx[nArmor++] = a;
      }
    }
    const bool hasHeld = (s.nametagShowHeld && p.heldKind[0] != '\0');
    const bool hasArmorRow = (nArmor > 0 || hasHeld);
    const int nSlots = nArmor + (hasHeld ? 1 : 0);

    // Anchos (recalculados con la escala ya atenuada del candidato).
    char hpBuf[24] = { 0 };
    if (s.nametagShowHealthNumber) fmtHealth(p.hp, hpBuf, sizeof(hpBuf));
    char distBuf[24] = { 0 };
    if (s.nametagShowDistance) snprintf(distBuf, sizeof(distBuf), " %.0fm", p.dist);
    const float nameW = HudTrackedWidth(headFont, headPx, pname, 0.5f);
    const float hpW = hpBuf[0] ? monoFont->CalcTextSizeA(subPx, FLT_MAX, 0.0f, hpBuf).x : 0.0f;
    const float distW = distBuf[0] ? bodyFont->CalcTextSizeA(subPx, FLT_MAX, 0.0f, distBuf).x : 0.0f;
    const float rowW = iconSz + 6.0f * scale + nameW + hpW + distW;
    (void)rowW;
    const float armorH = hasArmorRow ? (22.0f * scale + 6.0f * scale) : 0.0f;
    const float barH = s.nametagShowHealthBar ? 10.0f * scale : 0.0f;
    (void)armorH; (void)barH;
    ImVec2 p0(sx - cardW * 0.5f, sy - cardH);
    ImVec2 p1(sx + cardW * 0.5f, sy);

    if (s.nametagGlow) {
      const float geff = (theme.glow > 0.01f) ? theme.glow : 1.0f;
      Visual::OuterGlow(draw, p0, p1, rounding,
                        Visual::ScaleAlpha(glowBase, 0.22f * geff), 1.0f, 6.0f);
    }
    if (s.nametagBackground) {
      DrawSolidHudCard(draw, p0, p1, rounding, theme);
    }

    float y = p0.y + 3.0f * scale;

    // --- Objetos ARRIBA del encabezado: solo iconos (sin slots), centrados ---
    if (hasArmorRow) {
      const float iconY0 = y;
      const float iconY1 = iconY0 + itemSz;
      const float totalW = (float)nSlots * itemSz + (float)(nSlots > 0 ? nSlots - 1 : 0) * itemGap;
      float ix = p0.x + (cardW - totalW) * 0.5f;
      for (int k = 0; k < nArmor; ++k) {
        const int a = armorIdx[k];
        const ImVec2 i0(ix, iconY0);
        const ImVec2 i1(ix + itemSz, iconY1);
        {
          const std::string base = NtItemBase(p.armorKind[a], -1, false);
          // Cuero teñido: plantilla en grises (leather_*_tint.png, generada del
          // icono Webisso) teñida con el RGB exacto del juego: cubre los 5,7M
          // de colores crafteables sin un PNG por color. Sin tinte, el icono
          // marron original tal cual.
          const bool dyed = (p.armorColor[a] >= 0) && base.rfind("leather_", 0) == 0;
          const unsigned int tex = NtTexFor(dyed ? (base + "_tint") : base);
          if (tex) {
            ImU32 tint = C32(255, 255, 255, 255);
            if (dyed) {
              const int rgb = p.armorColor[a];
              tint = C32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255);
            }
            draw->AddImage((ImTextureID)(intptr_t)tex, i0, i1,
                           ImVec2(0, 0), ImVec2(1, 1), tint);
          } else {
            // Fallback: inicial del material (nunca deja el hueco vacio).
            char init[2] = { base.empty() ? '?' : base[0], 0 };
            if (init[0] >= 'a' && init[0] <= 'z') init[0] = (char)(init[0] - 'a' + 'A');
            const float iw = bodyFont->CalcTextSizeA(subPx, FLT_MAX, 0.0f, init).x;
            draw->AddText(bodyFont, subPx, ImVec2((i0.x + i1.x) * 0.5f - iw * 0.5f, (i0.y + i1.y) * 0.5f - subPx * 0.5f),
                          C32(235, 240, 245, 255), init);
          }
          if (showEnch && p.armorProt[a] > 0) {
            const char* rn = NtRoman(p.armorProt[a]);
            const float ew = headFont->CalcTextSizeA(enchPx, FLT_MAX, 0.0f, rn).x;
            const ImVec2 ep(i1.x - ew, i1.y - enchPx);
            HudStickerText(draw, headFont, enchPx, ImVec2(ep.x + 1.0f, ep.y + 1.0f),
                           rn, C32(0, 0, 0, 200), C32(0, 0, 0, 200), 1, 0.0f);
            HudStickerText(draw, headFont, enchPx, ep,
                           rn, C32(255, 255, 255, 255), C32(10, 4, 6, 230), 1, 0.0f);
          }
          NtCountBadge(draw, headFont, enchPx, i0, i1, p.armorCount[a], scale);
        }
        ix += itemSz + itemGap;
      }
      if (hasHeld) {
        const ImVec2 i0(ix, iconY0);
        const ImVec2 i1(ix + itemSz, iconY1);
        const std::string hbase = NtItemBase(p.heldKind, p.heldMeta, p.heldIsBlock);
        const bool hDyed = (p.heldColor >= 0) && hbase.rfind("leather_", 0) == 0;
        const unsigned int htex = NtTexFor(hDyed ? (hbase + "_tint") : hbase);
        if (htex) {
          ImU32 tint = C32(255, 255, 255, 255);
          if (hDyed) {
            const int rgb = p.heldColor;
            tint = C32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, 255);
          }
          draw->AddImage((ImTextureID)(intptr_t)htex, i0, i1,
                         ImVec2(0, 0), ImVec2(1, 1), tint);
        } else {
          const float iw = bodyFont->CalcTextSizeA(subPx, FLT_MAX, 0.0f, "S").x;
          draw->AddText(bodyFont, subPx, ImVec2((i0.x + i1.x) * 0.5f - iw * 0.5f, (i0.y + i1.y) * 0.5f - subPx * 0.5f),
                        C32(255, 235, 180, 255), "S");
        }
        if (showEnch && p.heldSharp > 0) {
          const char* rn = NtRoman(p.heldSharp > 5 ? 5 : p.heldSharp);
          const float ew = headFont->CalcTextSizeA(enchPx, FLT_MAX, 0.0f, rn).x;
          const ImVec2 ep(i1.x - ew, i1.y - enchPx);
          HudStickerText(draw, headFont, enchPx, ImVec2(ep.x + 1.0f, ep.y + 1.0f),
                         rn, C32(0, 0, 0, 200), C32(0, 0, 0, 200), 1, 0.0f);
          HudStickerText(draw, headFont, enchPx, ep,
                         rn, C32(255, 255, 255, 255), C32(10, 4, 6, 230), 1, 0.0f);
        }
        NtCountBadge(draw, headFont, enchPx, i0, i1, p.heldCount, scale);
      }
      y = iconY1 + 3.0f * scale;
    }

    // --- Encabezado ABAJO: mismo estilo que las categorias de modulos ---
    // Barra de accion a ancho completo + icono de jugador + nombre blanco en
    // fuente de encabezados, todo centrado y encerrado dentro. En modo Custom
    // la barra usa el color del picker (asi el cambio siempre se ve).
    const ImVec2 hb0(p0.x + innerPad, y);
    const ImVec2 hb1(p1.x - innerPad, y + mainH);
    {
      Visual::Theme hdrTheme = theme;
      if (s.nametagColorMode == 1) {
        float cr = (std::max)(0.0f, (std::min)(1.0f, s.nametagR / 255.0f));
        float cg = (std::max)(0.0f, (std::min)(1.0f, s.nametagG / 255.0f));
        float cb = (std::max)(0.0f, (std::min)(1.0f, s.nametagB / 255.0f));
        hdrTheme.nav = ImVec4(cr, cg, cb, 1.0f);
        hdrTheme.navB = hdrTheme.nav;
        hdrTheme.gradNav = false;
      }
      Visual::DrawActionBar(draw, hb0, hb1, hdrTheme, 0.0f, 1.0f, 5.0f * scale);
    }
    // Watermark de jugador a la DERECHA, girado a la derecha y recortado por la
    // barra: el mismo lenguaje de los encabezados de categorias y modales. Se
    // dibuja antes del contenido para que el nombre quede siempre encima.
    if (iconFont) {
      const ImVec2 wmC(hb1.x - 10.0f * scale, (hb0.y + hb1.y) * 0.5f);
      draw->PushClipRect(hb0, hb1, true);
      Visual::DrawIconGlyph(draw, iconFont, (ImWchar)0xf007,
                            ImVec2(wmC.x, wmC.y + 1.5f * scale), 32.0f * scale,
                            C32(0, 0, 0, 72), 10.0f);
      Visual::DrawIconGlyph(draw, iconFont, (ImWchar)0xf007, wmC, 32.0f * scale,
                            C32(255, 255, 255, 96), 10.0f);
      draw->PopClipRect();
    }
    const float rowY = y + (mainH - iconSz) * 0.5f;
    float ix0 = hb0.x + ((hb1.x - hb0.x) - rowW) * 0.5f;
    if (ix0 < hb0.x + 2.0f * scale) ix0 = hb0.x + 2.0f * scale;
    // Cabeza/skin REAL del jugador (textura GL de getLocationSkin): cara frontal
    // (8,8)-(16,16) de la skin 64x64 + capa del sombrero (40,8)-(48,16) encima.
    // Si no resolvio (skinTex 0), icono importado player.png; si tampoco esta,
    // glifo FA. Nunca se dibuja a mano.
    if (p.skinTex != 0) {
      const ImTextureID skinId = (ImTextureID)(intptr_t)p.skinTex;
      draw->AddImageRounded(skinId,
                            ImVec2(ix0, rowY), ImVec2(ix0 + iconSz, rowY + iconSz),
                            ImVec2(8.0f / 64.0f, 8.0f / 64.0f), ImVec2(16.0f / 64.0f, 16.0f / 64.0f),
                            C32(255, 255, 255, 255), 4.0f * scale);
      draw->AddImageRounded(skinId,
                            ImVec2(ix0, rowY), ImVec2(ix0 + iconSz, rowY + iconSz),
                            ImVec2(40.0f / 64.0f, 8.0f / 64.0f), ImVec2(48.0f / 64.0f, 16.0f / 64.0f),
                            C32(255, 255, 255, 255), 4.0f * scale);
      draw->AddRect(ImVec2(ix0, rowY), ImVec2(ix0 + iconSz, rowY + iconSz),
                    C32(255, 255, 255, 30), 4.0f * scale);
    } else if (playerTex) {
      draw->AddImageRounded((ImTextureID)(intptr_t)playerTex,
                            ImVec2(ix0, rowY), ImVec2(ix0 + iconSz, rowY + iconSz),
                            ImVec2(0, 0), ImVec2(1, 1), C32(255, 255, 255, 255),
                            4.0f * scale);
      draw->AddRect(ImVec2(ix0, rowY), ImVec2(ix0 + iconSz, rowY + iconSz),
                    C32(255, 255, 255, 30), 4.0f * scale);
    } else if (iconFont) {
      Visual::DrawIconGlyph(draw, iconFont, (ImWchar)0xf007,
                            ImVec2(ix0 + iconSz * 0.5f, rowY + iconSz * 0.5f),
                            iconSz, C32(235, 240, 245, 255), 0.0f);
    } else {
      // Cabeza vectorial de respaldo (solo si no hay skin, PNG ni FA): base de
      // piel + pelo + ojos, con el mismo redondeo y borde que las texturas.
      const ImVec2 f0(ix0, rowY), f1(ix0 + iconSz, rowY + iconSz);
      draw->AddRectFilled(f0, f1, C32(201, 166, 132, 255), 4.0f * scale);
      draw->AddRectFilled(ImVec2(f0.x, f0.y), ImVec2(f1.x, f0.y + iconSz * 0.32f),
                          C32(62, 38, 22, 255), 4.0f * scale);
      const float ew2 = iconSz * 0.16f;
      draw->AddRectFilled(ImVec2(f0.x + iconSz * 0.20f, f0.y + iconSz * 0.45f),
                          ImVec2(f0.x + iconSz * 0.20f + ew2, f0.y + iconSz * 0.45f + ew2),
                          C32(255, 255, 255, 255), 1.0f);
      draw->AddRectFilled(ImVec2(f0.x + iconSz * 0.64f, f0.y + iconSz * 0.45f),
                          ImVec2(f0.x + iconSz * 0.64f + ew2, f0.y + iconSz * 0.45f + ew2),
                          C32(255, 255, 255, 255), 1.0f);
      draw->AddRect(f0, f1, C32(255, 255, 255, 30), 4.0f * scale);
    }
    const float nameX = ix0 + iconSz + 6.0f * scale;
    const float nameH = headFont->CalcTextSizeA(headPx, FLT_MAX, 0.0f, "A").y;
    const float nameY = y + (mainH - nameH) * 0.5f - 1.0f * scale;
    if (textShadow) {
      HudStickerText(draw, headFont, headPx, ImVec2(nameX, nameY), pname.c_str(),
                     nameCol, C32(10, 4, 6, 230), 1, 0.5f);
    } else {
      draw->AddText(headFont, headPx, ImVec2(nameX, nameY), nameCol, pname.c_str());
    }
    float ax = nameX + nameW;
    if (hpBuf[0]) {
      draw->AddText(monoFont, subPx, ImVec2(ax, nameY + (nameH - subPx) * 0.5f),
                    C32(255, 255, 255, 245), hpBuf);
      ax += hpW;
    }
    if (distBuf[0]) {
      draw->AddText(bodyFont, subPx, ImVec2(ax + 4.0f * scale, nameY + (nameH - subPx) * 0.5f),
                    C32(160, 167, 178, 255), distBuf);
    }

    // --- Barra de vida segmentada (la de las notificaciones normales) ---
    if (s.nametagShowHealthBar) {
      const float segH = 6.5f * scale;
      const float segY = y + mainH + 1.0f * scale;
      const float barX0 = p0.x + 12.0f * scale;
      float barW = (p1.x - p0.x) - 24.0f * scale;
      if (barW < 8.0f) barW = 8.0f;
      const float fracC = (std::max)(0.0f, (std::min)(1.0f, shownHp));
      const ImU32 lifeCol = HudLifeColor(fracC, 255);
      const int segs = 13;
      const float gap = 3.0f * scale;
      const float segW = (barW - gap * (float)(segs - 1)) / (float)segs;
      if (segW < 1.5f) {
        // Placa muy estrecha (nombre corto + escala minima): barra continua sin
        // segmentos para no invertir rects (eso pintaba artefactos).
        draw->AddRectFilled(ImVec2(barX0, segY), ImVec2(barX0 + barW, segY + segH),
                            C32(255, 255, 255, 20), 2.5f * scale);
        if (fracC > 0.01f) {
          draw->AddRectFilled(ImVec2(barX0, segY), ImVec2(barX0 + barW * fracC, segY + segH),
                              lifeCol, 2.5f * scale);
        }
      } else {
        const float filled = fracC * (float)segs;
        if (theme.glow > 0.01f && filled > 1.0f) {
          float litW = segW * filled + gap * (filled - 1.0f);
          if (litW < 0.0f) litW = 0.0f;
          if (litW > 4.0f) {
            Visual::OuterGlow(draw, ImVec2(barX0, segY), ImVec2(barX0 + litW, segY + segH), 3.0f,
                              Visual::ScaleAlpha(lifeCol, 0.20f * theme.glow), 1.0f, 4.0f);
          }
        }
        for (int sgI = 0; sgI < segs; ++sgI) {
          const float x0 = barX0 + (float)sgI * (segW + gap);
          const ImVec2 s0(x0, segY), s1(x0 + segW, segY + segH);
          draw->AddRectFilled(s0, s1, C32(255, 255, 255, 20), 2.5f * scale);
          const float f = (std::max)(0.0f, (std::min)(1.0f, filled - (float)sgI));
          if (f <= 0.02f) continue;
          float fw = segW * f;
          if (fw < 0.0f) fw = 0.0f;
          const ImVec2 f1(x0 + fw, s1.y);
          if (f1.x > s0.x + 0.5f) draw->AddRectFilled(s0, f1, lifeCol, 2.5f * scale);
          if (f1.x - 1.5f > x0 + 1.0f) {
            draw->AddLine(ImVec2(x0 + 1.0f, segY + 1.0f), ImVec2(f1.x - 1.5f, segY + 1.0f),
                          C32(255, 255, 255, 70), 1.0f);
          }
        }
      }
    }
  }
  // Limpia la salud suavizada de jugadores que ya no estan (mapa acotado).
  if (s_hpShown.size() > (seen.size() + 8)) {
    for (auto it = s_hpShown.begin(); it != s_hpShown.end();) {
      bool keep = false;
      for (const std::string& n : seen) {
        if (n == it->first) { keep = true; break; }
      }
      if (!keep) it = s_hpShown.erase(it);
      else ++it;
    }
    if (s_hpShown.size() > 128) s_hpShown.clear();
  }
  ScaleAlphaFrom(draw, v0, fade);
}

void Draw(const Settings& s) {
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  if (!draw) return;

  ImVec2 display = ImGui::GetIO().DisplaySize;
  if (display.x <= 0 || display.y <= 0) return;

  float dt = ImGui::GetIO().DeltaTime;
  float t = (float)ImGui::GetTime();
  // El HUD se dibuja SIEMPRE (con el menu cerrado tambien), asi que es el lugar
  // natural para mantener sincronizado el audio: PlaySound con SND_ASYNC
  // necesita el estado actual aunque el menu no se haya abierto todavia.
  Sound::SetEnabled(s.uiSounds);
  Sound::SetVolume(s.uiSoundVolume);
  const Visual::Theme theme = Visual::FromSettings(s);
  const ImU32 accent = Visual::Accent(theme);

  ImFont* bodyFont = Render::BodyFont();
  ImFont* boldFont = Render::BoldFont();
  ImFont* smallFont = Render::SmallFont();
  ImFont* monoFont = Render::MonoFont();
  ImFont* monoBoldFont = Render::MonoBoldFont();
  ImFont* titleFont = Render::TitleFont();
  // Fuente de iconos FA (navbar): las notificaciones la usan para su encabezado,
  // con el mismo giro a la derecha que el resto del diseno nuevo. Si falta
  // fa-solid-900.ttf, cae a los glifos vectoriales.
  ImFont* iconFont = Render::IconFont();
  // Fuente de cabeceras (Changa One italic): el titulo del encabezado de la
  // notificacion, igual que los encabezados de las listas y los modales.
  ImFont* headFont = Render::HeadFont() ? Render::HeadFont()
                    : (Render::LogoFont() ? Render::LogoFont() : boldFont);

  // -------------------------------------------------------------------------
  // -------------------------------------------------------------------------
  // 0) RETICLE / TACTICAL CROSSHAIR (dibujado en el centro con menú abierto)
  // -------------------------------------------------------------------------
  if (s.menuOpen) {
    ImVec2 center(display.x * 0.5f, display.y * 0.5f);
    ImU32 retCol = C32(223, 253, 245, 110);
    float arm = 7.0f;
    float gap = 3.5f;
    draw->AddLine(ImVec2(center.x, center.y - gap - arm), ImVec2(center.x, center.y - gap), retCol, 1.4f);
    draw->AddLine(ImVec2(center.x, center.y + gap), ImVec2(center.x, center.y + gap + arm), retCol, 1.4f);
    draw->AddLine(ImVec2(center.x - gap - arm, center.y), ImVec2(center.x - gap, center.y), retCol, 1.4f);
    draw->AddLine(ImVec2(center.x + gap, center.y), ImVec2(center.x + gap + arm, center.y), retCol, 1.4f);
    draw->AddCircleFilled(center, 1.4f, retCol);
  }

  ImFont* logoFont = Render::LogoFont();   // (disponible para futuros usos)
  (void)logoFont;

  // -------------------------------------------------------------------------
  // 0b) DIAGNOSTICO LEFTCLICKER (activable en su panel: "Diagnostico (HUD)")
  // Muestra que puerta corta el tick del modulo y si el hilo de modulos vive.
  // -------------------------------------------------------------------------
  if (s.autoclickerEnabled && s.leftClickerDebug) {
    static const char* kGates[] = { T("paso"), T("modulo OFF"), T("menu abierto"), T("sin foco"),
      T("GUI/inventario"), T("solo armas"), T("no clickear subiendo"), T("clic derecho (pausa)"),
      T("boton fisico NO pulsado"), T("minando (hold)"), T("espera 1er golpe"), "hit later",
      "hit select (cancel)", T("cadencia Tick (50ms)"), T("AutoClickerV2 activo") };
    const Modules::Combat::LeftClickerDebug db = Modules::Combat::LeftClicker::GetDebug();
    ImFont* dbgFont = monoFont ? monoFont : smallFont;
    if (dbgFont) {
      const float px = 12.0f, py = 64.0f, lh = 14.0f;
      const float w = 312.0f;
      const int rows = 8;
      draw->AddRectFilled(ImVec2(px - 8.0f, py - 9.0f), ImVec2(px + w, py + lh * rows + 9.0f),
                          C32(6, 8, 12, 185), 5.0f);
      draw->AddRect(ImVec2(px - 8.0f, py - 9.0f), ImVec2(px + w, py + lh * rows + 9.0f),
                    C32(255, 255, 255, 26), 5.0f);
      char b[192];
      const ImU32 colTxt = C32(235, 240, 245, 255);
      const ImU32 colDim = C32(150, 157, 168, 255);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, py), accent, T("LEFTCLICKER DIAGNOSTICO"));
      float y = py + lh;
      snprintf(b, sizeof(b), T("foco=%d  menu=%d  gui=%d"),
               db.focused ? 1 : 0, db.menuOpen ? 1 : 0, db.inGui ? 1 : 0);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, y), colTxt, b); y += lh;
      snprintf(b, sizeof(b), T("raton fisico=%d visto=%d  rder=%d"),
               db.physLeft ? 1 : 0, db.physSeen ? 1 : 0, db.rDown ? 1 : 0);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, y), colTxt, b); y += lh;
      snprintf(b, sizeof(b), T("armas=%d mine=%d subiendo=%d"),
               db.weaponOk ? 1 : 0, db.hittingBlock ? 1 : 0, db.noRising ? 1 : 0);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, y), colTxt, b); y += lh;
      snprintf(b, sizeof(b), T("objetivo=%d mira=%d hurt=%d"),
               db.hasTarget ? 1 : 0, db.lookingEntity ? 1 : 0, db.hurt);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, y), colTxt, b); y += lh;
      snprintf(b, sizeof(b), "puerta: %s",
               kGates[(db.blockedGate >= 0 && db.blockedGate < 15) ? db.blockedGate : 0]);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, y),
                    db.blockedGate > 0 ? C32(255, 170, 90, 255)
                                       : C32(120, 235, 160, 255), b);
      y += lh;
      snprintf(b, sizeof(b), T("estado=%d clics=%llu hace %llums"), db.state, db.clicks,
               (db.clicks && db.lastClickAtMs) ? (db.nowMs - db.lastClickAtMs) : 0ull);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, y), colTxt, b); y += lh;
      snprintf(b, sizeof(b), T("hilo vivo: actualizado hace %llums"),
               db.nowMs > db.lastUpdateMs ? db.nowMs - db.lastUpdateMs : 0ull);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, y), colDim, b); y += lh;
      static const char* kStyles[] = { "Raven", "Butterfly", "SKid", "Drag" };
      snprintf(b, sizeof(b), "estilo=%s ev=%d cps=%.0f-%.0f",
               (db.style >= 0 && db.style < 4) ? kStyles[db.style] : "?",
               db.clickEvent, db.minCps, db.maxCps);
      draw->AddText(dbgFont, 11.0f, ImVec2(px, y), colDim, b);
    }
  }

  // -------------------------------------------------------------------------
  // 0b) OVERLAY DE COMBATE (wireframe Draw Advantage de Hitboxes + BackTrack)
  // -------------------------------------------------------------------------
  // Caja 3D proyectada con la camara matematica (Visual::ProjectToScreen): se
  // dibuja detras del resto del HUD para que lea como parte del mundo. Se
  // recorren TODAS las cajas vivas (anillo): BackTrack publica la caja real del
  // servidor mas su estela de fantasmas y Hitboxes la suya, sin pisarse.
  {
    Modules::Combat::AdvantageBox boxes[Modules::Combat::kMaxAdvantageBoxes];
    const int nBoxes = Modules::Combat::GetAdvantageBoxes(boxes,
                                                          Modules::Combat::kMaxAdvantageBoxes);
    Visual::Camera cam;
    if (nBoxes > 0 && Visual::ReadCamera(cam)) {
      for (int bi = 0; bi < nBoxes; ++bi) {
        const Modules::Combat::AdvantageBox& box = boxes[bi];
      {
        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        int ok = 0;
        for (int cxi = -1; cxi <= 1; cxi += 2) {
          for (int czi = -1; czi <= 1; czi += 2) {
            for (int cyi = 0; cyi <= 1; ++cyi) {
              float sx = 0.0f, sy = 0.0f;
              if (Visual::ProjectToScreen(cam, box.x + (double)cxi * box.halfW,
                                          box.y + (double)cyi * box.height,
                                          box.z + (double)czi * box.halfW, sx, sy)) {
                ++ok;
                if (sx < minX) minX = sx;
                if (sy < minY) minY = sy;
                if (sx > maxX) maxX = sx;
                if (sy > maxY) maxY = sy;
              }
            }
          }
        }
        if (ok >= 4 && maxX > minX && maxY > minY &&
            maxX >= 0.0f && maxY >= 0.0f && minX <= display.x && minY <= display.y) {
          const ULONGLONG nowMs = GetTickCount64();
          const float remain = (box.untilMs > nowMs)
              ? (float)(box.untilMs - nowMs) / (float)box.totalMs : 0.0f;
          const float fade = (std::max)(0.0f, (std::min)(1.0f, remain));
          const int a = (int)(230.0f * fade);
          // Paleta estilo Grave: verde/rojo/azul/amarillo/blanco + halo tenue.
          int cr = 70, cg = 255, cb = 130;
          switch (box.colorIdx) {
          case 1: cr = 255; cg = 70; cb = 70; break;
          case 2: cr = 80; cg = 170; cb = 255; break;
          case 3: cr = 255; cg = 220; cb = 80; break;
          case 4: cr = 255; cg = 255; cb = 255; break;
          default: break;
          }
          // Filled (Hitboxes > Filled): velo translucido dentro de la caja.
          if (box.filled) {
            draw->AddRectFilled(ImVec2(minX, minY), ImVec2(maxX, maxY),
                                C32(cr, cg, cb, (int)(a * 0.18f)));
          }
          draw->AddRect(ImVec2(minX - 3.0f, minY - 3.0f), ImVec2(maxX + 3.0f, maxY + 3.0f),
                        C32(cr, cg, cb, (int)(a * 0.25f)), 0.0f, 0, 4.5f);
          draw->AddRect(ImVec2(minX, minY), ImVec2(maxX, maxY),
                        C32(cr, cg, cb, a), 0.0f, 0, 1.8f);
        }
      }
      }
    }
  }

  // Arrastre del HUD (modo MOVER HUD del navbar): con el menu abierto y la
  // opcion activa, cada placa se puede mover con el raton; la posicion vive
  // en Settings y persiste en cloudclient.cfg via el autoguardado.
  const bool hudDragOn = s.menuOpen && s.hudMovable;
  // Referencia MUTABLE a Settings: el drag escribe las posiciones aqui (la
  // copia `s` del Draw es const) y el autoguardado persiste los cambios.
  Settings& hudCfg = Client::Get().settings;
  i18n::Lang() =
      (hudCfg.uiLanguage == 1) ? i18n::Language::Spanish : i18n::Language::English;
  auto hudDrag = [&](const ImVec2& r0, const ImVec2& r1, float* px, float* py) {
    if (!hudDragOn || !px || !py) return;
    ImGuiIO& io = ImGui::GetIO();
    // TODO el drag por RAW INPUT, independiente del pipeline de raton de
    // ImGui (bordes de click, WantCaptureMouse, ventanas, cursor oculto...):
    //   - boton: GetAsyncKeyState(VK_LBUTTON)
    //   - cursor: GetCursorPos -> cliente de la ventana activa, escalado al
    //     DisplaySize logico de ImGui.
    // Con el menu abierto el click nunca llega al juego (WndProc lo bloquea),
    // asi que leer el boton crudo no dispara ninguna accion.
    const bool lDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    auto rawMouse = [&]() -> ImVec2 {
      POINT sp;
      if (!GetCursorPos(&sp)) return io.MousePos;
      HWND fw = GetForegroundWindow();
      if (!fw || !ScreenToClient(fw, &sp)) return io.MousePos;
      RECT cr;
      if (!GetClientRect(fw, &cr) || cr.right <= 0 || cr.bottom <= 0) return io.MousePos;
      const float sx = io.DisplaySize.x / (float)cr.right;
      const float sy = io.DisplaySize.y / (float)cr.bottom;
      return ImVec2((float)sp.x * sx, (float)sp.y * sy);
    };
    const ImVec2 mp = rawMouse();
    static float* s_dragX = nullptr;
    static ImVec2 s_grab(0.0f, 0.0f);
    const float w = r1.x - r0.x, h = r1.y - r0.y;
    const bool hov = mp.x >= r0.x && mp.y >= r0.y && mp.x <= r1.x && mp.y <= r1.y;
    if (!s_dragX && lDown && hov) {
      s_dragX = px;
      s_grab = ImVec2(mp.x - r0.x, mp.y - r0.y);
    }
    if (s_dragX == px) {
      if (lDown) {
        *px = (std::max)(4.0f, (std::min)(io.DisplaySize.x - w - 4.0f, mp.x - s_grab.x));
        *py = (std::max)(4.0f, (std::min)(io.DisplaySize.y - h - 4.0f, mp.y - s_grab.y));
      } else {
        s_dragX = nullptr;
      }
    }
  };

  // -------------------------------------------------------------------------
  // 1) WATERMARK ("Cloud | Client / Injection [1.0.0]" en tarjeta de vidrio)
  // -------------------------------------------------------------------------
  static float s_hudCardW = 168.0f;
  const float boxH = 44.0f;
  const float cardRounding = 10.0f;
  // Posicion persistente del watermark (la tarjeta info cuelga de el).
  ImVec2 pos(s.hudWatermarkX, s.hudWatermarkY);

  const float wmA = s.reduceMotion ? (s.hudWatermark ? 1.0f : 0.0f)
                                   : EaseHud("hud_wm", s.hudWatermark, dt);
  {
    const int wmV0 = draw->VtxBuffer.Size;
    if (wmA > 0.001f) {
      // REDISEÑO = ENCABEZADO DE LISTAS: shell solida + barra de ACCION del tema
      // insetada (el boton del navbar), titulo CLOUD CLIENT en la fuente de los
      // encabezados con outline + version, y la nube vectorial de la
      // marca de watermark: grande, girada 10 grados a la derecha y RECORTADA.
      // Marca del watermark: siempre el CLOUD CLIENT de la casa (el nombre real de la
      // cuenta y el avatar eran ajustes de la vista PERFIL, retirada el 2026-09-21).
      const char* brandTxt = "CLOUD CLIENT";
      const char* ver = Stats::kVersion;
      ImFont* fBrand = headFont ? headFont : (titleFont ? titleFont : boldFont);
      ImFont* fVer = boldFont ? boldFont : (bodyFont ? bodyFont : ImGui::GetFont());

      const float brandPx = 15.0f, verPx = 10.5f, wmZone = 56.0f;
      const float brandW = HudTrackedWidth(fBrand, brandPx, brandTxt, 0.5f);
      const float brandH = fBrand->CalcTextSizeA(brandPx, FLT_MAX, 0.0f, "A").y;
      char verBuf[24];
      snprintf(verBuf, sizeof(verBuf), "\xE2\x80\xA2 %s", ver);
      ImVec2 szVer = fVer->CalcTextSizeA(verPx, FLT_MAX, 0.0f, verBuf);

      const float inset = 4.0f, padL = 10.0f;
      const float contentW = inset + padL + brandW + 6.0f + szVer.x + 10.0f + wmZone + inset;
      s_hudCardW = (std::max)(166.0f, contentW);
      const float boxW = s_hudCardW;
      ImVec2 pMin = pos;
      ImVec2 pMax(pos.x + boxW, pos.y + boxH);

      // Arrastre (modo MOVER HUD): el rect cubre el watermark + la info.
      hudDrag(pMin, ImVec2(pMax.x, pMax.y + 8.0f + 56.0f), &hudCfg.hudWatermarkX, &hudCfg.hudWatermarkY);

      // Shell solida del lenguaje nuevo (nada de vidrio).
      DrawSolidHudCard(draw, pMin, pMax, cardRounding, theme);

      // Barra de ACCION insetada = el boton rojo de los encabezados (navbar).
      const ImVec2 b0(pMin.x + inset, pMin.y + inset), b1(pMax.x - inset, pMax.y - inset);
      Visual::DrawActionBar(draw, b0, b1, theme, 0.0f, 1.0f, 7.0f);

      // Titulo centrado en el area libre a la izquierda del watermark.
      const float titleX0 = b0.x + padL;
      const float titleMaxX = b1.x - wmZone - 6.0f;
      const float comboW = brandW + 6.0f + szVer.x;
      float titleX = titleX0 + ((titleMaxX - titleX0) - comboW) * 0.5f;
      if (titleX < titleX0) titleX = titleX0;
      const float midY = (b0.y + b1.y) * 0.5f;
      HudStickerText(draw, fBrand, brandPx, ImVec2(titleX, midY - brandH * 0.5f - 0.5f), brandTxt,
                     Visual::OnNav(IM_COL32(255, 255, 255, 255)), C32(10, 4, 6, 230), 1, 0.5f);
      draw->AddText(fVer, verPx, ImVec2(titleX + brandW + 6.0f, midY - szVer.y * 0.5f - 0.5f),
                    Visual::OnNav(IM_COL32(255, 255, 255, 215)), verBuf);

      // Watermark de la cabecera: el icono de la marca (la nube vectorial)
      // girado 10 grados y RECORTADO por la barra, con una aureola
      // BRILLANTE del color de ACCION del tema por debajo. Antes era la estrella
      // del atlas.
      {
        const ImVec4 nav = theme.nav;
        const ImU32 glow = C32((int)(nav.x * 255.0f + 0.5f), (int)(nav.y * 255.0f + 0.5f),
                                    (int)(nav.z * 255.0f + 0.5f), 120);
        draw->PushClipRect(b0, b1, true);
        // 38 px de LADO: las nubes llenan el cuadro con su propia proporcion y
        // quedan recortadas por la barra como el watermark de la marca.
        Visual::DrawCloudIcon(draw, ImVec2(b1.x - 29.0f, midY + 0.5f), 38.0f,
                              Visual::OnNav(IM_COL32(255, 255, 255, 165)), 10.0f, glow);
        draw->PopClipRect();
      }

      // Fundido del bloque completo
      ScaleAlphaFrom(draw, wmV0, wmA);
    }
  }

  // -------------------------------------------------------------------------
  // 1b) CLOUD REWIND: placa REC (solo grabando). Cuelga del watermark.
  // -------------------------------------------------------------------------
  {
    const float recA = s.reduceMotion ? ((s.rewindIndicator && Rewind::IsRecording()) ? 1.0f : 0.0f)
                                      : EaseHud("rewind_rec", s.rewindIndicator && Rewind::IsRecording(), dt);
    const int recV0 = draw->VtxBuffer.Size;
    if (recA > 0.001f) {
      const ImVec2 rp0(pos.x, pos.y + boxH + 8.0f + 56.0f + 8.0f);
      const ImVec2 rp1(rp0.x + 168.0f, rp0.y + 40.0f);
      DrawSolidHudCard(draw, rp0, rp1, 10.0f, theme);
      // Punto rojo pulsante consistente con el modal + texto REC en bold
      // blanco + tiempo en mono tenue.
      const float pulse = 0.5f + 0.5f * sinf(t * 5.0f);
      draw->AddCircleFilled(ImVec2(rp0.x + 20.0f, (rp0.y + rp1.y) * 0.5f), 7.0f,
                            C32(255, 40, 50, (int)(150.0f + 80.0f * pulse)));
      ImFont* fRec = boldFont ? boldFont : bodyFont;
      ImFont* fTm = monoFont ? monoFont : bodyFont;
      if (fRec) {
        draw->AddText(fRec, 13.0f, ImVec2(rp0.x + 34.0f, rp0.y + 5.0f),
                      C32(255, 255, 255, 245), "REC");
      }
      if (fTm) {
        const int se = (int)Rewind::RecElapsed();
        char tb[16];
        snprintf(tb, sizeof(tb), "%02d:%02d", se / 60, se % 60);
        draw->AddText(fTm, 11.0f, ImVec2(rp0.x + 34.0f, rp0.y + 21.0f),
                      C32(255, 90, 100, (int)(200 + 55 * pulse)), tb);
      }
      ScaleAlphaFrom(draw, recV0, recA);
    }
  }

  // -------------------------------------------------------------------------
  // 2) INFO HUD (FPS y PING en tarjeta de vidrio a juego)
  // -------------------------------------------------------------------------
  {
    const float infA = s.reduceMotion ? (s.hudInfo ? 1.0f : 0.0f)
                                      : EaseHud("hud_info", s.hudInfo, dt);
    const int infV0 = draw->VtxBuffer.Size;
    if (infA > 0.001f) {
      // Posicionamiento dinámico: si el watermark está activo, se ubica a 8px
      // debajo; si se desactiva, se desliza suavemente hacia la parte superior.
      float card2Y = pos.y + (boxH + 8.0f) * wmA;
      ImVec2 infoPos(pos.x, card2Y);
      float boxW = s_hudCardW;
      float infoH = 56.0f;
      ImVec2 pMin = infoPos;
      ImVec2 pMax(infoPos.x + boxW, infoPos.y + infoH);

      // Placa SOLIDA a juego con el watermark (nada de vidrio).
      DrawSolidHudCard(draw, pMin, pMax, cardRounding, theme);

      // Valores REALES de Stats (antes eran numeros inventados: el FPS se
      // sustituia por 240+rand() en cuanto bajaba de 20 y el ping era 36+rand()).
      // Solo se suaviza la transicion de los digitos.
      static float s_fpsVal = 0.0f;
      static float s_pingVal = -1.0f;
      const float valLerp = (std::min)(1.0f, dt * 9.0f);
      if (Stats::Fps() > 0.0f) {
        if (s_fpsVal <= 0.0f) s_fpsVal = Stats::Fps();
        else s_fpsVal += (Stats::Fps() - s_fpsVal) * valLerp;
      }
      const float pingNow = (float)Stats::Ping();
      if (pingNow >= 0.0f) {
        if (s_pingVal < 0.0f) s_pingVal = pingNow;
        else s_pingVal += (pingNow - s_pingVal) * valLerp;
      }

      char bufFps[32], bufPing[32];
      if (s_fpsVal > 0.0f) snprintf(bufFps, sizeof(bufFps), "%d", (int)(s_fpsVal + 0.5f));
      else snprintf(bufFps, sizeof(bufFps), "-");
      if (s_pingVal >= 0.0f) snprintf(bufPing, sizeof(bufPing), "%dms", (int)(s_pingVal + 0.5f));
      else snprintf(bufPing, sizeof(bufPing), "-");

      ImFont* fStatLabel = boldFont ? boldFont : (bodyFont ? bodyFont : ImGui::GetFont());
      ImFont* fStatVal = boldFont ? boldFont : (bodyFont ? bodyFont : ImGui::GetFont());

      const float padX = 12.0f;
      const float rowIconPx = 13.0f;           // glifo FA de cada fila
      const float labelX = padX + rowIconPx + 8.0f;
      // Columna de valores alineada con la marca del texto de la tarjeta superior.
      const float colValX = 58.0f;
      const float rowIconRot = 10.0f;          // mismo giro que todo el diseno

      // Fila 1: FPS (GAUGE_HIGH) — glifo FA real del atlas, en acento.
      float row1Y = infoPos.y + 10.0f;
      if (iconFont) {
        Visual::DrawIconGlyph(draw, iconFont, (ImWchar)0xf625,
                              ImVec2(infoPos.x + padX + rowIconPx * 0.5f, row1Y + 8.0f),
                              rowIconPx, accent, rowIconRot);
      }
      draw->AddText(fStatLabel, 11.0f, ImVec2(infoPos.x + labelX, row1Y + 1.0f), C32(150, 157, 168, 255), "FPS");
      draw->AddText(fStatVal, 13.5f, ImVec2(infoPos.x + colValX, row1Y - 0.5f), C32(245, 248, 250, 255), bufFps);

      // Fila 2: PING (WIFI) — mismo tratamiento.
      float row2Y = infoPos.y + 31.0f;
      if (iconFont) {
        Visual::DrawIconGlyph(draw, iconFont, (ImWchar)0xf1eb,
                              ImVec2(infoPos.x + padX + rowIconPx * 0.5f, row2Y + 8.0f),
                              rowIconPx, accent, rowIconRot);
      }
      draw->AddText(fStatLabel, 11.0f, ImVec2(infoPos.x + labelX, row2Y + 1.0f), C32(150, 157, 168, 255), "PING");
      draw->AddText(fStatVal, 13.5f, ImVec2(infoPos.x + colValX, row2Y - 0.5f), C32(245, 248, 250, 255), bufPing);

      // Fundido del bloque completo
      ScaleAlphaFrom(draw, infV0, infA);
    }
  }

  // -------------------------------------------------------------------------
  // 3) ARRAYLIST (modulos activos) — REDISENADO al lenguaje nuevo (2026-09-19)
  //    Fuera el vidrio: placa solida 8,8,8 (opacidad configurable) + filo
  //    cenital + outline 58,60,66 + barra de acento en el canto EXTERIOR +
  //    icono FA de la categoria. Todo configurable desde Ajustes > Arraylist
  //    (escala, orden, alineacion, alto, separacion, estilo, contador...).
  // -------------------------------------------------------------------------
  {
    // Aparicion escalonada: cada pastilla entra con fundido y deslizamiento
    // propio al activarse, y se disuelve al desactivarse (nada de pops secos).
    const float alSect = s.reduceMotion ? (s.hudArrayList ? 1.0f : 0.0f)
                                        : EaseHud("hud_al", s.hudArrayList, dt);
    static std::unordered_map<std::string, float> s_alAnim;
    // La lista de modulos sale de ModList (Util/ModuleList.h), la MISMA tabla
    // que usa el ClickGUI: antes habia una copia a mano con 22 modulos y los
    // que faltaban (LeftClicker, AimAssist, AutoBlock, Scaffold, Blink, Timer,
    // BedBreaker, NoSlow...) se activaban sin aparecer aqui. Cada fila lleva
    // tambien su categoria (0 Combate · 1 Movimiento · 2 Player · 3 Render ·
    // 4 Mundo · 5 Misc), la misma que el icono y su color.
    // Glifo y color por categoria (los mismos del ClickGUI y del buscador).
    // El color va como LOCAL, no como `static const`: C32 depende del modo de
    // apariencia, y una constante de fichero se congelaria en oscuro.
    static const ImWchar kAlCatFa[6] = { (ImWchar)0xf54c, (ImWchar)0xf70c, (ImWchar)0xf007,
                                         (ImWchar)0xf06e, (ImWchar)0xf0ac, (ImWchar)0xf466 };
    const ImU32 kAlCatCol[6] = {
      C32(255, 107, 107, 255),   // Combate
      C32(51, 217, 178, 255),    // Movimiento
      C32(255, 177, 66, 255),    // Player
      C32(165, 94, 234, 255),    // Render
      C32(52, 152, 219, 255),    // Mundo
      C32(113, 128, 147, 255)    // Misc
    };

    // --- Metricas del arraylist (escala + alto + separacion configurables) ----
    const float alScale = (std::max)(0.70f, (std::min)(1.60f, s.alScale));
    const float alRowH = (std::max)(14.0f, (std::min)(34.0f, s.alRowH)) * alScale;
    const float alGap = (std::max)(0.0f, (std::min)(10.0f, s.alGap)) * alScale;
    const float alTxtPx = 11.5f * alScale;
    const float alIconPx = 12.5f * alScale;
    const float alPadL = (s.alIcon && iconFont ? 23.0f : 10.0f) * alScale;
    const float alPadR = 11.0f * alScale;
    const float alBarW = s.alAccentBar ? 3.0f * alScale : 0.0f;
    const float alMinW = (std::max)(70.0f, (std::min)(200.0f, s.alMinW)) * alScale;
    const float alRound = 6.0f * alScale;
    const int   alOrder = (std::max)(0, (std::min)(3, s.alOrder));
    const int   alAlign = (std::max)(0, (std::min)(2, s.alAlign));
    const int   alOpacity = (int)((std::max)(0.0f, (std::min)(1.0f, s.alOpacity)) * 214.0f + 0.5f);
    ImFont* fTxt = boldFont ? boldFont : (bodyFont ? bodyFont : ImGui::GetFont());

    // 1) Recolectar los activos (animacion propia) + su ancho ya con paddings.
    //    Un modulo se dibuja si esta ACTIVO y no se ha ocultado desde su
    //    subconfiguracion (T("Mostrar en el ArrayList").
    struct AlItem {
      const char* name;
      std::string status;
      float nameW;
      float statusW;
      float w;
      float a;
      int cat;
      int def;
    };
    std::vector<AlItem> alItems;
    alItems.reserve((size_t)ModList::Count());
    const float alStatusPx = alTxtPx * 0.86f;
    int alDef = 0;
    for (const ModList::Mod& md : ModList::kItems) {
      const int def = alDef++;
      const bool on = s.*(md.pEnabled) && !ModList::IsHiddenInArrayList(s, md.id);
      float& v = s_alAnim[md.id];
      const float want = (on && alSect > 0.001f) ? 1.0f : 0.0f;
      if (s.reduceMotion) {
        v = want;
      } else {
        const float sp = (want > v) ? dt * 8.0f : dt * 11.0f;
        v += (std::max)(-sp, (std::min)(sp, want - v));
      }
      if (v < 0.0f) v = 0.0f;
      if (v > 1.0f) v = 1.0f;
      if (v > 0.01f) {
        // Nombre del modulo traducido en el punto de consumo: los nombres de
        // ModuleList.h son la forma espanola y el idioma se aplica cada frame.
        const char* alName = T(md.name);
        const float tw = fTxt->CalcTextSizeA(alTxtPx, FLT_MAX, 0.0f, alName).x;
        std::string status;
        if (s.hudAlDetails) status = SlinkyModuleStatus(md.id);
        const float sw = status.empty()
            ? 0.0f
            : 7.0f * alScale + fTxt->CalcTextSizeA(alStatusPx, FLT_MAX, 0.0f, status.c_str()).x;
        alItems.push_back({ alName, status, tw, sw,
                            (std::max)(alMinW, tw + sw + alPadL + alPadR + alBarW),
                            v, md.cat, def });
      }
    }

    // 2) Orden: anchura (silueta clasica) · alfabetico · definicion · categoria.
    std::stable_sort(alItems.begin(), alItems.end(),
                     [alOrder](const AlItem& a, const AlItem& b) {
                       if (alOrder == 0) { if (a.w != b.w) return a.w > b.w; }
                       else if (alOrder == 1) { const int c = strcmp(a.name, b.name); if (c) return c < 0; }
                       else if (alOrder == 2) { if (a.def != b.def) return a.def < b.def; }
                       else { if (a.cat != b.cat) return a.cat < b.cat; if (a.w != b.w) return a.w > b.w; }
                       return false;   // stable_sort: conserva el orden de definicion
                     });

    // 3) Ancho uniforme si la alineacion es JUSTIFICADA (todas las placas
    //    iguales, como una columna) + ancho de la cabecera del contador.
    const bool alUniform = (alAlign == 2);
    float alMaxW = 0.0f;
    for (const AlItem& it : alItems) alMaxW = (std::max)(alMaxW, it.w);
    if (alUniform) for (AlItem& it : alItems) it.w = alMaxW;
    if (s.alCounter && !alItems.empty()) {
      const float hw = fTxt->CalcTextSizeA(alTxtPx, FLT_MAX, 0.0f, "0000 ACTIVE").x + alPadL + alPadR;
      alMaxW = (std::max)(alMaxW, (std::max)(alMinW, hw));
    }
    const float alStackH = (float)alItems.size() * (alRowH + alGap) +
                           (s.alCounter && !alItems.empty() ? alRowH + alGap : 0.0f);

    // 4) Anclaje + arrastre (modo MOVER HUD). El drag mueve una X ABSOLUTA que se
    //    convierte al margen del borde que toque, asi el arraylist sigue anclado a
    //    su lado al cambiar de resolucion (antes se guardaba la X del rect y el
    //    dibujo la restaba del borde derecho: el bloque saltaba de lado).
    const bool alRight = (alAlign != 1);
    static float s_alDragX = 0.0f;
    const float alAnchor = alRight ? (display.x - s.hudAlX - alMaxW) : s.hudAlX;
    if (alSect > 0.001f) {
      s_alDragX = alAnchor;
      hudDrag(ImVec2(alAnchor - 6.0f, s.hudAlY),
              ImVec2(alAnchor + alMaxW + 6.0f, s.hudAlY + alStackH + 6.0f),
              &s_alDragX, &hudCfg.hudAlY);
      hudCfg.hudAlX = alRight ? (display.x - s_alDragX - alMaxW) : s_alDragX;
      if (hudCfg.hudAlX < 4.0f) hudCfg.hudAlX = 4.0f;
    }

    float curY = s.hudAlY;
    // 5) Cabecera con el contador (opcional): placa + barra de ACCION del tema,
    //    el mismo encabezado que las listas y los modales.
    if (s.alCounter && !alItems.empty() && alSect > 0.001f) {
      const float ea = alSect;
      const float x0 = alRight ? (display.x - s.hudAlX - alMaxW) : s.hudAlX;
      const ImVec2 bMin(x0, curY), bMax(x0 + alMaxW, curY + alRowH);
      if (s.alShadow)
        draw->AddRectFilled(ImVec2(bMin.x + 1.0f, bMin.y + 2.0f), ImVec2(bMax.x + 2.0f, bMax.y + 3.0f),
                            C32(0, 0, 0, (int)(72.0f * ea)), alRound);
      Visual::DrawActionBar(draw, bMin, bMax, theme, 0.0f, ea, alRound);
      char cnt[32];
      snprintf(cnt, sizeof(cnt), "%d ACTIVE", (int)alItems.size());
      const ImVec2 cs = fTxt->CalcTextSizeA(alTxtPx, FLT_MAX, 0.0f, cnt);
      if (iconFont) {
        Visual::DrawIconGlyph(draw, iconFont, (ImWchar)0xf0c9,
                              ImVec2(bMin.x + 11.0f * alScale, curY + alRowH * 0.5f),
                              12.0f * alScale, Visual::OnNav(IM_COL32(255, 255, 255, (int)(215.0f * ea))), 0.0f);
      }
      const float ctX = bMin.x + (bMax.x - bMin.x - cs.x) * 0.5f;
      const float ctY = bMin.y + (alRowH - cs.y) * 0.5f;
      draw->AddText(fTxt, alTxtPx, ImVec2(ctX, ctY + 1.0f), C32(0, 0, 0, (int)(140.0f * ea)), cnt);
      draw->AddText(fTxt, alTxtPx, ImVec2(ctX, ctY),
                    Visual::OnNav(IM_COL32(255, 255, 255, (int)(255.0f * ea))), cnt);
      curY += alRowH + alGap;
    }

    // 6) Filas: placa solida del lenguaje nuevo (sin vidrio) con barra de acento
    //    en el canto exterior e icono FA de la categoria. Con "Colores del
    //    tema", icono + texto + placa se tintan con la rampa del tema (u por
    //    fila: el degradado recorre la lista, y con chroma fluye solo).
    const float alCount = (float)(std::max)(1, (int)alItems.size());
    for (size_t ai = 0; ai < alItems.size(); ++ai) {
      const AlItem& it = alItems[ai];
      const float rowU = (float)ai / alCount;
      const int cat = it.cat < 0 ? 0 : (it.cat > 5 ? 5 : it.cat);
      const float ea = it.a * it.a * (3.0f - 2.0f * it.a);   // eased
      const float slide = (1.0f - ea) * 10.0f * alScale;     // entra desde su canto
      const float bw = alUniform ? alMaxW : it.w;
      float xMin, xMax;
      if (alRight) { xMax = display.x - s.hudAlX + slide; xMin = xMax - bw; }
      else { xMin = s.hudAlX - slide; xMax = xMin + bw; }

      const ImVec2 bMin(xMin, curY);
      const ImVec2 bMax(xMax, curY + alRowH);
      const ImVec2 tSize = fTxt->CalcTextSizeA(alTxtPx, FLT_MAX, 0.0f, it.name);

      if (s.alStyle == 0) {
        // Placa SOLIDA del lenguaje nuevo: sombra + 8,8,8,opacidad + filo cenital
        // + outline 58,60,66. Nada de vidrio (el arraylist ya no es translucido).
        // Con colores del tema, la placa lleva un velo del acento (12%).
        if (s.alShadow)
          draw->AddRectFilled(ImVec2(bMin.x + 1.0f, bMin.y + 2.0f), ImVec2(bMax.x + 2.0f, bMax.y + 3.0f),
                              C32(0, 0, 0, (int)(72.0f * ea)), alRound);
        const ImU32 plateCol = s.alThemeColors
            ? Visual::LerpRgb(C32(8, 8, 8, alOpacity),
                              Visual::AccentAt(theme, rowU, 1.0f), 0.12f, ea)
            : C32(8, 8, 8, (int)(alOpacity * ea));
        draw->AddRectFilled(bMin, bMax, plateCol, alRound);
        if (s.alBorder) {
          const float cut = Visual::BevelCut(alRound);
          if (bMax.x - bMin.x > cut * 2.0f) {
            draw->AddLine(ImVec2(bMin.x + cut, bMin.y + 0.5f), ImVec2(bMax.x - cut, bMin.y + 0.5f),
                          C32(255, 255, 255, (int)(22.0f * ea)), 1.0f);
          }
          draw->AddRect(bMin, bMax, C32(255, 255, 255, (int)(22.0f * ea)), alRound, 1.0f, 0);
          draw->AddRect(bMin, bMax, C32(58, 60, 66, (int)(210.0f * ea)), alRound, 1.5f, 0);
        }
      }
      // Barra de acento en el canto EXTERIOR: densa arriba, tenue abajo (la
      // misma marca que la barra de los encabezados y el navbar). Con el tema en
      // modo degradado, la rampa va a lo largo de la barra (dos extremos).
      if (s.alAccentBar && alBarW > 0.0f) {
        const ImVec2 q0 = alRight ? ImVec2(bMax.x - alBarW, bMin.y) : ImVec2(bMin.x, bMin.y);
        const ImVec2 q1 = alRight ? ImVec2(bMax.x, bMax.y) : ImVec2(bMin.x + alBarW, bMax.y);
        draw->AddRectFilledMultiColor(q0, q1,
                                      Visual::AccentAt(theme, 0.0f, 0.95f * ea),
                                      Visual::AccentAt(theme, 0.0f, 0.95f * ea),
                                      Visual::AccentAt(theme, 1.0f, 0.30f * ea),
                                      Visual::AccentAt(theme, 1.0f, 0.30f * ea));
      }
      // Icono FA de la categoria + nombre en bold con sombra 1px. Con colores
      // del tema el icono va en la rampa (fluye con chroma) y el texto lleva
      // un tinte del acento; sin el, icono por categoria y blanco puro.
      if (s.alIcon && iconFont) {
        const ImU32 iconCol = s.alThemeColors
            ? Visual::AccentAt(theme, rowU, 0.92f * ea)
            : ((kAlCatCol[cat] & ~IM_COL32_A_MASK) | ((ImU32)(235.0f * ea) << IM_COL32_A_SHIFT));
        Visual::DrawIconGlyph(draw, iconFont, kAlCatFa[cat],
                              ImVec2(xMin + 11.0f * alScale, curY + alRowH * 0.5f), alIconPx,
                              iconCol, 0.0f);
      }
      const ImVec2 tPos(xMin + alPadL, curY + (alRowH - tSize.y) * 0.5f);
      draw->AddText(fTxt, alTxtPx, ImVec2(tPos.x, tPos.y + 1.0f), C32(0, 0, 0, (int)(140.0f * ea)), it.name);
      const ImU32 textCol = s.alThemeColors
          ? Visual::LerpRgb(C32(241, 244, 245, 255),
                            Visual::AccentAt(theme, rowU, 1.0f), 0.30f, ea)
          : C32(241, 244, 245, (int)(255.0f * ea));
      draw->AddText(fTxt, alTxtPx, tPos, textCol, it.name);
      if (!it.status.empty()) {
        // Mismo criterio que Mod Overlay: nombre + detalle en la misma placa.
        // El detalle va mas tenue y un punto mas pequeno para no competir.
        const ImU32 detailCol = s.alThemeColors
            ? Visual::LerpRgb(C32(168, 178, 190, 255),
                              Visual::AccentAt(theme, rowU, 1.0f), 0.22f, ea)
            : C32(168, 178, 190, (int)(225.0f * ea));
        draw->AddText(fTxt, alStatusPx,
                      ImVec2(tPos.x + tSize.x + 7.0f * alScale,
                             curY + (alRowH - fTxt->CalcTextSizeA(alStatusPx, FLT_MAX, 0.0f, it.status.c_str()).y) * 0.5f),
                      detailCol, it.status.c_str());
      }

      curY += alRowH + alGap;
    }
  }

  // -------------------------------------------------------------------------
  // 4) KEYSTROKES (W, A, S, D, Space + Ratón en esquina inferior izquierda)
  // -------------------------------------------------------------------------
  {
    const float ksA = s.reduceMotion ? (s.hudKeystrokes ? 1.0f : 0.0f)
                                     : EaseHud("hud_ks", s.hudKeystrokes, dt);
    const int ksV0 = draw->VtxBuffer.Size;
    if (ksA > 0.001f) {
    // Posicion persistente: X absoluta, Y medida desde el borde inferior.
    ImVec2 ksPos(hudCfg.hudKsX, display.y - hudCfg.hudKsBottom);

    // SIN animacion demo: las teclas SOLO se encienden cuando se presionan de
    // verdad (GetAsyncKeyState). Nada de ciclos automaticos.
    bool realW = (GetAsyncKeyState('W') & 0x8000) != 0;
    bool realA = (GetAsyncKeyState('A') & 0x8000) != 0;
    bool realS = (GetAsyncKeyState('S') & 0x8000) != 0;
    bool realD = (GetAsyncKeyState('D') & 0x8000) != 0;
    bool realSpace = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
    bool realL = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool realR = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;

    bool actW = realW, actA = realA, actS = realS, actD = realD, actSpace = realSpace;
    bool actMouseL = realL, actMouseR = realR;

    ImFont* fMono = monoFont ? monoFont : ImGui::GetFont();
    // Etiquetas en la FUENTE DE LOS ENCABEZADOS (Changa One italic), como las
    // cabeceras de listas, modales y el watermark.
    ImFont* fKs = headFont ? headFont : (monoBoldFont ? monoBoldFont : fMono);

    // Presion suavizada por tecla: ataque rapido al pulsar y decaimiento suave
    // al soltar; las teclas ya no cambian de estado de golpe.
    auto pressOf = [&](const char* id, bool down) {
      float& v = HudAnim(std::string("ks_") + id);
      const float want = down ? 1.0f : 0.0f;
      if (s.reduceMotion) { v = want; return v; }
      const float sp = (want > v) ? dt * 24.0f : dt * 14.0f;
      v += (std::max)(-sp, (std::min)(sp, want - v));
      return v;
    };

    auto drawKey = [&](ImVec2 pos, ImVec2 size, const char* label, float press) {
      // "Hundimiento" sutil al presionar: la tecla crece 1.6px desde su centro.
      const float grow = 1.6f * press;
      pos.x -= grow * 0.5f;
      pos.y -= grow * 0.5f;
      size.x += grow;
      size.y += grow;
      ImVec2 maxP(pos.x + size.x, pos.y + size.y);
      const bool active = press > 0.5f;
      // Reposo: TARJETA OSCURA SOLIDA (el lenguaje de SUB_CARD), nada de vidrio.
      draw->AddRectFilled(ImVec2(pos.x + 1.0f, pos.y + 2.0f), ImVec2(maxP.x + 1.0f, maxP.y + 3.0f),
                          C32(0, 0, 0, 56), 7.0f);
      draw->AddRectFilled(pos, maxP, C32(26, 28, 34, 242), 7.0f);
      draw->AddRect(pos, maxP, C32(255, 255, 255, 20), 7.0f, 1.0f, 0);
      // Al presionar: EXACTAMENTE el hover de una opcion del NAVBAR
      // (Visual::DrawActionBar = base de accion del tema + shade + halo + filo
      // brillante; el mismo recurso de DrawRedNavItem del menu).
      if (press > 0.01f) {
        Visual::DrawActionBar(draw, pos, maxP, theme, press, 1.0f, 7.0f);
      }
      ImFont* fTxt = fKs;
      const float txtPx = 12.0f;
      ImVec2 tSz = fTxt->CalcTextSizeA(txtPx, FLT_MAX, 0.0f, label);
      // Reposo sobre la tarjeta clara del lenguaje nuevo; PRESIONADA la tecla
      // pasa a ser una barra de ACCION, asi que la tinta sale de OnNav (tinta
      // oscura con el celeste de marca, blanca con un color de accion oscuro).
      const ImU32 txt = active ? Visual::OnNav(IM_COL32(255, 255, 255, 255))
                               : C32(200, 205, 213, 255);
      draw->AddText(fTxt, txtPx, ImVec2(pos.x + (size.x - tSz.x) * 0.5f, pos.y + (size.y - tSz.y) * 0.5f), txt, label);
    };

    float kSz = 30.0f;
    float gap = 5.0f;
    // Ancho EXACTO de la fila A-S-D (A hasta D): 3 teclas + 2 huecos.
    const float rowW = kSz * 3.0f + gap * 2.0f;

    // Arrastre (modo MOVER HUD): rect del bloque completo (teclas + raton).
    // Y se guarda como distancia al borde INFERIOR para soportar resoluciones.
    {
      float dragY = display.y - hudCfg.hudKsBottom;
      hudDrag(ImVec2(hudCfg.hudKsX, dragY),
              ImVec2(hudCfg.hudKsX + rowW + gap + 22.0f, dragY + (kSz + gap) * 2.0f + 26.0f),
              &hudCfg.hudKsX, &dragY);
      hudCfg.hudKsBottom = display.y - dragY;
      ksPos = ImVec2(hudCfg.hudKsX, dragY);
    }

    // Fila 1: W (centrada sobre S)
    drawKey(ImVec2(ksPos.x + kSz + gap, ksPos.y), ImVec2(kSz, kSz), "W", pressOf("w", actW));

    // Fila 2: A, S, D + Ratón
    float r2Y = ksPos.y + kSz + gap;
    drawKey(ImVec2(ksPos.x, r2Y), ImVec2(kSz, kSz), "A", pressOf("a", actA));
    drawKey(ImVec2(ksPos.x + kSz + gap, r2Y), ImVec2(kSz, kSz), "S", pressOf("s", actS));
    drawKey(ImVec2(ksPos.x + (kSz + gap) * 2.0f, r2Y), ImVec2(kSz, kSz), "D", pressOf("d", actD));

    // Ratón gráfico (22px ancho, 32px alto), misma placa solida y mismo
    // hover del navbar al presionar.
    {
      ImVec2 mPos(ksPos.x + rowW + gap, r2Y - 1.0f);
      ImVec2 mMax(mPos.x + 22.0f, mPos.y + 32.0f);
      draw->AddRectFilled(ImVec2(mPos.x + 1.0f, mPos.y + 2.0f), ImVec2(mMax.x + 1.0f, mMax.y + 3.0f),
                          C32(0, 0, 0, 56), 9.0f);
      draw->AddRectFilled(mPos, mMax, C32(26, 28, 34, 242), 9.0f);
      draw->AddRect(mPos, mMax, C32(255, 255, 255, 20), 9.0f, 1.0f, 0);

      // Botón izquierdo: hover del navbar proporcional a la presión.
      ImVec2 lMin(mPos.x + 1.5f, mPos.y + 2.0f);
      ImVec2 lMax(mPos.x + 10.0f, mPos.y + 14.0f);
      const float pl = pressOf("ml", actMouseL);
      if (pl > 0.01f)
        Visual::DrawActionBar(draw, lMin, lMax, theme, pl, 1.0f, 4.0f);

      // Botón derecho
      ImVec2 rMin(mPos.x + 12.0f, mPos.y + 2.0f);
      ImVec2 rMax(mPos.x + 20.5f, mPos.y + 14.0f);
      const float pr = pressOf("mr", actMouseR);
      if (pr > 0.01f)
        Visual::DrawActionBar(draw, rMin, rMax, theme, pr, 1.0f, 4.0f);
    }

    // Fila 3: Space — CENTRADO y tan largo como la fila A→D completa.
    float r3Y = ksPos.y + (kSz + gap) * 2.0f;
    drawKey(ImVec2(ksPos.x, r3Y), ImVec2(rowW, 26.0f), "space", pressOf("space", actSpace));
    // Fundido del bloque completo (teclas, ratón y contenedor).
    ScaleAlphaFrom(draw, ksV0, ksA);
    }
  }

  // -------------------------------------------------------------------------
  // 5) TOAST NOTIFICATIONS (Esquina inferior derecha)
  // -------------------------------------------------------------------------
  // La simulacion (elapsed/erase) corre SIEMPRE: si se detuviera cuando la
  // opcion hudToasts esta apagada, los toasts pendientes quedarian congelados
  // y reaparecerian con estado viejo al reactivar la opcion.
  if (!g_toasts.empty()) {
    float toastBottomY = display.y - 70.0f;
    std::lock_guard<std::mutex> lock(g_toastMutex);

    for (int i = (int)g_toasts.size() - 1; i >= 0; --i) {
      auto& tst = g_toasts[i];
      tst.elapsed += dt;

      // Animación de entrada y salida fluida
      if (tst.elapsed < 0.28f) {
        tst.anim = tst.elapsed / 0.28f;
      } else if (tst.elapsed > tst.duration - 0.28f) {
        float remaining = tst.duration - tst.elapsed;
        tst.anim = (remaining > 0.0f) ? (remaining / 0.28f) : 0.0f;
      } else {
        tst.anim = 1.0f;
      }

      // Easing cúbico suave
      float ea = tst.anim * tst.anim * (3.0f - 2.0f * tst.anim);

      // Sonido de llegada: UNA sola vez, cuando la notificacion se hace
      // visible. Antes las notificaciones eran mudas y el usuario solo se
      // enteraba si estaba mirando la esquina.
      if (!tst.beeped) {
        tst.beeped = true;
        if (s.hudToasts) {
          switch (tst.kind) {
          case ToastKind::Error: case ToastKind::Disabled: Sound::Play(Sound::Kind::Warn); break;
          case ToastKind::Warning:                         Sound::Play(Sound::Kind::Toggle); break;
          default:                                         Sound::Play(Sound::Kind::Open); break;
          }
        }
      }

      float tW = 246.0f;
      float tH = 78.0f;
      float offX = (1.0f - ea) * 36.0f;
      float tX = display.x - 20.0f - tW + offX;
      float tY = toastBottomY - tH;

      if (s.notificationMode == 0 && s.hudToasts && tst.anim > 0.01f) {
        ImVec2 tMin(tX, tY), tMax(tX + tW, tY + tH);
        const int alpha = (int)(255 * ea);
        const int alphaSub = (int)(141 * ea);   // texto secundario (mono)

        // --- Placa solida: fuera el vidrio y el glassmorphism ---
        draw->AddRectFilled(ImVec2(tMin.x + 2.0f, tMin.y + 3.0f), ImVec2(tMax.x + 2.0f, tMax.y + 3.0f),
                            C32(0, 0, 0, (int)(120 * ea)), 12.0f);
        draw->AddRectFilled(tMin, tMax, C32(8, 8, 8, (int)(222 * ea)), 12.0f);
        {
          // Filo cenital recortado por el arco de las esquinas + outline.
          const float bcut = Visual::BevelCut(12.0f);
          draw->AddLine(ImVec2(tMin.x + bcut, tMin.y + 0.5f), ImVec2(tMax.x - bcut, tMin.y + 0.5f),
                        C32(255, 255, 255, (int)(22 * ea)), 1.0f);
          draw->AddRect(tMin, tMax, C32(58, 60, 66, (int)(210 * ea)), 12.0f, 1.0f, 0);
        }

        // --- Encabezado: la misma barra de accion del navbar y los modales ---
        const ImVec2 hb0(tMin.x + 5.0f, tMin.y + 5.0f);
        const ImVec2 hb1(tMax.x - 5.0f, hb0.y + 29.0f);
        Visual::DrawActionBar(draw, hb0, hb1, theme, 0.0f, ea, 7.0f);

        // Icono FA del tipo: grande (42px en una barra de 29px), girado a la
        // derecha y recortado por el encabezado, y en BLANCO watermark — el mismo
        // tratamiento que los iconos de los encabezados, sin color por tipo.
        {
          const ImVec2 ic(hb1.x - 16.0f, (hb0.y + hb1.y) * 0.5f);
          draw->PushClipRect(hb0, hb1, true);
          if (iconFont) {
            const ImWchar fa = HudKindGlyph(tst.kind);
            Visual::DrawIconGlyph(draw, iconFont, fa, ImVec2(ic.x, ic.y + 1.5f), 42.0f,
                                  C32(0, 0, 0, (int)(72 * ea)), 10.0f);
            Visual::DrawIconGlyph(draw, iconFont, fa, ic, 42.0f, HudIconInk(ea), 10.0f);
          } else {
            draw->AddCircle(ic, 14.0f, C32(0, 0, 0, (int)(72 * ea)), 24, 2.2f);
            HudKindFallback(draw, tst.kind, ic, 23.0f, HudIconInk(ea));
          }
          draw->PopClipRect();
        }

        // Titulo sticker GRANDE (Changa One italic + outline) centrado en el area
        // libre del encabezado: es el UNICO texto que crece, como el nombre del
        // modulo en la referencia.
        if (headFont) {
          const float textX0 = hb0.x + 12.0f;
          const float textX1 = hb1.x - 40.0f;
          float titleSize = 20.0f;
          std::string titleTxt;
          HudFitTitleSize(headFont, tst.title, textX1 - textX0, titleSize, titleTxt);
          const float titleH = headFont->CalcTextSizeA(titleSize, FLT_MAX, 0.0f, "A").y;
          const float tw = HudTrackedWidth(headFont, titleSize, titleTxt, 0.5f);
          float titleX = textX0 + ((textX1 - textX0) - tw) * 0.5f;
          if (titleX < textX0) titleX = textX0;
          // `alpha` sale de `ea` (0..1) y YA es 0..255: se pasa tal cual. Un
          // segundo factor 255 lo desbordaba en el byte de alfa de IM_COL32
          // (255*255 = 1 mod 256) y el relleno blanco del titulo quedaba
          // invisible: solo se veia el CONTORNO oscuro, o sea "el texto del
          // encabezado en negro". La tinta la decide OnNav (blanco de diseno, o
          // la tinta oscura solo si el relleno de accion fuera claro).
          HudStickerText(draw, headFont, titleSize,
                         ImVec2(titleX, (hb0.y + hb1.y) * 0.5f - titleH * 0.5f),
                         titleTxt.c_str(), Visual::OnNav(IM_COL32(255, 255, 255, alpha)),
                         C32(10, 4, 6, (int)(230 * ea)), 1, 0.5f);
        }

        // Mensaje en mono (dato real: nombre del perfil, del archivo, etc.).
        {
          ImFont* fMsg = monoFont ? monoFont : (bodyFont ? bodyFont : ImGui::GetFont());
          const float msgSize = 10.5f;
          const std::string msgTxt = HudFitText(fMsg, msgSize, tst.message, tW - 26.0f);
          const float msgW = fMsg->CalcTextSizeA(msgSize, FLT_MAX, 0.0f, msgTxt.c_str()).x;
          float msgX = tMin.x + (tW - msgW) * 0.5f;
          if (msgX < tMin.x + 13.0f) msgX = tMin.x + 13.0f;
          draw->AddText(fMsg, msgSize, ImVec2(msgX, hb1.y + 7.0f),
                        C32(141, 147, 156, alphaSub), msgTxt.c_str());
        }

        // --- Barra de vida ENTREcortada: verde -> ambar -> rojo conforme baja --
        {
          const float lifeFrac = 1.0f - (tst.elapsed / (std::max)(0.01f, tst.duration));
          const float frac = (std::max)(0.0f, (std::min)(1.0f, lifeFrac));
          const float segH = 6.5f;
          const float segY = tMax.y - 15.0f;
          const float barX0 = tMin.x + 12.0f;
          const float barW = tW - 24.0f;
          const int segs = 13;
          const float gap = 3.0f;
          const float segW = (barW - gap * (float)(segs - 1)) / (float)segs;
          const float filled = frac * (float)segs;
          const ImU32 lifeCol = HudLifeColor(frac, alpha);

          // Halo del tramo lleno (respeta el glow del tema).
          if (theme.glow > 0.01f && filled > 0.2f) {
            const float litW = segW * filled + gap * (filled - 1.0f);
            Visual::OuterGlow(draw, ImVec2(barX0, segY), ImVec2(barX0 + litW, segY + segH), 3.0f,
                              Visual::ScaleAlpha(lifeCol, 0.20f * theme.glow), 1.0f, 4.0f);
          }

          for (int sg = 0; sg < segs; sg++) {
            const float x0 = barX0 + (float)sg * (segW + gap);
            const ImVec2 s0(x0, segY), s1(x0 + segW, segY + segH);
            // Pista vacia: la barra completa siempre visible (como la referencia).
            draw->AddRectFilled(s0, s1, C32(255, 255, 255, (int)(20 * ea)), 2.5f);
            const float f = (std::max)(0.0f, (std::min)(1.0f, filled - (float)sg));
            if (f <= 0.02f) continue;
            const ImVec2 f1(x0 + segW * f, s1.y);
            draw->AddRectFilled(s0, f1, lifeCol, 2.5f);
            // Brillo cenital de cada LED (el acabado de la referencia).
            if (f1.x - 1.5f > x0 + 1.0f) {
              draw->AddLine(ImVec2(x0 + 1.0f, segY + 1.0f), ImVec2(f1.x - 1.5f, segY + 1.0f),
                            C32(255, 255, 255, (int)(70 * ea)), 1.0f);
            }
          }
        }

        toastBottomY -= (tH + 8.0f);
      }

      if (tst.elapsed >= tst.duration) {
        g_toasts.erase(g_toasts.begin() + i);
      }
    }
  }

  // 6) DYNAMIC ISLAND (Parte superior central)
  if (s.notificationMode == 1) {
    Render::DynamicIsland::ActiveToastInfo actInfo;
    Render::DynamicIsland::ActiveToastInfo secInfo;
    bool hasAct = false;
    bool hasSec = false;
    size_t qCount = 0;
    {
      std::lock_guard<std::mutex> lock(g_toastMutex);
      if (!g_toasts.empty()) {
        const auto& t = g_toasts.back();
        actInfo.title = t.title;
        actInfo.message = t.message;
        actInfo.duration = t.duration;
        actInfo.elapsed = t.elapsed;
        actInfo.anim = t.anim;
        actInfo.kind = t.kind;
        hasAct = true;
        qCount = g_toasts.size();

        if (g_toasts.size() >= 2) {
          const auto& t2 = g_toasts[g_toasts.size() - 2];
          secInfo.title = t2.title;
          secInfo.message = t2.message;
          secInfo.duration = t2.duration;
          secInfo.elapsed = t2.elapsed;
          secInfo.anim = t2.anim;
          secInfo.kind = t2.kind;
          hasSec = true;
        }
      }
    }
    Render::DynamicIsland::Draw(s, dt, display, hasAct ? &actInfo : nullptr, hasSec ? &secInfo : nullptr, qCount);
  }
}

bool GetActiveToast(ToastData& outData) {
  std::lock_guard<std::mutex> lock(g_toastMutex);
  if (!g_toasts.empty()) {
    const auto& t = g_toasts.back();
    if (t.anim > 0.005f) {
      outData.title = t.title;
      outData.message = t.message;
      outData.duration = t.duration;
      outData.elapsed = t.elapsed;
      outData.anim = t.anim;
      outData.progress = (t.duration > 0.01f) ? (1.0f - t.elapsed / t.duration) : 0.0f;
      outData.kind = t.kind;
      return true;
    }
  }
  return false;
}

} // namespace Render::HUD
