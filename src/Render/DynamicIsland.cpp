#include "Render/DynamicIsland.h"
#include "Render/VisualSystem.h"
#include "Render/ThemeMode.h"
#include "Render/Menu.h"
#include "Util/Config.h"
#include "Util/Stats.h"
#include "Util/Sound.h"
#include "Util/I18n.h"
#include "Util/ModuleList.h"
#include "Util/Music.h"
#include "Render/SheetUI.h"
#include "Render/MusicPlayer.h"
#include "IconsFontAwesome6.h"
#include "imgui.h"

#include <ctime>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

namespace Render {
namespace DynamicIsland {

static bool s_sheetOpen = false;
static float s_sheetAnim = 0.0f;

void OpenSheet() {
  s_sheetOpen = true;
  Sound::Play(Sound::Kind::Open);
}

void CloseSheet() {
  if (s_sheetOpen) {
    s_sheetOpen = false;
    Sound::Play(Sound::Kind::Close);
  }
}

// Notifica al autoguardado que los ajustes cambiaron al cerrar la sheet,
// forzando un Config::Save inmediato para persistencia de perfil.
static bool s_sheetDirty = false;
void MarkSheetDirty() { s_sheetDirty = true; }

bool IsSheetOpen() {
  return s_sheetOpen || s_sheetAnim > 0.005f;
}

static inline ImU32 FadeCol(ImU32 c, float mul) {
  int a = (int)(((c >> 24) & 0xFF) * (std::max)(0.0f, (std::min)(1.0f, mul)));
  return (c & 0x00FFFFFF) | ((ImU32)a << 24);
}

static inline ImU32 WithA(ImU32 c, int a) {
  a = (std::max)(0, (std::min)(255, a));
  return (c & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);
}

static inline float Smooth01(float v) {
  v = (std::max)(0.0f, (std::min)(1.0f, v));
  return v * v * (3.0f - 2.0f * v);
}

// ---------------------------------------------------------------------------
// Iconos vectoriales
// ---------------------------------------------------------------------------

// Fallback de campana
void DrawIconBell(ImDrawList* draw, ImVec2 center, float size, ImU32 color) {
  if (!draw || size <= 2.0f) return;
  const float r = size * 0.42f;
  draw->AddCircleFilled(ImVec2(center.x, center.y - r * 0.4f), r * 0.55f, color, 16);
  draw->AddRectFilled(ImVec2(center.x - r * 0.7f, center.y - r * 0.3f),
                      ImVec2(center.x + r * 0.7f, center.y + r * 0.4f), color, 2.0f);
  draw->AddLine(ImVec2(center.x - r * 0.9f, center.y + r * 0.4f),
                ImVec2(center.x + r * 0.9f, center.y + r * 0.4f), color, 2.0f);
  draw->AddCircleFilled(ImVec2(center.x, center.y + r * 0.65f), r * 0.22f, color, 12);
}

// Icono vectorial representativo de Dynamic Island (píldora con cámara y sensor óptico)
void DrawIconDynamicIsland(ImDrawList* draw, ImVec2 center, float size, ImU32 color) {
  if (!draw || size <= 2.0f) return;
  const float w = size * 0.94f;
  const float h = size * 0.46f;
  const float r = h * 0.5f;
  const ImVec2 p0(center.x - w * 0.5f, center.y - h * 0.5f);
  const ImVec2 p1(center.x + w * 0.5f, center.y + h * 0.5f);

  // Cápsula horizontal base oscura
  const int baseAlpha = (int)(((color >> 24) & 0xFF) * 0.90f);
  draw->AddRectFilled(p0, p1, C32(10, 10, 14, baseAlpha), r);
  draw->AddRect(p0, p1, color, r, 1.3f, 0);

  // Punch hole de cámara (a la izquierda)
  const float camR = h * 0.28f;
  const ImVec2 camC(center.x - w * 0.22f, center.y);
  draw->AddCircleFilled(camC, camR, color, 16);

  // Sensor / LED indicador (a la derecha)
  const float ledR = h * 0.18f;
  const ImVec2 ledC(center.x + w * 0.24f, center.y);
  draw->AddCircleFilled(ledC, ledR, color, 12);
}

// Detección del glifo oficial de la categoría según el módulo de ModList
static ImWchar ModuleCategoryGlyph(const std::string& title) {
  for (const auto& item : ModList::kItems) {
    if (_stricmp(item.name, title.c_str()) == 0 || _stricmp(item.id, title.c_str()) == 0) {
      switch (item.cat) {
      case 0: return (ImWchar)0xf54c; // COMBATE (SKULL)
      case 1: return (ImWchar)0xf70c; // MOVIMIENTO (PERSON_RUNNING)
      case 2: return (ImWchar)0xf007; // PLAYER (USER)
      case 3: return (ImWchar)0xf06e; // RENDER (EYE)
      case 4: return (ImWchar)0xf0ac; // WORLD (GLOBE)
      case 5: return (ImWchar)0xf466; // MISC (BOX)
      default: break;
      }
    }
  }
  return 0;
}

static ImWchar ToastKindGlyph(HUD::ToastKind kind) {
  switch (kind) {
  case HUD::ToastKind::Enabled:
  case HUD::ToastKind::Success:  return (ImWchar)0xf00c; // CHECK
  case HUD::ToastKind::Disabled: return (ImWchar)0xf05e; // BAN
  case HUD::ToastKind::Warning:  return (ImWchar)0xf071; // TRIANGLE_EXCLAMATION
  case HUD::ToastKind::Error:    return (ImWchar)0xf057; // CIRCLE_XMARK
  case HUD::ToastKind::Info:
  default:                       return (ImWchar)0xf05a; // CIRCLE_INFO
  }
}

static ImU32 ToastKindColor(HUD::ToastKind kind, const Visual::Theme& theme, float alpha = 1.0f) {
  switch (kind) {
  case HUD::ToastKind::Enabled:
  case HUD::ToastKind::Success:
    return FadeCol(C32(74, 222, 128, 255), alpha); // Verde éxito / esmeralda
  case HUD::ToastKind::Disabled:
  case HUD::ToastKind::Error:
    return FadeCol(C32(248, 113, 113, 255), alpha); // Rojo / Carmesí
  case HUD::ToastKind::Warning:
    return FadeCol(C32(251, 191, 36, 255), alpha);  // Ámbar
  case HUD::ToastKind::Info:
  default:
    return Visual::Accent(theme, alpha);
  }
}

// ---------------------------------------------------------------------------
// Renderizado principal de la Dynamic Island
// ---------------------------------------------------------------------------
void Draw(const Settings& s, float dt, const ImVec2& display,
          const ActiveToastInfo* activeToast,
          const ActiveToastInfo* secondaryToast,
          size_t queueCount) {
  // Si las notificaciones normales estan activas (s.notificationMode == 0) y no esta
  // en modo siempre activa, la Dynamic Island no debe mostrarse.
  if (s.notificationMode != 1) return;

  static float s_curW = 0.0f;
  static float s_curH = 0.0f;
  static float s_curA = 0.0f;
  static float s_popTimer = 0.0f;
  static float s_pulseTimer = 0.0f;
  static float s_menuYOffset = 0.0f;
  static float s_bubbleAnim = 0.0f;
  static std::string s_lastToastKey;

  s_pulseTimer += dt;

  const bool hasActiveToast = (activeToast != nullptr && s.dynamicIslandShowNotifications && activeToast->anim > 0.01f);
  const bool hasSecToast = (secondaryToast != nullptr && s.dynamicIslandShowNotifications && secondaryToast->anim > 0.01f);
  // CLOUD MUSIC como live activity: mientras suena hay pildora aunque el modo
  // siempre-activa este apagado (estilo iOS), mostrando pista + progreso.
  const bool musicIslandOn = MusicPlayer::IslandActive(s);
  const bool musicLive = musicIslandOn && MusicPlayer::IsPlayingNow(s);
  // La capsula de musica es un consumidor de las animaciones compartidas
  // (crossfade de portada, cambio de pista): mantiene el tick vivo aunque el
  // widget y el modal esten ocultos.
  if (musicIslandOn) MusicPlayer::Tick(s, dt);
  const bool showCompact = (s.dynamicIslandAlwaysOn || musicLive) && !hasActiveToast && !s.menuOpen;
  // Entrada/salida suave de la actividad de musica dentro de la capsula.
  static float s_musicIn = 0.0f;
  s_musicIn += ((musicIslandOn ? 1.0f : 0.0f) - s_musicIn) * (std::min)(1.0f, dt * 10.0f);
  const bool wantVisible = (hasActiveToast || showCompact);

  // Desplazamiento suave al abrir el menú:
  // Con el menú abierto, la barra de datos superior se ubica en Y 14..56px.
  // La notificación de la Dynamic Island emerge desde el borde inferior de la barra (56px) hasta 62px.
  const float targetMenuY = s.menuOpen ? 50.0f : 0.0f;
  s_menuYOffset += (targetMenuY - s_menuYOffset) * (std::min)(1.0f, dt * 14.0f);

  // Escala visual configurada (0 = Compacto 86%, 1 = Normal 100%, 2 = Amplio 114%)
  float scaleMul = 1.0f;
  if (s.dynamicIslandScale == 0) scaleMul = 0.86f;
  else if (s.dynamicIslandScale == 2) scaleMul = 1.14f;

  // Detección de nueva notificación para impulso de elasticidad ("spring pop")
  if (hasActiveToast) {
    const std::string curKey = activeToast->title + "_" + activeToast->message;
    if (curKey != s_lastToastKey) {
      s_popTimer = 0.28f;
      s_lastToastKey = curKey;
    }
  } else {
    s_lastToastKey.clear();
  }

  if (s_popTimer > 0.0f) {
    s_popTimer -= dt;
    if (s_popTimer < 0.0f) s_popTimer = 0.0f;
  }

  // Fuentes para medición
  ImFont* fontHead = HeadFont() ? HeadFont() : (BoldFont() ? BoldFont() : ImGui::GetFont());
  ImFont* fontBold = BoldFont() ? BoldFont() : ImGui::GetFont();
  ImFont* fontMono = MonoFont() ? MonoFont() : ImGui::GetFont();
  ImFont* fontIcon = IconFont();

  // Hora y ping: opcionalmente en BOLD para mejor visibilidad a distancia.
  // La MISMA fuente/tamaño se usa para medir y dibujar (si no, el ancho baila).
  const bool clockBold = s.dynamicIslandClockBold;
  ImFont* fClockPing = clockBold ? fontBold : fontMono;
  const float timeFontSz = (clockBold ? 12.0f : 11.5f) * scaleMul;
  const float pingFontSz = (clockBold ? 11.0f : 10.5f) * scaleMul;

  float targetW = 0.0f;
  float targetH = 0.0f;
  float targetA = wantVisible ? 1.0f : 0.0f;

  char timeBuf[16] = "";
  if (s.dynamicIslandShowTime) {
    std::time_t tNow = std::time(nullptr);
    struct tm lt;
    localtime_s(&lt, &tNow);
    std::strftime(timeBuf, sizeof(timeBuf), "%H:%M", &lt);
  }

  char pingBuf[16] = "";
  if (s.dynamicIslandShowPing) {
    const int p = Stats::Ping();
    if (p >= 0) snprintf(pingBuf, sizeof(pingBuf), "%dms", p);
    else snprintf(pingBuf, sizeof(pingBuf), "-");
  }

  const char* customText = s.dynamicIslandCustomText.empty() ? "Cloud Client" : s.dynamicIslandCustomText.c_str();

  float compactW = 50.0f * scaleMul;
  float compactH = 30.0f * scaleMul;
  if (showCompact || hasActiveToast) {
    float contentW = 28.0f * scaleMul; // icono Cloud base
    const bool hideClockW = musicIslandOn && s.musicIslandHideClock;
    if (musicIslandOn) {
      contentW = 11.0f * scaleMul + MusicPlayer::IslandPillWidth(s, fontBold, scaleMul) +
                 11.0f * scaleMul;
    } else if (s.dynamicIslandShowCustomText && customText[0] != '\0') {
      contentW += fontBold->CalcTextSizeA(11.5f * scaleMul, FLT_MAX, 0.0f, customText).x + 10.0f * scaleMul;
    }
    if (s.dynamicIslandClockPingPlacement == 0 && !hideClockW) {
      if (s.dynamicIslandShowTime && timeBuf[0] != '\0') {
        contentW += fontBold->CalcTextSizeA(timeFontSz, FLT_MAX, 0.0f, timeBuf).x + 10.0f * scaleMul;
      }
      if (s.dynamicIslandShowPing && pingBuf[0] != '\0') {
        contentW += fClockPing->CalcTextSizeA(pingFontSz, FLT_MAX, 0.0f, pingBuf).x + 18.0f * scaleMul;
      }
    }
    if (musicIslandOn) {
      compactW = (std::max)(60.0f * scaleMul, contentW);
    } else {
      compactW = (std::max)(s.dynamicIslandClockPingPlacement == 0 ? 140.0f * scaleMul : 90.0f * scaleMul, contentW + 20.0f * scaleMul);
    }
  }

  if (hasActiveToast) {
    const float ea = Smooth01(activeToast->anim);
    float toastTargetW = 0.0f;
    float toastTargetH = 0.0f;
    if (s.dynamicIslandCompactMode) {
      // Modo Notificación Compacta: No se expande verticalmente, mantiene altura de 30px
      toastTargetH = 30.0f * scaleMul;
      const float tW = fontBold->CalcTextSizeA(12.0f * scaleMul, FLT_MAX, 0.0f, activeToast->title.c_str()).x;
      const float mW = fontMono->CalcTextSizeA(10.5f * scaleMul, FLT_MAX, 0.0f, activeToast->message.c_str()).x;
      toastTargetW = (std::max)(170.0f * scaleMul, 36.0f * scaleMul + tW + 8.0f * scaleMul + mW + 24.0f * scaleMul);
      toastTargetW = (std::min)(toastTargetW, display.x - 30.0f);
    } else {
      // Modo Estándar expandido verticalmente
      toastTargetH = 48.0f * scaleMul;
      const float tW = fontHead->CalcTextSizeA(13.5f * scaleMul, FLT_MAX, 0.0f, activeToast->title.c_str()).x;
      const float mW = fontMono->CalcTextSizeA(10.5f * scaleMul, FLT_MAX, 0.0f, activeToast->message.c_str()).x;
      const float textW = (std::max)(tW, mW);
      const float extraRightPad = 20.0f * scaleMul;
      toastTargetW = (std::max)(220.0f * scaleMul, textW + (68.0f * scaleMul) + extraRightPad);
      toastTargetW = (std::min)(toastTargetW, display.x - 30.0f);
    }
    // Transición de salida suave: contraer fluido hacia el modo compacto
    const bool willShowCompact = (s.dynamicIslandAlwaysOn || musicLive) && !s.menuOpen;
    if (willShowCompact) {
      targetW = compactW + (toastTargetW - compactW) * ea;
      targetH = compactH + (toastTargetH - compactH) * ea;
    } else {
      targetW = toastTargetW * (0.6f + 0.4f * ea);
      targetH = toastTargetH * (0.6f + 0.4f * ea);
      targetA = ea;
    }
  } else if (showCompact) {
    targetW = compactW;
    targetH = compactH;
  } else {
    targetW = 50.0f * scaleMul;
    targetH = 0.0f;
  }

  // Interpolación de morphing continua
  const float animMul = s.uiAnimations ? (14.0f * s.uiAnimSpeed) : 100.0f;
  const float spW = (std::min)(1.0f, dt * animMul);
  const float spH = (std::min)(1.0f, dt * (animMul + 2.0f));
  const float spA = (std::min)(1.0f, dt * (animMul - 2.0f));

  s_curW += (targetW - s_curW) * spW;
  s_curH += (targetH - s_curH) * spH;
  s_curA += (targetA - s_curA) * spA;

  if (s_curA <= 0.005f && targetA <= 0.005f) return;

  // Física elástica orgánica ("spring pop") ante nuevas alertas
  float popScaleX = 1.0f;
  float popScaleY = 1.0f;
  if (s.dynamicIslandSpringPop && s_popTimer > 0.0f) {
    const float p = 1.0f - (s_popTimer / 0.28f); // 0 -> 1
    const float osc = sinf(p * 3.14159f * 2.0f) * expf(-p * 3.5f);
    popScaleX = 1.0f + 0.055f * osc;
    popScaleY = 1.0f - 0.025f * osc;
  }

  // -------------------------------------------------------------------------
  // Live Activities duales simultáneas (iOS Style)
  // -------------------------------------------------------------------------
  const float wantBubble = (hasActiveToast && hasSecToast) ? 1.0f : 0.0f;
  s_bubbleAnim += (wantBubble - s_bubbleAnim) * (std::min)(1.0f, dt * 14.0f);
  const float bubbleE = Smooth01(s_bubbleAnim);

  const float renderW = s_curW * popScaleX;
  const float renderH = s_curH * popScaleY;

  const float bubbleD = renderH;
  const float bubbleGap = 8.0f * scaleMul;
  const float totalGroupW = renderW + (bubbleE > 0.001f ? (bubbleGap + bubbleD) * bubbleE : 0.0f);

  // Posición vertical:
  // - En reposo (menú cerrado): 12px desde arriba.
  // - Con el menú abierto (barra de datos superior visible en Y 14..56px): la Dynamic Island
  //   emerge hacia abajo justo por debajo de la barra de datos (a 62px).
  const float baseY = 12.0f + s_menuYOffset;
  const float posX = floorf(display.x * 0.5f - totalGroupW * 0.5f);

  float posY = 0.0f;
  if (s.menuOpen) {
    const float ea = hasActiveToast ? Smooth01(activeToast->anim) : 0.0f;
    posY = floorf(baseY - (1.0f - ea) * 22.0f);
  } else {
    posY = floorf(baseY + (1.0f - s_curA) * -18.0f);
  }

  const ImVec2 p0(posX, posY);
  const ImVec2 p1(posX + renderW, posY + renderH);
  const float round = renderH * 0.5f; // Cápsula continua

  ImDrawList* draw = ImGui::GetForegroundDrawList();
  if (!draw) return;

  const Visual::Theme theme = Visual::FromSettings(s);
  // AccentAt: acento con la rampa/CHROMA del tema — la isla "fluye" igual que
  // el resto de la UI cuando el chroma esta activo (no solo colores planos).
  const ImU32 accentCol = Visual::AccentAt(theme, 0.5f, s_curA);

  const float effAlpha = s_curA;
  const bool clipToBar = s.menuOpen && (s_menuYOffset > 6.0f);
  if (clipToBar) {
    draw->PushClipRect(ImVec2(0.0f, 56.0f), ImVec2(display.x, display.y), true);
  }

  if (effAlpha > 0.01f) {
    // 1. Sombra exterior multicapa (Ambient occlusion)
    Visual::OuterGlow(draw, p0, p1, round, FadeCol(C32(0, 0, 0, 165), effAlpha), 1.0f, 10.0f);
    if (s.dynamicIslandGlow && s.uiGlow && theme.glow > 0.01f) {
      const ImU32 glowCol = hasActiveToast ? ToastKindColor(activeToast->kind, theme, effAlpha) : accentCol;
      Visual::OuterGlow(draw, p0, p1, round, Visual::ScaleAlpha(glowCol, 0.20f * theme.glow * effAlpha), 0.9f, 7.0f);
    }

    // 2. Placa sólida base estilo Apple Dynamic Island (negro profundo)
    draw->AddRectFilled(p0, p1, C32(8, 8, 10, (int)(232 * effAlpha)), round);

    // 3. Filo cenital reflectivo recortado en arcos
    {
      const float bc = Visual::BevelCut(round);
      draw->AddLine(ImVec2(p0.x + bc, p0.y + 0.5f), ImVec2(p1.x - bc, p0.y + 0.5f),
                    C32(255, 255, 255, (int)(28 * effAlpha)), 1.0f);
    }

    // 4. Borde perimetral refinado
    draw->AddRect(p0, p1, C32(56, 58, 64, (int)(215 * effAlpha)), round, 1.0f, 0);

    // 5. Renderizado del contenido interno
    if (hasActiveToast && s.dynamicIslandCompactMode && renderH >= 22.0f) {
      // -----------------------------------------------------------------------
      // CONTENIDO: MODO NOTIFICACIÓN COMPACTA (UNA SOLA LÍNEA, SIN ROTURA VERTICAL)
      // -----------------------------------------------------------------------
      const float ea = Smooth01(activeToast->anim);
      const ImU32 kindCol = ToastKindColor(activeToast->kind, theme, effAlpha * ea);

      ImWchar faGlyph = 0;
      if (s.dynamicIslandCategoryIcon == 1) {
        faGlyph = ModuleCategoryGlyph(activeToast->title);
      }
      if (faGlyph == 0) {
        faGlyph = ToastKindGlyph(activeToast->kind);
      }

      const float midY = p0.y + renderH * 0.5f;
      const float badgeR = 9.0f * scaleMul;
      const ImVec2 badgeC(p0.x + 16.0f * scaleMul, midY);

      const float lifeFrac = 1.0f - (activeToast->elapsed / (std::max)(0.01f, activeToast->duration));
      const float frac = (std::max)(0.0f, (std::min)(1.0f, lifeFrac));
      const float spinnerR = badgeR + 2.5f;

      draw->AddCircle(badgeC, spinnerR, C32(255, 255, 255, (int)(22 * effAlpha * ea)), 20, 1.4f);
      if (s.dynamicIslandSpinnerStyle == 0) {
        if (frac > 0.01f) {
          const float a0 = -1.57079f;
          const float a1 = -1.57079f + 6.28318f * frac;
          draw->PathClear();
          draw->PathArcTo(badgeC, spinnerR, a0, a1, 24);
          draw->PathStroke(kindCol, 0, 2.0f);
        }
      } else {
        const float spinAng = s_pulseTimer * 5.2f;
        draw->PathClear();
        draw->PathArcTo(badgeC, spinnerR, spinAng, spinAng + 2.8f, 20);
        draw->PathStroke(kindCol, 0, 2.0f);
      }

      if (fontIcon) {
        Visual::DrawIconGlyph(draw, fontIcon, faGlyph, badgeC, 10.0f * scaleMul, kindCol, 0.0f);
      } else {
        draw->AddCircleFilled(badgeC, 3.5f * scaleMul, kindCol, 12);
      }

      float curTextX = p0.x + 32.0f * scaleMul;
      const ImVec2 tSz = fontBold->CalcTextSizeA(12.0f * scaleMul, FLT_MAX, 0.0f, activeToast->title.c_str());
      draw->AddText(fontBold, 12.0f * scaleMul, ImVec2(curTextX, midY - tSz.y * 0.5f),
                    Visual::OnNav(C32(255, 255, 255, (int)(245 * effAlpha * ea))), activeToast->title.c_str());
      curTextX += tSz.x + 6.0f * scaleMul;

      draw->AddCircleFilled(ImVec2(curTextX + 1.0f, midY), 1.4f * scaleMul, C32(255, 255, 255, (int)(45 * effAlpha * ea)));
      curTextX += 7.0f * scaleMul;

      const ImVec2 mSz = fontMono->CalcTextSizeA(10.5f * scaleMul, FLT_MAX, 0.0f, activeToast->message.c_str());
      draw->AddText(fontMono, 10.5f * scaleMul, ImVec2(curTextX, midY - mSz.y * 0.5f),
                    C32(165, 172, 182, (int)(215 * effAlpha * ea)), activeToast->message.c_str());

    } else if (hasActiveToast && renderH >= 34.0f) {
      // -----------------------------------------------------------------------
      // CONTENIDO: NOTIFICACIÓN ESTÁNDAR EXPANDIDA
      // -----------------------------------------------------------------------
      const float ea = Smooth01(activeToast->anim);
      const ImU32 kindCol = ToastKindColor(activeToast->kind, theme, effAlpha * ea);

      ImWchar faGlyph = 0;
      if (s.dynamicIslandCategoryIcon == 1) {
        faGlyph = ModuleCategoryGlyph(activeToast->title);
      }
      if (faGlyph == 0) {
        faGlyph = ToastKindGlyph(activeToast->kind);
      }

      const float badgeR = 13.0f * scaleMul;
      const ImVec2 badgeC(p0.x + 23.0f * scaleMul, p0.y + renderH * 0.5f);
      draw->AddCircleFilled(badgeC, badgeR, C32(255, 255, 255, (int)(14 * effAlpha * ea)), 24);
      draw->AddCircle(badgeC, badgeR, Visual::ScaleAlpha(kindCol, 0.45f * effAlpha * ea), 24, 1.0f);

      const float lifeFrac = 1.0f - (activeToast->elapsed / (std::max)(0.01f, activeToast->duration));
      const float frac = (std::max)(0.0f, (std::min)(1.0f, lifeFrac));
      const float spinnerR = badgeR + 3.0f;

      draw->AddCircle(badgeC, spinnerR, C32(255, 255, 255, (int)(22 * effAlpha * ea)), 24, 1.8f);

      if (s.dynamicIslandSpinnerStyle == 0) {
        if (frac > 0.01f) {
          const float a0 = -1.57079f;
          const float a1 = -1.57079f + 6.28318f * frac;
          draw->PathClear();
          draw->PathArcTo(badgeC, spinnerR, a0, a1, 28);
          draw->PathStroke(kindCol, 0, 2.2f);
        }
      } else {
        const float spinAng = s_pulseTimer * 5.2f;
        draw->PathClear();
        draw->PathArcTo(badgeC, spinnerR, spinAng, spinAng + 2.8f, 24);
        draw->PathStroke(kindCol, 0, 2.2f);
      }

      if (fontIcon) {
        Visual::DrawIconGlyph(draw, fontIcon, faGlyph, badgeC, 12.5f * scaleMul, kindCol, 0.0f);
      } else {
        draw->AddCircleFilled(badgeC, 4.0f * scaleMul, kindCol, 12);
      }

      const float textLeft = p0.x + 46.0f * scaleMul;
      draw->AddText(fontBold, 13.0f * scaleMul, ImVec2(textLeft, p0.y + 8.5f * scaleMul),
                    Visual::OnNav(C32(255, 255, 255, (int)(245 * effAlpha * ea))), activeToast->title.c_str());

      draw->AddText(fontMono, 10.0f * scaleMul, ImVec2(textLeft, p0.y + 26.0f * scaleMul),
                    C32(150, 156, 166, (int)(215 * effAlpha * ea)), activeToast->message.c_str());

    } else if (showCompact && renderH >= 22.0f) {
      // -----------------------------------------------------------------------
      // CONTENIDO: PÍLDORA COMPACTA EN REPOSO
      // -----------------------------------------------------------------------
      float curX = p0.x + 11.0f * scaleMul;
      const float midY = p0.y + renderH * 0.5f;

      // CLOUD MUSIC como live activity: la PORTADA sustituye al icono de marca,
      // el texto es SOLO el nombre de la cancion, las ondas van a la derecha y
      // el hairline de progreso al pie. Entra y sale con fundido propio.
      if (musicIslandOn) {
        curX = MusicPlayer::DrawIslandPill(draw, s, curX, p0, renderW, renderH, midY,
                                           scaleMul, effAlpha, fontBold, s_musicIn);
      } else {
        // Icono Cloud Client
        Visual::DrawCloudIcon(draw, ImVec2(curX + 7.5f * scaleMul, midY), 12.0f * scaleMul,
                              accentCol, 0.0f, s.uiGlow ? Visual::ScaleAlpha(accentCol, 0.25f * effAlpha) : 0);
        curX += 20.0f * scaleMul;

        // Texto personalizado adaptado automaticamente al color del tema
        if (s.dynamicIslandShowCustomText && customText[0] != '\0') {
          const ImVec2 cSz = fontBold->CalcTextSizeA(11.5f * scaleMul, FLT_MAX, 0.0f, customText);
          const ImU32 textThemeCol = Visual::Accent(theme, effAlpha);
          draw->AddText(fontBold, 11.5f * scaleMul, ImVec2(curX, midY - cSz.y * 0.5f),
                        textThemeCol, customText);
          curX += cSz.x + 8.0f * scaleMul;

          if (s.dynamicIslandClockPingPlacement == 0 && (s.dynamicIslandShowTime || s.dynamicIslandShowPing)) {
            draw->AddCircleFilled(ImVec2(curX + 1.0f * scaleMul, midY), 1.4f * scaleMul, C32(255, 255, 255, (int)(45 * effAlpha)));
            curX += 8.0f * scaleMul;
          }
        }
      }

      // Si s.dynamicIslandClockPingPlacement == 0, se muestran DENTRO de la
      // cápsula. En modo musica SALEN SOLOS con un fundido suave (configurable
      // con "Ocultar hora y ping" en la Sheet de Dynamic Island).
      const float clockFade = (musicIslandOn && s.musicIslandHideClock)
                                  ? (1.0f - Smooth01(s_musicIn))
                                  : 1.0f;
      if (s.dynamicIslandClockPingPlacement == 0 && clockFade > 0.01f) {
        if (s.dynamicIslandShowTime && timeBuf[0] != '\0') {
          const ImVec2 tSz = fontBold->CalcTextSizeA(timeFontSz, FLT_MAX, 0.0f, timeBuf);
          draw->AddText(fontBold, timeFontSz, ImVec2(curX, midY - tSz.y * 0.5f),
                        C32(240, 244, 248, (int)(235 * effAlpha * clockFade)), timeBuf);
          curX += tSz.x + 7.0f * scaleMul;

          if (s.dynamicIslandShowPing) {
            draw->AddCircleFilled(ImVec2(curX + 1.0f * scaleMul, midY), 1.4f * scaleMul, C32(255, 255, 255, (int)(45 * effAlpha * clockFade)));
            curX += 8.0f * scaleMul;
          }
        }

        if (s.dynamicIslandShowPing && pingBuf[0] != '\0') {
          if (fontIcon) {
            Visual::DrawIconGlyph(draw, fontIcon, (ImWchar)0xf1eb, ImVec2(curX + 5.5f * scaleMul, midY), 10.0f * scaleMul,
                                  C32(148, 154, 164, (int)(200 * effAlpha * clockFade)), 0.0f);
            curX += 13.0f * scaleMul;
          }
          const ImVec2 pSz = fClockPing->CalcTextSizeA(pingFontSz, FLT_MAX, 0.0f, pingBuf);
          draw->AddText(fClockPing, pingFontSz, ImVec2(curX, midY - pSz.y * 0.5f),
                        C32(165, 172, 182, (int)(215 * effAlpha * clockFade)), pingBuf);
        }
      }
    }
  }

  // ---------------------------------------------------------------------------
  // BURBUJA AUXILIAR: 2 LIVE ACTIVITIES SIMULTÁNEAS (iOS STYLE)
  // ---------------------------------------------------------------------------
  if (bubbleE > 0.01f && secondaryToast != nullptr) {
    const float bx0 = p1.x + bubbleGap * bubbleE;
    const float bx1 = bx0 + bubbleD * bubbleE;
    const float by0 = posY + (renderH - bubbleD) * 0.5f;
    const float by1 = by0 + bubbleD;
    const ImVec2 bp0(bx0, by0);
    const ImVec2 bp1(bx1, by1);
    const float bRound = bubbleD * 0.5f;
    const float bAlpha = s_curA * bubbleE * secondaryToast->anim;

    if (bAlpha > 0.01f) {
      Visual::OuterGlow(draw, bp0, bp1, bRound, FadeCol(C32(0, 0, 0, 160), bAlpha), 1.0f, 8.0f);

      const ImU32 secKindCol = ToastKindColor(secondaryToast->kind, theme, bAlpha);
      if (s.dynamicIslandGlow && s.uiGlow && theme.glow > 0.01f) {
        Visual::OuterGlow(draw, bp0, bp1, bRound, Visual::ScaleAlpha(secKindCol, 0.16f * theme.glow * bAlpha), 0.8f, 5.0f);
      }

      draw->AddRectFilled(bp0, bp1, C32(8, 8, 10, (int)(232 * bAlpha)), bRound);
      draw->AddRect(bp0, bp1, C32(56, 58, 64, (int)(215 * bAlpha)), bRound, 1.0f, 0);

      const float sbc = Visual::BevelCut(bRound);
      draw->AddLine(ImVec2(bp0.x + sbc, bp0.y + 0.5f), ImVec2(bp1.x - sbc, bp0.y + 0.5f),
                    C32(255, 255, 255, (int)(28 * bAlpha)), 1.0f);

      const ImVec2 bCenter((bp0.x + bp1.x) * 0.5f, (bp0.y + bp1.y) * 0.5f);
      const float bSpinnerR = (bubbleD * 0.5f) - 4.5f * scaleMul;

      const float secLifeFrac = 1.0f - (secondaryToast->elapsed / (std::max)(0.01f, secondaryToast->duration));
      const float secFrac = (std::max)(0.0f, (std::min)(1.0f, secLifeFrac));

      draw->AddCircle(bCenter, bSpinnerR, C32(255, 255, 255, (int)(22 * bAlpha)), 24, 1.8f);

      if (s.dynamicIslandSpinnerStyle == 0) {
        if (secFrac > 0.01f) {
          const float a0 = -1.57079f;
          const float a1 = -1.57079f + 6.28318f * secFrac;
          draw->PathClear();
          draw->PathArcTo(bCenter, bSpinnerR, a0, a1, 24);
          draw->PathStroke(secKindCol, 0, 2.0f);
        }
      } else {
        const float spinAng = s_pulseTimer * 5.2f;
        draw->PathClear();
        draw->PathArcTo(bCenter, bSpinnerR, spinAng, spinAng + 2.8f, 24);
        draw->PathStroke(secKindCol, 0, 2.0f);
      }

      ImWchar secGlyph = 0;
      if (s.dynamicIslandCategoryIcon == 1) {
        secGlyph = ModuleCategoryGlyph(secondaryToast->title);
      }
      if (secGlyph == 0) {
        secGlyph = ToastKindGlyph(secondaryToast->kind);
      }

      if (fontIcon) {
        Visual::DrawIconGlyph(draw, fontIcon, secGlyph, bCenter, 11.5f * scaleMul, secKindCol, 0.0f);
      } else {
        draw->AddCircleFilled(bCenter, 3.5f * scaleMul, secKindCol, 12);
      }
    }

    if (clipToBar) {
      draw->PopClipRect();
    }
  }

  // ---------------------------------------------------------------------------
  // RELOJ Y PING EXTERIORES (ESTILO STATUS BAR DE iOS FLOTANDO A LOS LADOS).
  // Con musica activa y "ocultar hora y ping" tambien salen con fundido suave.
  // ---------------------------------------------------------------------------
  const float clockFadeOut = (musicIslandOn && s.musicIslandHideClock)
                                 ? (1.0f - Smooth01(s_musicIn))
                                 : 1.0f;
  if (s.dynamicIslandClockPingPlacement == 1 && showCompact && renderH >= 22.0f &&
      effAlpha > 0.05f && clockFadeOut > 0.01f) {
    const float midY = p0.y + renderH * 0.5f;

    // Hora a la izquierda de la Dynamic Island
    if (s.dynamicIslandShowTime && timeBuf[0] != '\0') {
      const ImVec2 tSz = fontBold->CalcTextSizeA(timeFontSz, FLT_MAX, 0.0f, timeBuf);
      const float tX = p0.x - tSz.x - 14.0f * scaleMul;
      draw->AddText(fontBold, timeFontSz, ImVec2(tX, midY - tSz.y * 0.5f),
                    C32(230, 235, 245, (int)(225 * effAlpha * clockFadeOut)), timeBuf);
    }

    // Ping a la derecha de la Dynamic Island (o de la burbuja auxiliar si existe)
    if (s.dynamicIslandShowPing && pingBuf[0] != '\0') {
      const float rightEdge = (bubbleE > 0.01f) ? (p1.x + (bubbleGap + bubbleD) * bubbleE) : p1.x;
      float curPx = rightEdge + 14.0f * scaleMul;
      if (fontIcon) {
        Visual::DrawIconGlyph(draw, fontIcon, (ImWchar)0xf1eb, ImVec2(curPx + 5.5f * scaleMul, midY), 10.0f * scaleMul,
                              C32(148, 154, 164, (int)(200 * effAlpha * clockFadeOut)), 0.0f);
        curPx += 13.0f * scaleMul;
      }
      const ImVec2 pSz = fClockPing->CalcTextSizeA(pingFontSz, FLT_MAX, 0.0f, pingBuf);
      draw->AddText(fClockPing, pingFontSz, ImVec2(curPx, midY - pSz.y * 0.5f),
                    C32(165, 172, 182, (int)(215 * effAlpha * clockFadeOut)), pingBuf);
    }
  }
}

using namespace SheetUI; // widgets de sheet compartidos (Cloud Music usa los mismos)

// ---------------------------------------------------------------------------
// Sheet Lateral Izquierda FLOTANTE (Panel de Configuración Moderno)
// ---------------------------------------------------------------------------
void DrawSheet(Settings& s, float dt, const ImVec2& display) {
  const float targetA = s_sheetOpen ? 1.0f : 0.0f;
  // Los widgets compartidos de SheetUI levantan su propio flag de cambios; la
  // sheet lo traslada al suyo para que el cierre persista la config.
  if (SheetUI::ConsumeDirty()) s_sheetDirty = true;
  s_sheetAnim += (targetA - s_sheetAnim) * (std::min)(1.0f, dt * 14.0f);

  if (s_sheetAnim <= 0.002f) {
    // Guardar inmediatamente al cerrar la sheet si hubo cambios, para que el
    // autoguardado de Client.cpp detecte el fingerprint nuevo sin esperar delay.
    if (s_sheetDirty) {
      s_sheetDirty = false;
      Config::Save(s);
    }
    return;
  }

  const float alpha = s_sheetAnim;
  const Visual::Theme theme = Visual::FromSettings(s);
  ImFont* fontBold = BoldFont() ? BoldFont() : ImGui::GetFont();
  ImFont* fontSmall = SmallFont() ? SmallFont() : ImGui::GetFont();
  ImFont* fontIcon = IconFont();

  // Tecla ESC para cerrar
  if (s_sheetOpen && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    CloseSheet();
    return;
  }

  // 1. Telón de fondo oscuro limpio (Scrim) sin blur
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(display);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));

