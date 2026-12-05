#include "Render/SheetUI.h"
#include "Render/Menu.h"
#include "Util/Sound.h"
#include "Util/I18n.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>

namespace Render {
namespace SheetUI {

// Cambios sin guardar de los widgets de sheet (lo consume la sheet activa).
static bool s_dirty = false;
bool ConsumeDirty() {
  const bool d = s_dirty;
  s_dirty = false;
  return d;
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

void DrawTxt(ImDrawList* draw, ImFont* font, float fontSize, const ImVec2& pos, ImU32 col, const char* text) {
  if (!draw || !text || !text[0]) return;
  if (font) draw->AddText(font, fontSize, pos, col, text);
  else draw->AddText(pos, col, text);
}

float CalcTrackedWidth(const char* text, float tracking) {
  if (!text) return 0.0f;
  float w = 0.0f;
  int n = 0;
  for (const char* p = text; *p; p++, n++) {
    char b[2] = { *p, 0 };
    w += ImGui::CalcTextSize(b).x;
  }
  if (n > 1) w += tracking * (float)(n - 1);
  return w;
}

void DrawTrackedOutlinedText(ImDrawList* d, ImVec2 pos, const char* text,
                                    ImU32 fill, ImU32 outline, int r, float tracking) {
  if (!d || !text) return;
  if (r < 1) r = 1;
  if (r > 2) r = 2;
  const ImU32 edge = Visual::OutlineFor(fill, outline);
  float x = pos.x;
  for (const char* p = text; *p; p++) {
    char b[2] = { *p, 0 };
    const float cw = ImGui::CalcTextSize(b).x;
    for (int oy = -r; oy <= r; oy++) {
      for (int ox = -r; ox <= r; ox++) {
        if (!ox && !oy) continue;
        d->AddText(ImVec2(x + (float)ox, pos.y + (float)oy), edge, b);
      }
    }
    d->AddText(ImVec2(x, pos.y), fill, b);
    d->AddText(ImVec2(x + 1.0f, pos.y), fill, b);
    x += cw + tracking;
  }
}

void DrawSectionDivider(ImDrawList* draw, float x, float y, float w, const char* title, const Visual::Theme& theme, float alpha) {
  // Tick de acción vertical 2x11 con redondeo y color del tema
  const ImU32 tickCol = Visual::Nav(theme, alpha);
  draw->AddRectFilled(ImVec2(x, y + 2.0f), ImVec2(x + 2.5f, y + 13.0f), tickCol, 1.0f);

  ImFont* fMono = MonoFont() ? MonoFont() : ImGui::GetFont();
  const float textX = x + 10.0f;
  const float textY = y + 1.0f;
  const ImU32 textCol = C32(156, 163, 175, (int)(230 * alpha));

  // Título en mayúsculas con espaciado (tracking 0.5px)
  float curX = textX;
  if (fMono) {
    for (const char* p = title; *p; ++p) {
      char cStr[2] = { *p, 0 };
      DrawTxt(draw, fMono, kFontMonoSz, ImVec2(curX, textY), textCol, cStr);
      curX += fMono->CalcTextSizeA(kFontMonoSz, FLT_MAX, 0.0f, cStr).x + 0.5f;
    }
  }

  // Regla gradiente que nace tras el texto y se desvanece suavemente a la derecha
  const float lineX0 = curX + 10.0f;
  const float lineX1 = x + w;
  if (lineX1 > lineX0) {
    const ImU32 colLeft = FadeCol(Visual::Accent(theme), 110.0f * alpha / 255.0f);
    const ImU32 colRight = FadeCol(Visual::Accent(theme), 0.0f);
    draw->AddRectFilledMultiColor(ImVec2(lineX0, y + 6.0f), ImVec2(lineX1, y + 7.0f),
                                  colLeft, colRight, colRight, colLeft);
  }
}

bool DrawSheetSwitchRow(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                              const char* id, const char* label, const char* desc,
                              bool* value, ImWchar faIcon, const Visual::Theme& theme, float alpha, float dt) {
  const ImVec2 rowSz(r1.x - r0.x, r1.y - r0.y);
  ImGui::SetCursorScreenPos(r0);
  ImGui::InvisibleButton(id, rowSz);
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked(0);

  if (clicked) {
    *value = !(*value);
    Sound::Play(Sound::Kind::Toggle);
    s_dirty = true;
  }

  static std::unordered_map<std::string, float> s_hovers;
  static std::unordered_map<std::string, float> s_thumbs;
  float& he = s_hovers[id];
  const float wantH = hovered ? 1.0f : 0.0f;
  he += (wantH - he) * (std::min)(1.0f, dt * 14.0f);
  const float hte = Smooth01(he);

  float& te = s_thumbs[id];
  const float wantT = *value ? 1.0f : 0.0f;
  te += (wantT - te) * (std::min)(1.0f, dt * 16.0f);
  const float kte = Smooth01(te);

  // Tarjeta contenedor: exactamente como SUB_CARD de Menu.cpp
  const ImU32 cardBg = Visual::LerpRgb(SUB_CARD, SUB_CARD_HOV, hte, alpha);
  const ImU32 cardEdge = Visual::LerpRgb(SUB_EDGE, SUB_EDGE_HOV, hte, alpha);
  draw->AddRectFilled(r0, r1, cardBg, 8.0f);
  draw->AddRect(r0, r1, cardEdge, 8.0f, 1.0f, 0);

  // Bevel cut highlight en filo superior
  const float bc = Visual::BevelCut(8.0f);
  draw->AddLine(ImVec2(r0.x + bc, r0.y + 0.5f), ImVec2(r1.x - bc, r0.y + 0.5f),
                C32(255, 255, 255, (int)((9 + 11 * hte) * alpha)), 1.0f);

  const float midY = (r0.y + r1.y) * 0.5f;

  ImFont* fIcon = IconFont();
  if (fIcon && faIcon != 0) {
    const ImU32 iconCol = FadeCol(*value ? Visual::Accent(theme) : C32(180, 185, 195, 255), (0.75f + 0.25f * hte) * alpha);
    Visual::DrawIconGlyph(draw, fIcon, faIcon, ImVec2(r0.x + 20.0f, midY), 14.0f, iconCol, 0.0f);
  }

  ImFont* fBold = BoldFont() ? BoldFont() : ImGui::GetFont();
  ImFont* fSmall = SmallFont() ? SmallFont() : ImGui::GetFont();

  const float textX = (faIcon != 0) ? (r0.x + 40.0f) : (r0.x + 14.0f);
  const ImU32 titleCol = *value ? C32(255, 255, 255, (int)(255 * alpha))
                                : C32(215, 220, 228, (int)((200 + 45 * hte) * alpha));
  const ImU32 descCol = C32(140, 146, 158, (int)((175 + 40 * hte) * alpha));

  if (desc && desc[0]) {
    DrawTxt(draw, fBold, kFontBoldSz, ImVec2(textX, r0.y + 6.0f), titleCol, label);
    DrawTxt(draw, fSmall, kFontSmallSz, ImVec2(textX, r0.y + 24.0f), descCol, desc);
  } else {
    DrawTxt(draw, fBold, kFontBoldSz, ImVec2(textX, midY - kFontBoldSz * 0.5f), titleCol, label);
  }

  // Switch estilo subconfigs (34x19)
  const float swW = 34.0f;
  const float swH = 19.0f;
  const ImVec2 sw0(r1.x - swW - 14.0f, midY - swH * 0.5f);
  const ImVec2 sw1(sw0.x + swW, sw0.y + swH);

  // Outer glow en estado activo
  if (kte > 0.01f && theme.glow > 0.01f) {
    Visual::OuterGlow(draw, sw0, sw1, 9.0f,
                      WithA(Visual::Nav(theme), (int)(80 * kte * theme.glow * alpha)), 1.0f, 3.5f);
  }

  draw->AddRectFilled(sw0, sw1, SUB_TRACK, swH * 0.5f);
  draw->AddRect(sw0, sw1, SUB_TRACK_EDGE, swH * 0.5f, 1.0f, 0);

  if (kte > 0.001f) {
    draw->AddRectFilled(sw0, sw1, Visual::Nav(theme, alpha * kte), swH * 0.5f);
    draw->AddRect(sw0, sw1, C32(0, 0, 0, (int)(130 * kte * alpha)), swH * 0.5f, 1.0f, 0);
    draw->AddLine(ImVec2(sw0.x + 4.0f, sw0.y + 0.5f), ImVec2(sw1.x - 4.0f, sw0.y + 0.5f),
                  C32(255, 255, 255, (int)(105 * kte * alpha)), 1.0f);
  }

  const float thumbR = 5.6f;
  const float offX = sw0.x + 3.5f + thumbR;
  const float onX = sw0.x + swW - 3.5f - thumbR;
  const float thumbX = offX + (onX - offX) * kte;
  const float thumbY = sw0.y + swH * 0.5f;

  draw->AddCircleFilled(ImVec2(thumbX + 0.5f, thumbY + 1.2f), thumbR,
                        C32(0, 0, 0, (int)((80 * kte + 50 * (1.0f - kte)) * alpha)));
  const int thmCol = (int)(180.0f + 75.0f * kte);
  draw->AddCircleFilled(ImVec2(thumbX, thumbY), thumbR, C32(thmCol, thmCol, thmCol, (int)(255 * alpha)));
  draw->AddCircleFilled(ImVec2(thumbX - 1.2f, thumbY - 1.2f), 1.5f, C32(255, 255, 255, (int)(180 * alpha)));

  return clicked;
}

bool DrawSheetToggleRow(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                        const char* id, const char* label, ImWchar faIcon,
                        bool* value, const Visual::Theme& theme, float alpha, float dt) {
  const ImVec2 rowSz(r1.x - r0.x, r1.y - r0.y);
  ImGui::SetCursorScreenPos(r0);
  ImGui::InvisibleButton(id, rowSz);
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked(0);
  if (clicked) {
    *value = !(*value);
    Sound::Play(Sound::Kind::Toggle);
    s_dirty = true;
  }

  static std::unordered_map<std::string, float> s_hovers;
  static std::unordered_map<std::string, float> s_ons;
  float& he = s_hovers[id];
  he += ((hovered ? 1.0f : 0.0f) - he) * (std::min)(1.0f, dt * 14.0f);
  const float hte = Smooth01(he);
  float& oe = s_ons[id];
  oe += ((*value ? 1.0f : 0.0f) - oe) * (std::min)(1.0f, dt * 15.0f);
  const float ote = Smooth01(oe);

  const float midY = (r0.y + r1.y) * 0.5f;

  // Placa base del vocabulario de sheets + relleno del tema que crece con el
  // estado: la lectura es la de un BOTON que queda iluminado (navbar), no la
  // de un switch.
  draw->AddRectFilled(r0, r1, Visual::LerpRgb(SUB_CARD, SUB_CARD_HOV, hte, alpha), 8.0f);
  const float fill = 0.10f + 0.12f * hte + 0.22f * ote;
  draw->AddRectFilled(r0, r1, FadeCol(Visual::Nav(theme), fill * alpha), 8.0f);
  if (ote > 0.01f && theme.glow > 0.01f) {
    Visual::OuterGlow(draw, r0, r1, 8.0f,
                      WithA(Visual::Nav(theme), (int)(95 * ote * theme.glow * alpha)), 1.0f, 4.5f);
  }
  draw->AddRect(r0, r1, FadeCol(Visual::Nav(theme), (0.32f + 0.45f * ote + 0.25f * hte) * alpha),
                8.0f, 1.2f, 0);
  const float bc = Visual::BevelCut(8.0f);
  draw->AddLine(ImVec2(r0.x + bc, r0.y + 0.5f), ImVec2(r1.x - bc, r0.y + 0.5f),
                C32(255, 255, 255, (int)((10 + 12 * hte + 12 * ote) * alpha)), 1.0f);

  // Icono + etiqueta (tinta encima del relleno del tema = OnNav).
  const ImU32 ink = Visual::OnNav(C32(255, 255, 255, (int)((235 + 20 * ote) * alpha)));
  ImFont* fIcon = IconFont();
  if (fIcon && faIcon != 0) {
    Visual::DrawIconGlyph(draw, fIcon, faIcon, ImVec2(r0.x + 20.0f, midY), 14.0f, ink, 0.0f);
  }
  ImFont* fBold = BoldFont() ? BoldFont() : ImGui::GetFont();
  DrawTxt(draw, fBold, kFontBoldSz, ImVec2(r0.x + 40.0f, floorf(midY - kFontBoldSz * 0.5f)),
          ink, label);

  // Chip de estado a la derecha: ACTIVO (relleno del tema) / FIJO (hundido).
  ImFont* fSmall = SmallFont() ? SmallFont() : ImGui::GetFont();
  const char* st = *value ? T("ACTIVO") : T("FIJO");
  const float stW = fSmall->CalcTextSizeA(kFontSmallSz, FLT_MAX, 0.0f, st).x;
  const float cw = stW + 18.0f;
  const float ch = 20.0f;
  const ImVec2 c0(r1.x - cw - 12.0f, floorf(midY - ch * 0.5f));
  const ImVec2 c1(c0.x + cw, c0.y + ch);
  draw->AddRectFilled(c0, c1, Visual::LerpRgb(SUB_TRACK, Visual::NavAt(theme, 0.9f), ote, alpha),
                      ch * 0.5f);
  draw->AddRect(c0, c1, FadeCol(Visual::Nav(theme), (0.25f + 0.55f * ote) * alpha), ch * 0.5f,
                1.0f, 0);
  const ImU32 stInk = Visual::LerpRgb(C32(150, 156, 168, 255),
                                      Visual::OnNav(C32(255, 255, 255, 255)), ote, alpha);
  DrawTxt(draw, fSmall, kFontSmallSz,
          ImVec2(floorf(c0.x + (cw - stW) * 0.5f), floorf(c0.y + (ch - kFontSmallSz) * 0.5f)),
          stInk, st);
  return clicked;
}

bool DrawSheetSliderRow(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                        const char* id, const char* label, float* value,
                        float vmin, float vmax, const char* fmt,
                        const Visual::Theme& theme, float alpha, float dt) {
  if (!value || vmax <= vmin || !fmt) return false;
  bool changed = false;

  static std::unordered_map<std::string, float> s_hovers;
  float& he = s_hovers[id];
  const bool cardHov = ImGui::IsMouseHoveringRect(r0, r1);
  he += ((cardHov ? 1.0f : 0.0f) - he) * (std::min)(1.0f, dt * 14.0f);
  const float hte = Smooth01(he);

  // Tarjeta del vocabulario de sheets.
  draw->AddRectFilled(r0, r1, Visual::LerpRgb(SUB_CARD, SUB_CARD_HOV, hte, alpha), 8.0f);
  draw->AddRect(r0, r1, Visual::LerpRgb(SUB_EDGE, SUB_EDGE_HOV, hte, alpha), 8.0f, 1.0f, 0);
  const float bc = Visual::BevelCut(8.0f);
  draw->AddLine(ImVec2(r0.x + bc, r0.y + 0.5f), ImVec2(r1.x - bc, r0.y + 0.5f),
                C32(255, 255, 255, (int)((9 + 11 * hte) * alpha)), 1.0f);

  // Etiqueta (izquierda) + valor formateado (derecha).
  ImFont* fBold = BoldFont() ? BoldFont() : ImGui::GetFont();
  ImFont* fSmall = SmallFont() ? SmallFont() : ImGui::GetFont();
  DrawTxt(draw, fBold, kFontBoldSz, ImVec2(r0.x + 14.0f, r0.y + 7.0f),
          C32(240, 244, 248, (int)(245 * alpha)), label);
  char vbuf[48];
  snprintf(vbuf, sizeof(vbuf), fmt, *value);
  const float vw = fSmall->CalcTextSizeA(kFontSmallSz, FLT_MAX, 0.0f, vbuf).x;
  DrawTxt(draw, fSmall, kFontSmallSz, ImVec2(r1.x - 14.0f - vw, r0.y + 9.0f),
          C32(160, 166, 178, (int)(230 * alpha)), vbuf);

  // Carril arrastrable (abajo): clic o arrastre fijan el valor.
  const float trX0 = r0.x + 14.0f;
  const float trX1 = r1.x - 14.0f;
  const float trW = trX1 - trX0;
  const float trH = 6.0f;
  const float trY = r1.y - 15.0f;
  ImGui::SetCursorScreenPos(ImVec2(trX0 - 6.0f, trY - 10.0f));
  ImGui::InvisibleButton(id, ImVec2(trW + 12.0f, trH + 20.0f));
  const bool hov = ImGui::IsItemHovered();
  const bool act = ImGui::IsItemActive();
  if (hov) Sound::Hover(id);
  if (act) {
    float t = (ImGui::GetIO().MousePos.x - trX0) / (std::max)(1.0f, trW);
    t = (std::max)(0.0f, (std::min)(1.0f, t));
    const float nv = vmin + t * (vmax - vmin);
    if ((std::fabs)(nv - *value) > 0.0005f) {
      *value = nv;
      changed = true;
      s_dirty = true;
    }
  }
  if (ImGui::IsItemDeactivated()) Sound::Play(Sound::Kind::Toggle);

  const float t = (std::max)(0.0f, (std::min)(1.0f, (*value - vmin) / (vmax - vmin)));
  const ImVec2 t0(trX0, trY);
  const ImVec2 t1(trX1, trY + trH);
  draw->AddRectFilled(t0, t1, SUB_TRACK, trH * 0.5f);
  draw->AddRect(t0, t1, SUB_TRACK_EDGE, trH * 0.5f, 1.0f, 0);
  if (t > 0.001f) {
    const ImVec2 f1(trX0 + trW * t, trY + trH);
    const float fa = (0.72f + 0.28f * hte) * alpha;
    Visual::FillGradient(draw, t0, f1, trH * 0.5f, FadeCol(Visual::NavAt(theme, 0.0f), fa),
                         FadeCol(Visual::NavAt(theme, 1.0f), fa), 0.0f);
  }
  const float headX = trX0 + trW * t;
  const float headR = 5.0f + (act ? 1.6f : (hov ? 1.0f : 0.0f));
  draw->AddCircleFilled(ImVec2(headX, trY + trH * 0.5f), headR + 2.6f,
                        WithA(Visual::Nav(theme), (int)(42 * alpha)), 16);
  draw->AddCircleFilled(ImVec2(headX, trY + trH * 0.5f), headR,
                        C32(245, 248, 252, (int)(250 * alpha)), 16);
  return changed;
}

bool DrawSheetCollapseHeader(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                             const char* id, const char* label, ImWchar faIcon,
                             bool* open, const Visual::Theme& theme, float alpha, float dt) {
  const ImVec2 rowSz(r1.x - r0.x, r1.y - r0.y);
  ImGui::SetCursorScreenPos(r0);
  ImGui::InvisibleButton(id, rowSz);
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked(0);
  if (clicked) {
    *open = !(*open);
    Sound::Play(*open ? Sound::Kind::Open : Sound::Kind::Close);
    s_dirty = true;
  }

  static std::unordered_map<std::string, float> s_hovers;
  static std::unordered_map<std::string, float> s_opens;
  float& he = s_hovers[id];
  he += ((hovered ? 1.0f : 0.0f) - he) * (std::min)(1.0f, dt * 14.0f);
  const float hte = Smooth01(he);
  float& oe = s_opens[id];
  oe += ((*open ? 1.0f : 0.0f) - oe) * (std::min)(1.0f, dt * 14.0f);
  const float ote = Smooth01(oe);

  draw->AddRectFilled(r0, r1, Visual::LerpRgb(SUB_CARD, SUB_CARD_HOV, hte, alpha), 8.0f);
  draw->AddRect(r0, r1, Visual::LerpRgb(SUB_EDGE, SUB_EDGE_HOV, hte, alpha), 8.0f, 1.0f, 0);
  const float bc = Visual::BevelCut(8.0f);
  draw->AddLine(ImVec2(r0.x + bc, r0.y + 0.5f), ImVec2(r1.x - bc, r0.y + 0.5f),
                C32(255, 255, 255, (int)((9 + 11 * hte) * alpha)), 1.0f);

  const float midY = (r0.y + r1.y) * 0.5f;
  ImFont* fIcon = IconFont();
  if (fIcon && faIcon != 0) {
    Visual::DrawIconGlyph(draw, fIcon, faIcon, ImVec2(r0.x + 20.0f, midY), 14.0f,
                          FadeCol(Visual::Nav(theme), (0.75f + 0.25f * hte) * alpha), 0.0f);
  }
  ImFont* fBold = BoldFont() ? BoldFont() : ImGui::GetFont();
  DrawTxt(draw, fBold, kFontBoldSz, ImVec2(r0.x + 40.0f, floorf(midY - kFontBoldSz * 0.5f)),
          C32(240, 244, 248, (int)(245 * alpha)), label);

  // Chevron: abierto = hacia abajo, cerrado = hacia la derecha (giro animado).
  if (fIcon) {
    Visual::DrawIconGlyph(draw, fIcon, (ImWchar)0xf078, ImVec2(r1.x - 22.0f, midY), 12.0f,
                          C32(150, 156, 168, (int)((165 + 65 * hte) * alpha)),
                          -90.0f * (1.0f - ote));
  }
  return clicked;
}

bool DrawSegmentedCard(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                              const char* id, const char* label, int* pSelected,
                              const char* const items[], int itemCount,
                              const Visual::Theme& theme, float alpha, float dt) {
  if (!pSelected || itemCount <= 0) return false;
  bool changed = false;

  static std::unordered_map<std::string, float> s_cardHovers;
  float& ch = s_cardHovers[id];
  const bool cardHov = ImGui::IsMouseHoveringRect(r0, r1);
  ch += ((cardHov ? 1.0f : 0.0f) - ch) * (std::min)(1.0f, dt * 14.0f);
  const float chte = Smooth01(ch);

  // Card container
  const ImU32 cardBg = Visual::LerpRgb(SUB_CARD, SUB_CARD_HOV, chte, alpha);
  const ImU32 cardEdge = Visual::LerpRgb(SUB_EDGE, SUB_EDGE_HOV, chte, alpha);
  draw->AddRectFilled(r0, r1, cardBg, 8.0f);
  draw->AddRect(r0, r1, cardEdge, 8.0f, 1.0f, 0);

  const float bc = Visual::BevelCut(8.0f);
  draw->AddLine(ImVec2(r0.x + bc, r0.y + 0.5f), ImVec2(r1.x - bc, r0.y + 0.5f),
                C32(255, 255, 255, (int)((9 + 11 * chte) * alpha)), 1.0f);

  ImFont* fBold = BoldFont() ? BoldFont() : ImGui::GetFont();
  ImFont* fSmall = SmallFont() ? SmallFont() : ImGui::GetFont();

  // Etiqueta en la parte superior
  DrawTxt(draw, fBold, kFontBoldSz, ImVec2(r0.x + 14.0f, r0.y + 8.0f),
          C32(240, 244, 248, (int)(245 * alpha)), label);

  // Carril hundido para los segmentos
  const float padX = 10.0f;
  const float barH = 28.0f;
  const float barY = r1.y - barH - 8.0f;
  const float barW = (r1.x - r0.x) - padX * 2.0f;
  const ImVec2 bar0(r0.x + padX, barY);
  const ImVec2 bar1(bar0.x + barW, barY + barH);

  draw->AddRectFilled(bar0, bar1, SUB_TRACK, 7.0f);
  draw->AddRect(bar0, bar1, SUB_TRACK_EDGE, 7.0f, 1.0f, 0);

  const float segW = barW / (float)itemCount;
  for (int i = 0; i < itemCount; i++) {
    const ImVec2 s0(bar0.x + (float)i * segW, bar0.y);
    const ImVec2 s1(s0.x + segW, bar0.y + barH);

    char segBtnId[64];
    snprintf(segBtnId, sizeof(segBtnId), "##seg_%s_%d", id, i);
    ImGui::SetCursorScreenPos(s0);
    ImGui::InvisibleButton(segBtnId, ImVec2(segW, barH));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) Sound::Hover(segBtnId);
    if (ImGui::IsItemClicked(0)) {
      if (*pSelected != i) {
        *pSelected = i;
        changed = true;
        s_dirty = true;
        Sound::Play(Sound::Kind::Click);
      }
    }

    const bool isSel = (*pSelected == i);
    char animKey[64];
    snprintf(animKey, sizeof(animKey), "%s_%d", id, i);
    static std::unordered_map<std::string, float> s_segHovers;
    float& sh = s_segHovers[animKey];
    sh += (((hovered && !isSel) ? 1.0f : 0.0f) - sh) * (std::min)(1.0f, dt * 14.0f);
    const float shte = Smooth01(sh);

    if (isSel) {
      const ImVec2 p0(s0.x + 2.0f, s0.y + 2.0f);
      const ImVec2 p1(s1.x - 2.0f, s1.y - 2.0f);
      if (theme.glow > 0.01f) {
        Visual::OuterGlow(draw, p0, p1, 5.0f,
                          WithA(Visual::Nav(theme), (int)(65 * theme.glow * alpha)), 1.0f, 3.0f);
      }
      draw->AddRectFilled(p0, p1, Visual::Nav(theme, alpha), 6.0f);
      draw->AddRect(p0, p1, C32(0, 0, 0, (int)(130 * alpha)), 6.0f, 1.0f, 0);
      draw->AddLine(ImVec2(p0.x + 3.0f, p0.y + 0.5f), ImVec2(p1.x - 3.0f, p0.y + 0.5f),
                    C32(255, 255, 255, (int)(95 * alpha)), 1.0f);
    } else if (shte > 0.01f) {
      draw->AddRectFilled(ImVec2(s0.x + 2.0f, s0.y + 2.0f), ImVec2(s1.x - 2.0f, s1.y - 2.0f),
                          C32(255, 255, 255, (int)(16 * shte * alpha)), 6.0f);
    }

    ImVec2 txtSz = fSmall->CalcTextSizeA(kFontSmallSz, FLT_MAX, 0.0f, items[i]);
    ImVec2 txtPos(s0.x + (segW - txtSz.x) * 0.5f, s0.y + (barH - txtSz.y) * 0.5f);
    const ImU32 txtCol = isSel ? Visual::OnNav(C32(255, 255, 255, (int)(255 * alpha)))
                               : (hovered ? C32(220, 225, 235, (int)(240 * alpha)) : C32(150, 156, 166, (int)(210 * alpha)));
    DrawTxt(draw, fSmall, kFontSmallSz, txtPos, txtCol, items[i]);
  }

  return changed;
}


bool DrawRadioGroupCard(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                              const char* id, const char* label, int* pSelected,
                              const RadioOpt opts[], int optCount,
                              const Visual::Theme& theme, float alpha, float dt) {
  if (!pSelected || optCount <= 0) return false;
  bool changed = false;

  static std::unordered_map<std::string, float> s_cardHovers;
  float& ch = s_cardHovers[id];
  const bool cardHov = ImGui::IsMouseHoveringRect(r0, r1);
  ch += ((cardHov ? 1.0f : 0.0f) - ch) * (std::min)(1.0f, dt * 14.0f);
  const float chte = Smooth01(ch);

  // Card container
  const ImU32 cardBg = Visual::LerpRgb(SUB_CARD, SUB_CARD_HOV, chte, alpha);
  const ImU32 cardEdge = Visual::LerpRgb(SUB_EDGE, SUB_EDGE_HOV, chte, alpha);
  draw->AddRectFilled(r0, r1, cardBg, 8.0f);
  draw->AddRect(r0, r1, cardEdge, 8.0f, 1.0f, 0);

  const float bc = Visual::BevelCut(8.0f);
  draw->AddLine(ImVec2(r0.x + bc, r0.y + 0.5f), ImVec2(r1.x - bc, r0.y + 0.5f),
                C32(255, 255, 255, (int)((9 + 11 * chte) * alpha)), 1.0f);

  ImFont* fBold = BoldFont() ? BoldFont() : ImGui::GetFont();
  ImFont* fSmall = SmallFont() ? SmallFont() : ImGui::GetFont();

  // Etiqueta de la cabecera
  DrawTxt(draw, fBold, kFontBoldSz, ImVec2(r0.x + 14.0f, r0.y + 8.0f),
          C32(240, 244, 248, (int)(245 * alpha)), label);

  const float rowH = 30.0f;
  float optY = r0.y + 30.0f;

  for (int i = 0; i < optCount; i++) {
    const ImVec2 o0(r0.x + 10.0f, optY);
    const ImVec2 o1(r1.x - 10.0f, optY + rowH);

    char optBtnId[64];
    snprintf(optBtnId, sizeof(optBtnId), "##rad_%s_%d", id, i);
    ImGui::SetCursorScreenPos(o0);
    ImGui::InvisibleButton(optBtnId, ImVec2(o1.x - o0.x, rowH));
    const bool hovered = ImGui::IsItemHovered();
    if (hovered) Sound::Hover(optBtnId);
    if (ImGui::IsItemClicked(0)) {
      if (*pSelected != i) {
        *pSelected = i;
        changed = true;
        s_dirty = true;
        Sound::Play(Sound::Kind::Toggle);
      }
    }

    const bool isSel = (*pSelected == i);
    char animKey[64];
    snprintf(animKey, sizeof(animKey), "%s_%d", id, i);
    static std::unordered_map<std::string, float> s_optHovers;
    float& oh = s_optHovers[animKey];
    oh += ((hovered ? 1.0f : 0.0f) - oh) * (std::min)(1.0f, dt * 14.0f);
    const float ohte = Smooth01(oh);

    if (ohte > 0.01f) {
      draw->AddRectFilled(o0, o1, C32(255, 255, 255, (int)(12 * ohte * alpha)), 5.0f);
    }

    const float midY = (o0.y + o1.y) * 0.5f;
    const ImVec2 dotC(o0.x + 12.0f, midY);

    // Círculo radio
    if (isSel) {
      draw->AddCircleFilled(dotC, 6.0f, Visual::Nav(theme, alpha), 18);
      draw->AddCircleFilled(dotC, 2.4f, C32(255, 255, 255, (int)(255 * alpha)), 12);
    } else {
      draw->AddCircleFilled(dotC, 6.0f, SUB_TRACK, 18);
      draw->AddCircle(dotC, 6.0f, C32(255, 255, 255, (int)((30 + 35 * ohte) * alpha)), 18, 1.0f);
    }

    // Título y descripción
    const ImU32 titleCol = isSel ? C32(255, 255, 255, (int)(250 * alpha))
                                 : C32(200, 206, 216, (int)((190 + 40 * ohte) * alpha));
    DrawTxt(draw, fBold, kFontBoldSz, ImVec2(o0.x + 28.0f, midY - kFontBoldSz * 0.5f),
            titleCol, opts[i].title);

    if (opts[i].desc && opts[i].desc[0]) {
      const ImVec2 descSz = fSmall->CalcTextSizeA(kFontSmallSz, FLT_MAX, 0.0f, opts[i].desc);
      DrawTxt(draw, fSmall, kFontSmallSz, ImVec2(o1.x - descSz.x - 8.0f, midY - descSz.y * 0.5f),
              C32(130, 136, 148, (int)((180 + 35 * ohte) * alpha)), opts[i].desc);
    }

    optY += rowH + 2.0f;
  }

  return changed;
}
} // namespace SheetUI
} // namespace Render
