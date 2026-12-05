#pragma once

#include "imgui.h"
#include "Render/VisualSystem.h"
#include "Render/ThemeMode.h"

// ---------------------------------------------------------------------------
// SHEET UI — widgets compartidos de las sheets laterales 2026-04-10.
//
// La sheet del Dynamic Island nacio con estos helpers estaticos dentro de su
// propio .cpp; la sheet de Cloud Music (VISUAL SETTINGS) usa EXACTAMENTE la
// misma familia visual (tarjetas SUB_CARD, carriles hundidos, switches 34x19,
// filas radio), asi que los widgets viven aqui y las dos sheets los comparten
// en vez de duplicarlos.
//
// `ConsumeDirty()` centraliza el aviso de "hay cambios sin guardar": cada
// widget lo levanta al cambiar un valor y cada sheet decide cuando persistir
// (la del Dynamic Island fuerza un Config::Save al cerrar).
// ---------------------------------------------------------------------------

namespace Render {
namespace SheetUI {

// ---------------------------------------------------------------------------
// Colores de tarjeta y medidas tipograficas de las sheets. Macros (no
// constantes): se reevaluan por uso para que el modo claro no herede literales
// oscuros congelados al cargar el DLL.
// ---------------------------------------------------------------------------
#define SUB_CARD       C32(22, 24, 28, 255)
#define SUB_CARD_HOV   C32(33, 35, 41, 255)
#define SUB_EDGE       C32(255, 255, 255, 14)
#define SUB_EDGE_HOV   C32(255, 255, 255, 34)
#define SUB_TRACK      C32(14, 15, 18, 255)
#define SUB_TRACK_EDGE C32(255, 255, 255, 18)

constexpr float kFontLogoSz  = 18.0f;
constexpr float kFontBoldSz  = 14.0f;
constexpr float kFontSmallSz = 11.0f;
constexpr float kFontMonoSz  = 11.0f;

// Texto con fuente opcional (AddText tipado o el default de ImGui).
void DrawTxt(ImDrawList* draw, ImFont* font, float fontSize, const ImVec2& pos, ImU32 col, const char* text);

// Ancho de un texto caracter a caracter con tracking adicional (px).
float CalcTrackedWidth(const char* text, float tracking);

// Texto "sticker" con outline, caracter a caracter y con tracking. Es el
// tratamiento del titulo de las cabeceras de las sheets.
void DrawTrackedOutlinedText(ImDrawList* d, ImVec2 pos, const char* text,
                             ImU32 fill, ImU32 outline, int r, float tracking);

// Divisor de seccion: tick de accion vertical + titulo en mono con tracking +
// regla gradiente que nace tras el texto.
void DrawSectionDivider(ImDrawList* draw, float x, float y, float w, const char* title,
                        const Visual::Theme& theme, float alpha);

// Fila interruptor (tarjeta SUB_CARD + switch 34x19 del lenguaje de subconfigs).
// Devuelve true si el valor cambio este frame.
bool DrawSheetSwitchRow(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                        const char* id, const char* label, const char* desc,
                        bool* value, ImWchar faIcon, const Visual::Theme& theme, float alpha, float dt);

// Fila TOGGLE (boton grande, NO switch): queda iluminada con el acento del
// tema mientras esta activa y lleva un chip ACTIVO/FIJO a la derecha. Es el
// lenguaje del boton "MOVER HUD" del navbar dentro de una sheet.
// Devuelve true si el valor cambio este frame.
bool DrawSheetToggleRow(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                        const char* id, const char* label, ImWchar faIcon,
                        bool* value, const Visual::Theme& theme, float alpha, float dt);

// Fila SLIDER (tarjeta con etiqueta, valor formateado y carril arrastrable).
// Devuelve true si el valor cambio este frame.
bool DrawSheetSliderRow(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                        const char* id, const char* label, float* value,
                        float vmin, float vmax, const char* fmt,
                        const Visual::Theme& theme, float alpha, float dt);

// Cabecera de DROPDOWN: tarjeta clicable con icono, etiqueta y chevron que
// gira; alterna *open en el clic (con sonido Open/Close). El contenido lo
// recorta/animа el llamante con el estado devuelto. Devuelve true al clic.
bool DrawSheetCollapseHeader(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                             const char* id, const char* label, ImWchar faIcon,
                             bool* open, const Visual::Theme& theme, float alpha, float dt);

// Tarjeta con carril segmentado (grupo de botones de las subconfigs).
bool DrawSegmentedCard(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                       const char* id, const char* label, int* pSelected,
                       const char* const items[], int itemCount,
                       const Visual::Theme& theme, float alpha, float dt);

// Tarjeta con filas radio (titulo + descripcion + punto de seleccion).
struct RadioOpt {
  const char* title;
  const char* desc;
};
bool DrawRadioGroupCard(ImDrawList* draw, const ImVec2& r0, const ImVec2& r1,
                        const char* id, const char* label, int* pSelected,
                        const RadioOpt opts[], int optCount,
                        const Visual::Theme& theme, float alpha, float dt);

// Cambios sin guardar: los widgets lo levantan; la sheet lo consume.
bool ConsumeDirty();

} // namespace SheetUI
} // namespace Render