  if (ImGui::Begin("##di_sheet_scrim", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus)) {
    ImDrawList* scrimDraw = ImGui::GetWindowDrawList();
    scrimDraw->AddRectFilled(ImVec2(0, 0), display, FadeCol(C32(6, 9, 13, 140), alpha));
    ImGui::InvisibleButton("##sheet_scrim_click", display);
    if (ImGui::IsItemClicked(0)) {
      // Con el modo "mover widget" activo, los clics de la pantalla son para
      // arrastrar la tarjeta: la sheet no se cierra (ESC sigue cerrándola).
      if (!s.musicMovable) CloseSheet();
    }
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(2);

  if (s_sheetAnim <= 0.002f) return;

  // 2. Ventana de la Sheet FLOTANTE (Sin sombras, sin outlines, sin blur, esquinas redondeadas)
  const float padX = 18.0f;
  const float padY = 16.0f;
  const float sheetW = (std::min)(410.0f, display.x - 36.0f);
  const float sheetH = (std::max)(300.0f, display.y - padY * 2.0f);
  const float sheetX = -sheetW - 20.0f + Smooth01(s_sheetAnim) * (sheetW + 20.0f + padX);
  const float sheetY = padY;

  ImGui::SetNextWindowPos(ImVec2(sheetX, sheetY));
  ImGui::SetNextWindowSize(ImVec2(sheetW, sheetH));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));

  if (ImGui::Begin("##di_sheet", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetWindowPos();
    const ImVec2 p1(p0.x + sheetW, p0.y + sheetH);
    const float round = 14.0f;

    // Fondo puro con esquinas redondeadas: SIN sombras, SIN outlines y SIN blur
    d->AddRectFilled(p0, p1, C32(12, 14, 18, (int)(248 * alpha)), round);

    // Cabecera de la Sheet
    const float headH = 50.0f;
    const ImVec2 h0 = p0;
    const ImVec2 h1(p1.x, p0.y + headH);
    Visual::DrawActionBar(d, ImVec2(h0.x + 6.0f, h0.y + 6.0f), ImVec2(h1.x - 6.0f, h1.y - 2.0f),
                          theme, 0.0f, alpha, 10.0f);

    // Marca de agua girada en la cabecera
    if (fontIcon) {
      d->PushClipRect(ImVec2(h0.x + 6.0f, h0.y + 6.0f), ImVec2(h1.x - 6.0f, h1.y - 2.0f), true);
      Visual::DrawIconGlyph(d, fontIcon, (ImWchar)0xf013, ImVec2(h1.x - 36.0f, (h0.y + h1.y) * 0.5f),
                            38.0f, C32(255, 255, 255, (int)(24 * alpha)), 10.0f);
      d->PopClipRect();
    }

    // Título con la fuente y estilo exacto de las categorías en Menu.cpp
    ImFont* headFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : fontBold);
    if (headFont) ImGui::PushFont(headFont);
    {
      std::string up = T("DYNAMIC ISLAND STUDIO");
      for (char& ch : up) ch = (char)toupper((unsigned char)ch);
      const float tw = CalcTrackedWidth(up.c_str(), 0.5f);
      const float ty = h0.y + (headH - ImGui::GetTextLineHeight()) * 0.5f;
      DrawTrackedOutlinedText(d, ImVec2(h0.x + (sheetW - tw) * 0.5f, ty), up.c_str(),
                              Visual::OnNav(C32(255, 255, 255, (int)(255 * alpha))),
                              C32(10, 4, 6, (int)(230 * alpha)), 2, 0.5f);
    }
    if (headFont) ImGui::PopFont();

    // Contenido desplazable
    const float contentPad = 14.0f;
    const float colW = sheetW - contentPad * 2.0f;

    ImGui::SetCursorScreenPos(ImVec2(p0.x + contentPad, h1.y + 10.0f));
    // Scroll real SIN barra visible (NoScrollbar solo oculta la barra: la
    // rueda sigue moviendo el contenido) con el dibujo anclado al cursor de
    // la child, que ya incluye el desplazamiento.
    ImGui::BeginChild("##di_sheet_scroll", ImVec2(colW, sheetH - headH - 24.0f), false,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
    {
      ImDrawList* cd = ImGui::GetWindowDrawList();
      const ImVec2 ccur = ImGui::GetCursorScreenPos();
      float curY = ccur.y + 4.0f;
      const float rowX = ccur.x;

      // -----------------------------------------------------------------------
      // SECTION 1: IDENTITY & CUSTOM TEXT
      // -----------------------------------------------------------------------
      DrawSectionDivider(cd, rowX, curY, colW, T("IDENTITY & CUSTOM TEXT"), theme, alpha);
      curY += 22.0f;

      // Custom Text Input Card
      {
        const ImVec2 in0(rowX, curY);
        const float cardH = 72.0f;
        const ImVec2 in1(rowX + colW, curY + cardH);

        static float s_inputCardHov = 0.0f;
        const bool inHov = ImGui::IsMouseHoveringRect(in0, in1);
        s_inputCardHov += ((inHov ? 1.0f : 0.0f) - s_inputCardHov) * (std::min)(1.0f, dt * 14.0f);
        const float inhe = Smooth01(s_inputCardHov);

        const ImU32 cardBg = Visual::LerpRgb(SUB_CARD, SUB_CARD_HOV, inhe, alpha);
        const ImU32 cardEdge = Visual::LerpRgb(SUB_EDGE, SUB_EDGE_HOV, inhe, alpha);
        cd->AddRectFilled(in0, in1, cardBg, 8.0f);
        cd->AddRect(in0, in1, cardEdge, 8.0f, 1.0f, 0);

        const float bc = Visual::BevelCut(8.0f);
        cd->AddLine(ImVec2(in0.x + bc, in0.y + 0.5f), ImVec2(in1.x - bc, in0.y + 0.5f),
                    C32(255, 255, 255, (int)((9 + 11 * inhe) * alpha)), 1.0f);

        DrawTxt(cd, fontBold, kFontBoldSz, ImVec2(in0.x + 14.0f, in0.y + 8.0f),
                C32(240, 244, 248, (int)(245 * alpha)), T("Dynamic Island Text"));
        DrawTxt(cd, fontSmall, kFontSmallSz, ImVec2(in0.x + 14.0f, in0.y + 24.0f),
                C32(148, 154, 164, (int)(200 * alpha)), T("Shown at rest (adapts its color to the active theme)"));

        char textBuf[64];
        strncpy_s(textBuf, sizeof(textBuf), s.dynamicIslandCustomText.c_str(), _TRUNCATE);

        const float resetBtnW = 76.0f;
        const float inputW = colW - resetBtnW - 32.0f;
        ImGui::SetCursorScreenPos(ImVec2(in0.x + 12.0f, in0.y + 42.0f));
        ImGui::PushItemWidth(inputW);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, SUB_TRACK);
        ImGui::PushStyleColor(ImGuiCol_Border, Visual::Nav(theme, 0.40f * alpha));
        ImGui::PushStyleColor(ImGuiCol_Text, C32(255, 255, 255, (int)(250 * alpha)));

        if (ImGui::InputText("##di_text_input", textBuf, sizeof(textBuf))) {
          s.dynamicIslandCustomText = textBuf;
          s_sheetDirty = true;
        }

        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();
        ImGui::PopItemWidth();

        // Reset Button
        const ImVec2 rst0(in0.x + inputW + 20.0f, in0.y + 42.0f);
        const ImVec2 rst1(rst0.x + resetBtnW, in0.y + 65.0f);
        ImGui::SetCursorScreenPos(rst0);
        ImGui::InvisibleButton("##di_text_reset", ImVec2(rst1.x - rst0.x, rst1.y - rst0.y));
        const bool rstHov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(0)) {
          s.dynamicIslandCustomText = "Cloud Client";
          Sound::Play(Sound::Kind::Toggle);
          s_sheetDirty = true;
        }

        static float s_rstHover = 0.0f;
        s_rstHover += ((rstHov ? 1.0f : 0.0f) - s_rstHover) * (std::min)(1.0f, dt * 14.0f);
        const float rhe = Smooth01(s_rstHover);

        cd->AddRectFilled(rst0, rst1, C32(255, 255, 255, (int)((14 + 18 * rhe) * alpha)), 6.0f);
        cd->AddRect(rst0, rst1, C32(255, 255, 255, (int)((24 + 30 * rhe) * alpha)), 6.0f, 1.0f, 0);

        const ImVec2 rstTxtSz = fontBold->CalcTextSizeA(kFontBoldSz, FLT_MAX, 0.0f, T("Reset"));
        DrawTxt(cd, fontBold, kFontBoldSz,
                ImVec2(rst0.x + (resetBtnW - rstTxtSz.x) * 0.5f, rst0.y + (23.0f - rstTxtSz.y) * 0.5f),
                C32(230, 235, 242, (int)(235 * alpha)), T("Reset"));

        curY += cardH + 7.0f;
      }

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_show_txt", T("Show Text at Rest"), T("Displays custom text alongside the cloud icon"),
                         &s.dynamicIslandShowCustomText, (ImWchar)0xf031, theme, alpha, dt);
      curY += 44.0f + 16.0f;

      // -----------------------------------------------------------------------
      // SECTION 2: AT REST & STATUS BAR
      // -----------------------------------------------------------------------
      DrawSectionDivider(cd, rowX, curY, colW, T("AT REST & STATUS BAR"), theme, alpha);
      curY += 22.0f;

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_always_on", T("Always-On Island"), T("Keeps the compact pill visible at top center"),
                         &s.dynamicIslandAlwaysOn, (ImWchar)0xf06e, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_show_time", T("Digital Clock"), T("Displays current local time (HH:MM)"),
                         &s.dynamicIslandShowTime, (ImWchar)0xf017, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_show_ping", T("Real-time Latency"), T("Displays ping in milliseconds with server"),
                         &s.dynamicIslandShowPing, (ImWchar)0xf1eb, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_clock_bold", T("Fuente bold (hora y ping)"),
                         T("mas visibles a distancia"), &s.dynamicIslandClockBold,
                         (ImWchar)0xf032, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      // Placement: Inside vs Outside (Status Bar)
      {
        const char* placeNames[2] = { T("Inside Island"), T("Outside (Status Bar)") };
        DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                          "di_place_seg", T("Clock & Ping Placement"), &s.dynamicIslandClockPingPlacement,
                          placeNames, 2, theme, alpha, dt);
        curY += 64.0f + 16.0f;
      }

      // -----------------------------------------------------------------------
      // SECTION 3: APPEARANCE & DYNAMICS
      // -----------------------------------------------------------------------
      DrawSectionDivider(cd, rowX, curY, colW, T("APPEARANCE & DYNAMICS"), theme, alpha);
      curY += 22.0f;

      // Scale Segmented Control
      {
        const char* scaleNames[3] = { T("Compact"), T("Normal"), T("Wide") };
        DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                          "di_scale_seg", T("Island Visual Scale"), &s.dynamicIslandScale,
                          scaleNames, 3, theme, alpha, dt);
        curY += 64.0f + 6.0f;
      }

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_glow", T("Outer Glow"), T("Luminous accent halo around the island"),
                         &s.dynamicIslandGlow, (ImWchar)0xf72b, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_spring", T("Spring Physics"), T("Organic bounce effect on incoming alerts"),
                         &s.dynamicIslandSpringPop, (ImWchar)0xf021, theme, alpha, dt);
      curY += 44.0f + 16.0f;

      // -----------------------------------------------------------------------
      // SECTION 4: NOTIFICATIONS & LIVE ACTIVITIES
      // -----------------------------------------------------------------------
      DrawSectionDivider(cd, rowX, curY, colW, T("NOTIFICATIONS & LIVE ACTIVITIES"), theme, alpha);
      curY += 22.0f;

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_show_notifs", T("Island Notifications"), T("Route incoming toast alerts to the Dynamic Island"),
                         &s.dynamicIslandShowNotifications, (ImWchar)0xf0f3, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "di_compact_mode", T("Compact Notification Mode"), T("Horizontal expansion only, keeping pill height fixed"),
                         &s.dynamicIslandCompactMode, (ImWchar)0xf0c9, theme, alpha, dt);
      curY += 44.0f + 6.0f;

      // Module Icon Style Radio Group
      {
        RadioOpt iconOpts[2] = {
          { T("Category Icon"), T("Skull, Runner, Eye, etc.") },
          { T("State Icon"),    T("Generic check or ban icons") }
        };
        int selRad = (s.dynamicIslandCategoryIcon == 1) ? 0 : 1;
        if (DrawRadioGroupCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 96.0f),
                               "di_icon_mode", T("Module Switch Icon Style"), &selRad,
                               iconOpts, 2, theme, alpha, dt)) {
          s.dynamicIslandCategoryIcon = (selRad == 0) ? 1 : 0;
        }
        curY += 96.0f + 6.0f;
      }

      // Spinner Style Segmented Control
      {
        const char* spinNames[2] = { T("Sweep Progress"), T("Continuous Spin") };
        DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                          "di_spin_seg", T("Loading Spinner Style"), &s.dynamicIslandSpinnerStyle,
                          spinNames, 2, theme, alpha, dt);
        curY += 64.0f + 12.0f;
      }

      // -----------------------------------------------------------------------
      // SECCION CLOUD MUSIC: la integracion del reproductor como actividad en
      // vivo dentro de la isla (portada, texto, ondas y hora/ping).
      // -----------------------------------------------------------------------
      DrawSectionDivider(cd, rowX, curY, colW, T("CLOUD MUSIC"), theme, alpha);
      curY += 22.0f;
      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "dimus_on", T("Integrar con Cloud Music"),
                         T("la pista suena dentro de la isla"), &s.musicIslandEnabled,
                         (ImWchar)0xf025, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "dimus_cover", T("Portada del album"),
                         T("la caratula reemplaza al icono"), &s.musicIslandCover,
                         (ImWchar)0xf03e, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "dimus_title", T("Nombre de la cancion"),
                         T("el texto de la isla es solo el titulo"), &s.musicIslandShowTitle,
                         (ImWchar)0xf02d, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "dimus_prog", T("Barra de progreso"),
                         T("el avance de la pista al pie de la isla"),
                         &s.musicIslandProgress, (ImWchar)0xf0c9, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      DrawSheetSwitchRow(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 44.0f),
                         "dimus_clock", T("Ocultar hora y ping"),
                         T("mientras la actividad de musica esta activa"),
                         &s.musicIslandHideClock, (ImWchar)0xf017, theme, alpha, dt);
      curY += 44.0f + 6.0f;
      {
        const char* waveNames[2] = { T("Barras EQ"), T("Nota") };
        DrawSegmentedCard(cd, ImVec2(rowX, curY), ImVec2(rowX + colW, curY + 64.0f),
                          "dimus_waves", T("Ondas de musica"), &s.musicIslandStyle,
                          waveNames, 2, theme, alpha, dt);
        curY += 64.0f + 12.0f;
      }

      // Interactive Test Button for 2 Live Activities
      {
        const ImVec2 test0(rowX, curY);
        const float testH = 40.0f;
        const ImVec2 test1(rowX + colW, curY + testH);
        ImGui::SetCursorScreenPos(test0);
        ImGui::InvisibleButton("##sheet_test_btn", ImVec2(colW, testH));
        const bool testHov = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(0)) {
          static int s_testSeq = 0;
          const char* titles[] = { "KillAura", "Velocity", "Speed", "Freecam", "Scaffold", "AutoClicker" };
          const char* msgs[] = { "Enabled · 14 CPS", "Reduced to 85%", "Speed 112% Active", "Freecam Enabled", "Scaffold Placed", "AutoClicker Active" };
          const HUD::ToastKind kinds[] = { HUD::ToastKind::Enabled, HUD::ToastKind::Enabled, HUD::ToastKind::Enabled, HUD::ToastKind::Disabled, HUD::ToastKind::Enabled, HUD::ToastKind::Enabled };

          const int idx1 = s_testSeq % 6;
          const int idx2 = (s_testSeq + 1) % 6;
          s_testSeq += 2;

          HUD::Notify(titles[idx1], msgs[idx1], 4.0f, kinds[idx1]);
          HUD::Notify(titles[idx2], msgs[idx2], 4.0f, kinds[idx2]);
          Sound::Play(Sound::Kind::Toggle);
        }

        static float s_testAnim = 0.0f;
        s_testAnim += ((testHov ? 1.0f : 0.0f) - s_testAnim) * (std::min)(1.0f, dt * 14.0f);
        const float the = Smooth01(s_testAnim);

        cd->AddRectFilled(test0, test1, FadeCol(Visual::Nav(theme, alpha), 0.16f + 0.18f * the), 8.0f);
        cd->AddRect(test0, test1, FadeCol(Visual::Nav(theme, alpha), 0.50f + 0.40f * the), 8.0f, 1.2f, 0);

        const ImVec2 tIconC(test0.x + 22.0f, (test0.y + test1.y) * 0.5f);
        if (fontIcon) {
          Visual::DrawIconGlyph(cd, fontIcon, (ImWchar)0xf0f3, tIconC, 14.0f,
                                Visual::OnNav(C32(255, 255, 255, (int)(250 * alpha))), 0.0f);
        }
        DrawTxt(cd, fontBold, kFontBoldSz, ImVec2(test0.x + 40.0f, (test0.y + test1.y - kFontBoldSz) * 0.5f),
                Visual::OnNav(C32(255, 255, 255, (int)(250 * alpha))), T("Trigger Dual Live Activities Test"));
        curY += testH + 16.0f;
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

} // namespace DynamicIsland
} // namespace Render
