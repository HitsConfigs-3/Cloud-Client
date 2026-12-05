#include "Render/Menu.h"
#include "Media/Rewind.h"
#include "Render/HUD.h"
#include "Render/DynamicIsland.h"
#include "Render/MusicPlayer.h"
#include "Util/I18n.h"
#include "Util/Music.h"
#include "Client.h"
#include "Util/Config.h"
#include "Util/ModuleList.h"
#include "Modules/SlinkyCombat.h"
#include "Modules/SlinkyMovement.h"
#include "Modules/SlinkyPlayer.h"
#include "Modules/SlinkyVisual.h"
#include "Modules/SlinkyWorld.h"
#include "Modules/PlayerModules.h"
#include "Util/ModSearch.h"
#include "Util/Profile.h"
#include "Util/Http.h"
#include "Util/ProfileStore.h"
#include "Util/Sound.h"
#include "Util/Stats.h"
#include "Util/Diag.h"
#include "Render/VisualSystem.h"
#include "Render/ThemeMode.h"   // C32: traduccion de color al modo claro
#include "imgui.h"
#include "imgui_internal.h"
#include "IconsFontAwesome6.h"

#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <chrono>
#include <ctime>
#include <fstream>
#include <unordered_set>

namespace Render {

// ---------------------------------------------------------------------------
// Fuentes de la UI
// ---------------------------------------------------------------------------
static ImFont* g_titleFont = nullptr;
static ImFont* g_logoFont = nullptr;
static ImFont* g_italicFont = nullptr;
static ImFont* g_bodyFont = nullptr;
static ImFont* g_boldFont = nullptr;
static ImFont* g_smallFont = nullptr;
static ImFont* g_monoFont = nullptr;
static ImFont* g_monoBoldFont = nullptr;

void SetTitleFont(ImFont* f)     { g_titleFont = f; }
ImFont* TitleFont()              { return g_titleFont; }
void SetLogoFont(ImFont* f)      { g_logoFont = f; }
ImFont* LogoFont()               { return g_logoFont; }
void SetItalicFont(ImFont* f)    { g_italicFont = f; }
ImFont* ItalicFont()             { return g_italicFont; }
void SetBodyFont(ImFont* f)      { g_bodyFont = f; }
ImFont* BodyFont()               { return g_bodyFont; }
void SetBoldFont(ImFont* f)      { g_boldFont = f; }
ImFont* BoldFont()               { return g_boldFont; }
void SetSmallFont(ImFont* f)     { g_smallFont = f; }
ImFont* SmallFont()              { return g_smallFont; }
void SetMonoFont(ImFont* f)      { g_monoFont = f; }
ImFont* MonoFont()               { return g_monoFont; }
void SetMonoBoldFont(ImFont* f)  { g_monoBoldFont = f; }
ImFont* MonoBoldFont()           { return g_monoBoldFont; }

static ImFont* g_iconFont = nullptr;
void SetIconFont(ImFont* f)      { g_iconFont = f; }
ImFont* IconFont()               { return g_iconFont; }

static ImFont* g_headFont = nullptr;
void SetHeadFont(ImFont* f)      { g_headFont = f; }
ImFont* HeadFont()               { return g_headFont; }

// Backdrop texture (Hooks.cpp)
extern void* BackdropTexId();
extern ImVec2 BackdropPos();
extern ImVec2 BackdropSize();
extern void SetMenuRect(const ImVec2& pos, const ImVec2& size);

// ---------------------------------------------------------------------------
// Paleta cromática idéntica a preview.html
// ---------------------------------------------------------------------------
static const ImVec4 PAL_VOID       = ImVec4(0.027f, 0.031f, 0.039f, 1.00f); // #07080a
static const ImVec4 PAL_PANEL      = ImVec4(0.063f, 0.075f, 0.094f, 0.82f); // rgba(14,14,16,.82)
static const ImVec4 PAL_PANEL2     = ImVec4(0.047f, 0.055f, 0.071f, 0.95f); // #0c0e12
static const ImVec4 PAL_ELEVATED   = ImVec4(0.094f, 0.110f, 0.129f, 1.00f); // #181c21
static const ImVec4 PAL_ELEVATED2  = ImVec4(0.125f, 0.145f, 0.169f, 1.00f); // #20252b
static const ImVec4 PAL_BORDER     = ImVec4(0.165f, 0.184f, 0.212f, 1.00f); // #2a2f36
static const ImVec4 PAL_BORDERSOFT = ImVec4(0.110f, 0.125f, 0.145f, 1.00f); // #1c2025
static const ImVec4 PAL_GRAYDIM    = ImVec4(0.361f, 0.380f, 0.412f, 1.00f); // #5c6169
static const ImVec4 PAL_GRAYMID    = ImVec4(0.553f, 0.576f, 0.612f, 1.00f); // #8d939c
static const ImVec4 PAL_GRAYLIGHT  = ImVec4(0.718f, 0.737f, 0.765f, 1.00f); // #b7bcc3
static const ImVec4 PAL_WHITE      = ImVec4(0.945f, 0.957f, 0.961f, 1.00f); // #f1f4f5
static const ImVec4 PAL_WHITESOFT  = ImVec4(0.851f, 0.871f, 0.886f, 1.00f); // #d9dee2
static const ImVec4 PAL_SPECTRAL   = ImVec4(0.561f, 0.953f, 0.839f, 1.00f); // #8ff3d6 (spectral mint)

// Valores actualizados una vez por frame desde Theme Studio. Los controles
// reutilizan estos colores en lugar de su propio verde hardcodeado.
static Visual::Theme g_visualTheme{};
static ImU32 COL_SPECTRAL      = IM_COL32(143, 243, 214, 255);
static ImU32 COL_SPECTRAL_GLOW = IM_COL32(143, 243, 214, 80);
static ImU32 COL_SPECTRAL_DIM  = IM_COL32(143, 243, 214, 120);

// ---------------------------------------------------------------------------
// Lenguaje de las subconfiguraciones de modulo (2026-09-18): tarjetas oscuras
// solidas —sin vidrio— con filo claro y estados activos con el rojo del navbar.
//
// Son MACROS, no constantes: el valor pasa por C32() (traduccion al modo claro)
// y con una `static const` se evaluaria UNA vez al cargar el DLL —en oscuro— y
// el modo claro heredaria las tarjetas oscuras del tema de fabrica.
// ---------------------------------------------------------------------------
#define SUB_CARD       C32(22, 24, 28, 242)  // tarjeta en reposo
#define SUB_CARD_HOV   C32(33, 35, 41, 246)  // tarjeta en hover
#define SUB_EDGE       C32(255, 255, 255, 26)
#define SUB_EDGE_HOV   C32(255, 255, 255, 56)
#define SUB_TRACK      C32(6, 7, 9, 232)     // pista hundida
#define SUB_TRACK_EDGE C32(255, 255, 255, 24)
#define SUB_LABEL      C32(166, 172, 182, 255)
#define SUB_LABEL_HOV  C32(210, 215, 223, 255)
#define SUB_VALUE      C32(255, 255, 255, 255)
#define SUB_MUTED      C32(122, 128, 138, 255)  // texto apagado
#define SUB_SEC_LABEL  C32(150, 156, 166, 255)  // titulo de seccion
#define SUB_SEC_RULE   C32(255, 255, 255, 22)   // regla degradada
#define SUB_SEC_FADE   C32(255, 255, 255, 10)   // cola de la regla
// ---------------------------------------------------------------------------
// Familia del color de ACCION (2026-09-18). Antes era un rojo fijo y ahora es
// configurable desde Theme Studio > Acento (objetivo T("Barra de acciones").
//   - Se refresca una vez por frame en DrawMenu desde g_visualTheme.nav, igual
//     que COL_SPECTRAL, asi los ~60 sitios que los usan no cambian.
//   - Las variantes se derivan en HSV (Visual::NavPaletteOf) para que CUALQUIER
//     matiz conserve el mismo lenguaje: hover luminoso, pulsado profundo, filo
//     claro y tinta oscura para el icono del boton.
// Los inicializadores son solo el valor de arranque (el CELESTE de marca y sus
// derivadas): los valores reales los escribe RefreshNavFamily cada frame.
// ---------------------------------------------------------------------------
static ImU32 SUB_RED      = IM_COL32(0x87, 0xDB, 0xFB, 255); // base
static ImU32 SUB_RED_HOV  = IM_COL32(0xA8, 0xE8, 0xFC, 255); // halo del hover
static ImU32 SUB_RED_VEIL = IM_COL32(0xA8, 0xE8, 0xFC, 255); // velo del hover
static ImU32 SUB_RED_DEEP = IM_COL32(0x7E, 0xD1, 0xF1, 255); // pulsado / shade
static ImU32 SUB_RED_EDGE = IM_COL32(0xB4, 0xEE, 0xFF, 255); // filo brillante
static ImU32 SUB_RED_INK  = IM_COL32(0x4A, 0x78, 0x8A, 255); // tinta del icono
// Tinta de los glifos del dock (navbar, teclado y submenus). El diseno original
// pintaba BLANCO en reposo y la tinta oscura en hover; con un relleno CLARO (el
// celeste de marca por defecto) el blanco no leeria, asi que el reposo ya lleva
// la tinta oscura y el hover la profunda. Lo decide Visual::NavPaletteOf
// (`lightFill`) y lo publica RefreshNavFamily.
static ImU32 NAV_INK_REST  = IM_COL32(255, 255, 255, 255);
static ImU32 NAV_INK_HOVER = IM_COL32(0x4A, 0x78, 0x8A, 255);

// Familia del color de AVISO (2026-09-23): ambar FIJO, no derivado del tema.
// Solo la usa el boton de una lista en mantenimiento: no es decoracion, es un
// estado del cliente, asi que tiene que leerse igual con cualquier acento.
// Macro (no constante) por el mismo motivo que las tarjetas SUB_*: el ambar del
// modo oscuro es demasiado claro sobre papel y C32 lo asienta.
#define WARN_AMBER    C32(0xF5, 0xA6, 0x23, 255)  // glifo en reposo
#define WARN_AMBER_HI C32(0xFF, 0xC4, 0x4D, 255)  // glifo en hover

// Reemplaza el canal alfa conservando el color: los literales del diseno usan
// alfas absolutas (C32(r,g,b,N)) para halos, velos y dots.
static inline ImU32 WithA(ImU32 c, int a) {
  a = (std::max)(0, (std::min)(255, a));
  return (c & ~IM_COL32_A_MASK) | ((ImU32)a << IM_COL32_A_SHIFT);
}

// Refresca la familia del color de ACCION desde g_visualTheme.nav. Se llama en
// los dos puntos donde el menu reconstruye el tema (telon y menu), asi los ~60
// sitios que usan SUB_RED* nunca quedan con valores de un frame viejo.
static void RefreshNavFamily() {
  const Visual::NavPalette navPal = Visual::NavPaletteOf(g_visualTheme.nav);
  SUB_RED      = Visual::Color(navPal.base);
  SUB_RED_HOV  = Visual::Color(navPal.hover);
  SUB_RED_VEIL = Visual::Color(navPal.veil);
  SUB_RED_DEEP = Visual::Color(navPal.deep);
  SUB_RED_EDGE = Visual::Color(navPal.edge);
  SUB_RED_INK  = Visual::Color(navPal.ink);
  // Tinta del glifo segun la claridad del relleno (ver `lightFill` en
  // Visual::NavPalette): con el celeste de marca el reposo es la tinta y el
  // hover la tinta profunda; con un color oscuro, blanco -> tinta.
  NAV_INK_REST  = navPal.lightFill ? SUB_RED_INK : IM_COL32(255, 255, 255, 255);
  NAV_INK_HOVER = Visual::Color(navPal.lightFill ? navPal.inkDeep : navPal.ink);
}

// Familia de PELIGRO: es SEMANTICA y no se tematiza a proposito. Si el color de
// accion del usuario no es rojo, el rojo sigue significando "esto es
// destructivo" (Descargar cliente, Eliminar config, Restaurar todo el tema).
// En claro el relleno pasa a una TIRA roja palida con el texto rojo encendido:
// el lenguaje (aviso) es el mismo, cambia el soporte.
#define DANGER_FILL       C32(0x3C, 0x12, 0x15, 240)
#define DANGER_EDGE       C32(0xFF, 0x6E, 0x76, 160)
#define DANGER_TEXT       C32(0xFF, 0x96, 0x9C, 255)
#define DANGER_TRASH_FILL C32(0x96, 0x2C, 0x32, 150)
#define DANGER_TRASH_EDGE C32(0xFF, 0x78, 0x80, 190)
#define DANGER_TRASH_ICON C32(0xFF, 0x8C, 0x92, 255)

// Paleta de ACCION: 8 opciones listas y el indice 8 = "personalizado", el mismo
// patron que la paleta del acento (Settings::navPreset). La primera es el
// CELESTE de marca (el color de accion por defecto desde el rebrand de Cloud
// Client); el rojo historico del navbar sigue a un clic, en la segunda.
static const ImVec4 NAV_PRESETS[8] = {
  ImVec4(0.529f, 0.859f, 0.984f, 1.0f), // #87dbfb celeste Cloud Client (por defecto)
  ImVec4(0.953f, 0.035f, 0.063f, 1.0f), // #f30910 rojo navbar (historico)
  ImVec4(0.902f, 0.196f, 0.600f, 1.0f), // #e63299 magenta
  ImVec4(0.937f, 0.451f, 0.129f, 1.0f), // #ef7321 naranja
  ImVec4(0.212f, 0.639f, 0.965f, 1.0f), // #369bf6 azul
  ImVec4(0.086f, 0.741f, 0.478f, 1.0f), // #16bd7a esmeralda
  ImVec4(0.600f, 0.400f, 0.960f, 1.0f), // #9966f5 violeta
  ImVec4(0.945f, 0.957f, 0.961f, 1.0f)  // #f1f4f5 blanco
};

// Giro de los iconos (2026-09-18): ya NO se inclinan (cizallado); se GIRAN unos
// grados a la DERECHA (positivo = horario en pantalla). El navbar nace girado
// y se endereza al pasar el puntero, y los watermarks de encabezados y de los
// modales (Keybinds / Config Manager) quedan fijos.
static const float ICON_ROT_NAV  = 14.0f;   // iconos del navbar (dock)
static const float ICON_ROT_MARK = 10.0f;   // watermarks de encabezados y modales

static ImU32 U32(const ImVec4& v, float alphaMult = 1.0f) {
  return ImGui::ColorConvertFloat4ToU32(ImVec4(v.x, v.y, v.z, v.w * alphaMult));
}

// 8 Swatches de tono base de preview.html
static const ImVec4 SWATCH_COLORS[8] = {
  ImVec4(0.027f, 0.031f, 0.039f, 1.0f), // #07080a
  ImVec4(0.063f, 0.075f, 0.094f, 1.0f), // #101318
  ImVec4(0.094f, 0.110f, 0.129f, 1.0f), // #181c21
  ImVec4(0.165f, 0.184f, 0.212f, 1.0f), // #2a2f36
  ImVec4(0.553f, 0.576f, 0.612f, 1.0f), // #8d939c
  ImVec4(0.718f, 0.737f, 0.765f, 1.0f), // #b7bcc3
  ImVec4(0.529f, 0.859f, 0.984f, 1.0f), // #87dbfb (celeste de marca, por defecto)
  ImVec4(0.945f, 0.957f, 0.961f, 1.0f)  // #f1f4f5
};

// ---------------------------------------------------------------------------
// Renderizado vectorial exacto de SVG (24x24 viewBox -> Pantalla)
// ---------------------------------------------------------------------------
inline ImVec2 SvgPt(const ImVec2& c, float sz, float x, float y) {
  float s = sz / 24.0f;
  return ImVec2(c.x + (x - 12.0f) * s, c.y + (y - 12.0f) * s);
}

static void DrawIconPlayer(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  d->AddCircle(SvgPt(c, sz, 12.0f, 8.0f), 3.4f * s, col, 16, th);
  d->PathArcTo(SvgPt(c, sz, 12.0f, 19.5f), 6.8f * s, 3.25f, 6.17f, 16);
  d->PathStroke(col, th, 0);
}

static void DrawIconRewind(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Lucide "video": rectangulo redondeado + triangulo de reproducir.
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  d->AddRect(SvgPt(c, sz, 2.0f, 6.0f), SvgPt(c, sz, 15.5f, 18.0f), col, 2.5f * s, th, 0);
  ImVec2 tri[3] = { SvgPt(c, sz, 17.5f, 4.5f), SvgPt(c, sz, 17.5f, 19.5f), SvgPt(c, sz, 23.0f, 12.0f) };
  d->AddTriangle(tri[0], tri[1], tri[2], col, th);
}

// Iconos estilo Lucide (lucide.dev, stroke 2px, extremos redondos, rejilla 24px).
static void DrawIconGrid(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Lucide "layout-grid": 4 rects 7x7 rx=1.
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  float r = 1.0f * s;
  d->AddRect(SvgPt(c, sz, 3.0f, 3.0f), SvgPt(c, sz, 10.0f, 10.0f), col, r, th, 0);
  d->AddRect(SvgPt(c, sz, 14.0f, 3.0f), SvgPt(c, sz, 21.0f, 10.0f), col, r, th, 0);
  d->AddRect(SvgPt(c, sz, 14.0f, 14.0f), SvgPt(c, sz, 21.0f, 21.0f), col, r, th, 0);
  d->AddRect(SvgPt(c, sz, 3.0f, 14.0f), SvgPt(c, sz, 10.0f, 21.0f), col, r, th, 0);
}

static void DrawIconKey(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Lucide "key": aro + vastago + dientes.
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  d->AddCircle(SvgPt(c, sz, 7.5f, 15.5f), 5.5f * s, col, 24, th);
  d->AddLine(SvgPt(c, sz, 21.0f, 2.0f), SvgPt(c, sz, 11.4f, 11.6f), col, th);
  ImVec2 teeth[6] = {
    SvgPt(c, sz, 15.5f, 7.5f), SvgPt(c, sz, 17.8f, 9.8f), SvgPt(c, sz, 19.2f, 9.8f),
    SvgPt(c, sz, 21.3f, 7.7f), SvgPt(c, sz, 21.3f, 6.3f), SvgPt(c, sz, 19.0f, 4.0f)
  };
  d->AddPolyline(teeth, 6, col, th, 0);
}

// Dibuja un glifo de fuente (Font Awesome) como quad con GIRO real:
// las 4 esquinas del glifo se rotan alrededor del centro optico de su caja de
// tinta. Angulo POSITIVO = grados hacia la DERECHA (horario en pantalla), que
// es el lenguaje del v8 (transform: rotate): el icono nace girado y se
// endereza al pasar el puntero. No hay cizallado/inclinacion: la forma del
// glifo se conserva intacta.
static void DrawFontIcon(ImDrawList* d, ImFont* font, ImWchar cp, ImVec2 center, float px,
                         ImU32 col, float rotDeg) {
  // Implementacion unica en VisualSystem (la comparten el Menu y el HUD).
  Visual::DrawIconGlyph(d, font, cp, center, px, col, rotDeg);
}

static void DrawIconKeyboard(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.6f * s);
  d->AddRect(SvgPt(c, sz, 2.0f, 6.0f), SvgPt(c, sz, 22.0f, 18.0f), col, 2.0f * s, th, 0);
  float dotR = (std::max)(1.0f, 1.1f * s);
  d->AddCircleFilled(SvgPt(c, sz, 6.0f, 10.0f), dotR, col);
  d->AddCircleFilled(SvgPt(c, sz, 10.0f, 10.0f), dotR, col);
  d->AddCircleFilled(SvgPt(c, sz, 14.0f, 10.0f), dotR, col);
  d->AddCircleFilled(SvgPt(c, sz, 18.0f, 10.0f), dotR, col);
  d->AddLine(SvgPt(c, sz, 8.0f, 14.0f), SvgPt(c, sz, 16.0f, 14.0f), col, th);
}

static void DrawIconThemeStudio(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Paleta de pintor profesional (Lucide / Material Design):
  // Contorno suave con muesca para el pulgar y 4 dabs de color circulares
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.7f * s);

  d->PathClear();
  d->PathLineTo(SvgPt(c, sz, 12.0f, 2.5f));
  // Curva superior-izquierda
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 6.8f, 2.5f), SvgPt(c, sz, 2.5f, 6.8f), SvgPt(c, sz, 2.5f, 12.0f));
  // Curva inferior-izquierda
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 2.5f, 17.2f), SvgPt(c, sz, 6.8f, 21.5f), SvgPt(c, sz, 11.5f, 21.5f));
  // Muesca ergonómica de agarre (pulgar)
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 13.5f, 21.5f), SvgPt(c, sz, 14.5f, 19.5f), SvgPt(c, sz, 14.0f, 17.5f));
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 13.5f, 15.5f), SvgPt(c, sz, 15.5f, 14.5f), SvgPt(c, sz, 17.5f, 14.5f));
  // Curva lateral derecha
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 19.8f, 14.5f), SvgPt(c, sz, 21.5f, 13.0f), SvgPt(c, sz, 21.5f, 10.5f));
  // Curva superior-derecha de retorno
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 21.5f, 6.0f), SvgPt(c, sz, 17.2f, 2.5f), SvgPt(c, sz, 12.0f, 2.5f));
  d->PathStroke(col, ImDrawFlags_Closed, th);

  // Pocillos / gotas de color en posiciones Lucide "palette"
  float dotR = 1.4f * s;
  d->AddCircleFilled(SvgPt(c, sz, 13.5f, 6.5f), dotR, col);
  d->AddCircleFilled(SvgPt(c, sz, 17.5f, 10.5f), dotR, col);
  d->AddCircleFilled(SvgPt(c, sz, 8.5f, 7.5f), dotR, col);
  d->AddCircleFilled(SvgPt(c, sz, 6.5f, 12.5f), dotR, col);
}

static void DrawIconSettings(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Engranaje estilo Lucide "settings": rueda con 8 dientes radiales y buje.
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  const float PI = 3.14159265f;
  ImVec2 cc = SvgPt(c, sz, 12.0f, 12.0f);
  d->AddCircle(cc, 6.5f * s, col, 26, th);
  d->AddCircle(cc, 2.8f * s, col, 16, th);
  for (int i = 0; i < 8; i++) {
    const float a = (float)i * (PI * 0.25f);
    const float ca = cosf(a), sa = sinf(a);
    d->AddLine(ImVec2(cc.x + ca * 6.8f * s, cc.y + sa * 6.8f * s),
               ImVec2(cc.x + ca * 9.7f * s, cc.y + sa * 9.7f * s), col, th * 1.3f);
  }
}

// Lucide "activity" (heartbeat/EKG line) con rotación y halo configurables.
// Puntos base en rejilla 24x24, girados respecto al centro (12,12).
// Ángulo positivo = rotación horaria / hacia la derecha en pantalla.
static void DrawIconLucideActivityRot(ImDrawList* d, ImVec2 c, float sz, ImU32 col, float rotDeg, float extraTh = 0.0f) {
  const float s = sz / 24.0f;
  const float th = (std::max)(1.6f, 2.0f * s) + extraTh;
  // Puntos del trazo Activity en la rejilla 24x24
  const float rawPts[][2] = {
    {2.0f,12.0f}, {6.0f,12.0f}, {9.0f,21.0f}, {13.0f,3.0f},
    {16.0f,17.0f}, {18.0f,12.0f}, {22.0f,12.0f}
  };
  const int nPts = 7;
  // Ángulo positivo en grados = rotación hacia la derecha (horario en pantalla)
  const float rad = rotDeg * 3.14159265f / 180.0f;
  const float cosA = cosf(rad), sinA = sinf(rad);
  ImVec2 pts[7];
  for (int i = 0; i < nPts; i++) {
    const float lx = rawPts[i][0] - 12.0f;
    const float ly = rawPts[i][1] - 12.0f;
    const float rx = lx * cosA - ly * sinA;
    const float ry = lx * sinA + ly * cosA;
    pts[i] = ImVec2(c.x + rx * s, c.y + ry * s);
  }
  d->AddPolyline(pts, nPts, col, ImDrawFlags_None, th);
}

// Firma compatible con punteros de función void (*drawIcon)(ImDrawList*, ImVec2, float, ImU32)
static void DrawIconLucideActivity(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  DrawIconLucideActivityRot(d, c, sz, col, 0.0f);
}

// Lucide "orbit" — GEOMETRIA IMPORTADA del SVG oficial (lucide-static v1.52,
// viewBox 24x24, stroke 2, linecap/linejoin round). Nada dibujado a mano:
//   path:  M20.341 6.484 A10 10 0 0 1 10.266 21.85
//   path:  M3.659 17.516 A10 10 0 0 1 13.74 2.152
//   circle: (12,12) r3   ·   circle: (19,5) r2   ·   circle: (5,19) r2
// La orbita son dos arcos de radio 10 centrados en el planeta, con huecos junto
// a cada luna. Rotacion/halo con la misma firma que el resto de iconos del dock.
static void DrawIconLucideOrbitRot(ImDrawList* d, ImVec2 c, float sz, ImU32 col, float rotDeg, float extraTh = 0.0f) {
  const float s = sz / 24.0f;
  const float th = (std::max)(1.6f, 2.0f * s) + extraTh;   // stroke-width 2
  const float rad = rotDeg * 3.14159265f / 180.0f;
  const float cosA = cosf(rad), sinA = sinf(rad);
  auto P = [&](float gx, float gy) -> ImVec2 {   // rejilla 24 -> pantalla + giro
    const float lx = gx - 12.0f, ly = gy - 12.0f;
    return ImVec2(c.x + (lx * cosA - ly * sinA) * s, c.y + (lx * sinA + ly * cosA) * s);
  };
  const ImVec2 ctr = P(12.0f, 12.0f);
  // Planetas (circulos con trazo, tal cual el SVG).
  d->AddCircle(ctr, 3.0f * s, col, 0, th);
  d->AddCircle(P(19.0f, 5.0f), 2.0f * s, col, 0, th);
  d->AddCircle(P(5.0f, 19.0f), 2.0f * s, col, 0, th);
  // Orbita: el arco CORTO de r10 entre cada par de extremos (los dos "A10 10
  // 0 0 1" del SVG: sweep=1 => tramo de 133.5° en sentido creciente de angulo).
  auto arc = [&](float ax, float ay, float bx, float by) {
    const ImVec2 pA = P(ax, ay), pB = P(bx, by);
    const float aA = atan2f(pA.y - ctr.y, pA.x - ctr.x);
    const float aB = atan2f(pB.y - ctr.y, pB.x - ctr.x);
    float dd = aB - aA;
    while (dd <= -3.14159265f) dd += 6.2831853f;
    while (dd > 3.14159265f) dd -= 6.2831853f;
    float a0 = aA, a1 = aA + dd;
    if (a1 < a0) { const float tq = a0; a0 = a1; a1 = tq; }
    d->PathClear();
    d->PathArcTo(ctr, 10.0f * s, a0, a1, 24);
    d->PathStroke(col, 0, th);
    d->AddCircleFilled(pA, th * 0.5f, col, 10);   // linecap round
    d->AddCircleFilled(pB, th * 0.5f, col, 10);
  };
  arc(20.341f, 6.484f, 10.266f, 21.85f);
  arc(3.659f, 17.516f, 13.74f, 2.152f);
}

static void DrawIconLucideOrbit(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  DrawIconLucideOrbitRot(d, c, sz, col, 0.0f);
}

static void DrawIconSearch(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Lucide "search": aro r8 + mango m21 21-4.34-4.34.
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  d->AddCircle(SvgPt(c, sz, 11.0f, 11.0f), 8.0f * s, col, 24, th);
  d->AddLine(SvgPt(c, sz, 21.0f, 21.0f), SvgPt(c, sz, 16.66f, 16.66f), col, th);
}

static void DrawIconSort(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  d->AddLine(SvgPt(c, sz, 3.0f, 6.0f), SvgPt(c, sz, 21.0f, 6.0f), col, th);
  d->AddLine(SvgPt(c, sz, 6.0f, 12.0f), SvgPt(c, sz, 18.0f, 12.0f), col, th);
  d->AddLine(SvgPt(c, sz, 10.0f, 18.0f), SvgPt(c, sz, 14.0f, 18.0f), col, th);
}

static void DrawIconEye(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Lucide "eye": contorno almendra cerrado + iris r3.
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  d->PathClear();
  d->PathLineTo(SvgPt(c, sz, 2.1f, 12.0f));
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 6.0f, 5.2f), SvgPt(c, sz, 18.0f, 5.2f), SvgPt(c, sz, 21.9f, 12.0f));
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 18.0f, 18.8f), SvgPt(c, sz, 6.0f, 18.8f), SvgPt(c, sz, 2.1f, 12.0f));
  d->PathStroke(col, th, ImDrawFlags_Closed);
  d->AddCircle(SvgPt(c, sz, 12.0f, 12.0f), 3.0f * s, col, 20, th);
}

static void DrawIconVolume(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Lucide "volume-2": cono (cuerpo + triangulo) y dos ondas a la derecha.
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  d->AddRectFilled(SvgPt(c, sz, 3.5f, 9.5f), SvgPt(c, sz, 8.5f, 14.5f), col, 1.0f * s);
  d->AddTriangleFilled(SvgPt(c, sz, 8.5f, 9.5f), SvgPt(c, sz, 13.5f, 4.5f), SvgPt(c, sz, 13.5f, 19.5f), col);
  d->PathArcTo(ImVec2(c.x + 13.5f * s, c.y), 6.0f * s, -0.92f, 0.92f, 14);
  d->PathStroke(col, 0, th);
  d->PathArcTo(ImVec2(c.x + 13.5f * s, c.y), 10.0f * s, -0.92f, 0.92f, 18);
  d->PathStroke(col, 0, th);
}

static void DrawIconPower(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Lucide "power": linea M12 2v10 + arco r9 M18.4 6.6a9 9 0 1 1-12.77.04.
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  d->PathArcTo(SvgPt(c, sz, 12.0f, 12.0f), 9.0f * s, -0.70f, 3.84f, 32);
  d->PathStroke(col, th, 0);
  d->AddLine(SvgPt(c, sz, 12.0f, 2.0f), SvgPt(c, sz, 12.0f, 12.0f), col, th);
}

// Lucide "headphones" (arco + dos orejeras): fallback del boton CLOUD MUSIC
// del dock cuando la fuente Font Awesome no esta disponible.
static void DrawIconHeadphones(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  d->PathArcTo(ImVec2(c.x, c.y + 2.5f * s), 8.5f * s, 3.14159f, 6.28318f, 24);
  d->PathStroke(col, th, 0);
  d->AddLine(ImVec2(c.x - 8.5f * s, c.y + 2.5f * s), ImVec2(c.x - 8.5f * s, c.y + 6.0f * s), col, th);
  d->AddLine(ImVec2(c.x + 8.5f * s, c.y + 2.5f * s), ImVec2(c.x + 8.5f * s, c.y + 6.0f * s), col, th);
  d->AddRectFilled(ImVec2(c.x - 10.5f * s, c.y + 4.5f * s), ImVec2(c.x - 5.5f * s, c.y + 11.0f * s), col, 2.2f * s);
  d->AddRectFilled(ImVec2(c.x + 5.5f * s, c.y + 4.5f * s), ImVec2(c.x + 10.5f * s, c.y + 11.0f * s), col, 2.2f * s);
}

static void DrawIconMinimize(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  d->AddLine(SvgPt(c, sz, 5.0f, 12.0f), SvgPt(c, sz, 19.0f, 12.0f), col, th);
}

static void DrawIconClose(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  d->AddLine(SvgPt(c, sz, 6.0f, 6.0f), SvgPt(c, sz, 18.0f, 18.0f), col, th);
  d->AddLine(SvgPt(c, sz, 18.0f, 6.0f), SvgPt(c, sz, 6.0f, 18.0f), col, th);
}

static void DrawIconChevron(ImDrawList* d, ImVec2 c, float sz, ImU32 col, bool expanded) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  if (!expanded) {
    d->AddLine(SvgPt(c, sz, 6.0f, 9.0f), SvgPt(c, sz, 12.0f, 15.0f), col, th);
    d->AddLine(SvgPt(c, sz, 12.0f, 15.0f), SvgPt(c, sz, 18.0f, 9.0f), col, th);
  } else {
    d->AddLine(SvgPt(c, sz, 6.0f, 15.0f), SvgPt(c, sz, 12.0f, 9.0f), col, th);
    d->AddLine(SvgPt(c, sz, 12.0f, 9.0f), SvgPt(c, sz, 18.0f, 15.0f), col, th);
  }
}

static void DrawIconCollapse(ImDrawList* d, ImVec2 c, float sz, ImU32 col, bool collapsed) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  if (!collapsed) {
    // Chevron apuntando hacia arriba ^ (m7 14 5-5 5 5)
    d->AddLine(SvgPt(c, sz, 7.0f, 14.0f), SvgPt(c, sz, 12.0f, 9.0f), col, th);
    d->AddLine(SvgPt(c, sz, 12.0f, 9.0f), SvgPt(c, sz, 17.0f, 14.0f), col, th);
  } else {
    // Chevron apuntando hacia abajo v
    d->AddLine(SvgPt(c, sz, 7.0f, 10.0f), SvgPt(c, sz, 12.0f, 15.0f), col, th);
    d->AddLine(SvgPt(c, sz, 12.0f, 15.0f), SvgPt(c, sz, 17.0f, 10.0f), col, th);
  }
}

static void DrawIconRowChevron(ImDrawList* d, ImVec2 c, float sz, ImU32 col, bool expanded) {
  float s = sz / 24.0f;
  float th = (std::max)(1.2f, 1.6f * s);
  if (!expanded) {
    // Apuntando a la derecha ›
    d->AddLine(SvgPt(c, sz, 10.0f, 7.0f), SvgPt(c, sz, 15.0f, 12.0f), col, th);
    d->AddLine(SvgPt(c, sz, 15.0f, 12.0f), SvgPt(c, sz, 10.0f, 17.0f), col, th);
  } else {
    // Apuntando hacia abajo v
    d->AddLine(SvgPt(c, sz, 7.0f, 10.0f), SvgPt(c, sz, 12.0f, 15.0f), col, th);
    d->AddLine(SvgPt(c, sz, 12.0f, 15.0f), SvgPt(c, sz, 17.0f, 10.0f), col, th);
  }
}

static void DrawIconPlus(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  d->AddLine(SvgPt(c, sz, 12.0f, 5.0f), SvgPt(c, sz, 12.0f, 19.0f), col, th);
  d->AddLine(SvgPt(c, sz, 5.0f, 12.0f), SvgPt(c, sz, 19.0f, 12.0f), col, th);
}

static void DrawIconReset(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  d->PathArcTo(SvgPt(c, sz, 12.0f, 12.0f), 8.0f * s, 0.8f, 5.8f, 18);
  d->PathStroke(col, th, 0);
  d->AddLine(SvgPt(c, sz, 20.0f, 8.0f), SvgPt(c, sz, 20.0f, 12.5f), col, th);
  d->AddLine(SvgPt(c, sz, 20.0f, 12.5f), SvgPt(c, sz, 15.5f, 12.5f), col, th);
}

static void DrawIconTrash(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.3f, 1.6f * s);
  d->AddLine(SvgPt(c, sz, 4.0f, 7.0f), SvgPt(c, sz, 20.0f, 7.0f), col, th);
  d->AddLine(SvgPt(c, sz, 9.0f, 7.0f), SvgPt(c, sz, 9.0f, 4.0f), col, th);
  d->AddLine(SvgPt(c, sz, 9.0f, 4.0f), SvgPt(c, sz, 15.0f, 4.0f), col, th);
  d->AddLine(SvgPt(c, sz, 15.0f, 4.0f), SvgPt(c, sz, 15.0f, 7.0f), col, th);
  ImVec2 body[4] = {
    SvgPt(c, sz, 6.0f, 7.0f),
    SvgPt(c, sz, 7.0f, 20.0f),
    SvgPt(c, sz, 17.0f, 20.0f),
    SvgPt(c, sz, 18.0f, 7.0f)
  };
  d->AddPolyline(body, 4, col, th, 0);
}

// ---- Iconos del Config Manager (estilo feather, 24x24 logico) ----
// ---- Iconos del Config Manager (estilo feather, 24x24 logico) ----
static void DrawIconCloud(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  // Lucide "cloud": M17.5 19H9a7 7 0 1 1 6.71-9h1.79a4.5 4.5 0 1 1 0 9Z.
  // Joroba grande (centro 9,12 r7, arco mayor por izquierda/arriba) +
  // joroba derecha (centro 17.5,14.5 r4.5 por la derecha) + base en y=19.
  float s = sz / 24.0f;
  float th = (std::max)(1.5f, 2.0f * s);
  const float PI = 3.14159265f;
  d->PathClear();
  d->PathArcTo(SvgPt(c, sz, 9.0f, 12.0f), 7.0f * s, PI * 0.5f, PI * 2.0f - 0.29f, 32);
  d->PathLineTo(SvgPt(c, sz, 17.5f, 10.0f));
  d->PathArcTo(SvgPt(c, sz, 17.5f, 14.5f), 4.5f * s, -PI * 0.5f, PI * 0.5f, 20);
  d->PathStroke(col, th, ImDrawFlags_Closed);
}
static void DrawIconGlobe(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.3f, 1.5f * s);
  d->AddCircle(SvgPt(c, sz, 12.0f, 12.0f), 8.3f * s, col, 24, th);
  d->AddLine(SvgPt(c, sz, 3.7f, 12.0f), SvgPt(c, sz, 20.3f, 12.0f), col, th);
  ImVec2 top = SvgPt(c, sz, 12.0f, 3.7f), bot = SvgPt(c, sz, 12.0f, 20.3f);
  float w = 3.8f * s;
  d->PathLineTo(top);
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 12.0f + w * 2.1f, 6.0f), SvgPt(c, sz, 12.0f + w * 2.1f, 18.0f), bot, 0);
  d->PathLineTo(top);
  d->PathBezierCubicCurveTo(SvgPt(c, sz, 12.0f - w * 2.1f, 6.0f), SvgPt(c, sz, 12.0f - w * 2.1f, 18.0f), bot, 0);
  d->PathStroke(col, th, 0);
}
static void DrawIconBookmark(ImDrawList* d, ImVec2 c, float sz, ImU32 col, bool filled = false) {
  float s = sz / 24.0f;
  ImVec2 pts[5] = {
    SvgPt(c, sz, 17.0f, 21.0f), SvgPt(c, sz, 12.0f, 16.6f), SvgPt(c, sz, 7.0f, 21.0f),
    SvgPt(c, sz, 7.0f, 4.4f), SvgPt(c, sz, 17.0f, 4.4f)
  };
  if (filled) d->AddConvexPolyFilled(pts, 5, col);
  else d->AddPolyline(pts, 5, col, (std::max)(1.3f, 1.6f * s), ImDrawFlags_Closed);
}
static void DrawIconHeart(ImDrawList* d, ImVec2 c, float sz, ImU32 col, bool filled = false) {
  float s = sz / 24.0f;
  float th = (std::max)(1.3f, 1.6f * s);
  if (filled) {
    d->AddCircleFilled(SvgPt(c, sz, 8.7f, 9.8f), 3.9f * s, col, 14);
    d->AddCircleFilled(SvgPt(c, sz, 15.3f, 9.8f), 3.9f * s, col, 14);
    ImVec2 tri[3] = { SvgPt(c, sz, 5.3f, 11.6f), SvgPt(c, sz, 18.7f, 11.6f), SvgPt(c, sz, 12.0f, 19.6f) };
    d->AddConvexPolyFilled(tri, 3, col);
    return;
  }
  d->PathArcTo(SvgPt(c, sz, 8.7f, 9.8f), 3.9f * s, 2.15f, 6.20f, 12);
  d->PathArcTo(SvgPt(c, sz, 15.3f, 9.8f), 3.9f * s, 3.22f, 7.27f, 12);
  d->PathStroke(col, th, 0);
}
static void DrawIconDownload(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.3f, 1.6f * s);
  d->AddLine(SvgPt(c, sz, 12.0f, 3.8f), SvgPt(c, sz, 12.0f, 14.6f), col, th);
  d->AddLine(SvgPt(c, sz, 8.2f, 11.0f), SvgPt(c, sz, 12.0f, 14.8f), col, th);
  d->AddLine(SvgPt(c, sz, 15.8f, 11.0f), SvgPt(c, sz, 12.0f, 14.8f), col, th);
  d->AddLine(SvgPt(c, sz, 4.6f, 18.8f), SvgPt(c, sz, 19.4f, 18.8f), col, th);
}
static void DrawIconFolder(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  ImVec2 pts[8] = {
    SvgPt(c, sz, 20.4f, 19.6f), SvgPt(c, sz, 4.0f, 19.6f), SvgPt(c, sz, 3.2f, 17.8f),
    SvgPt(c, sz, 3.2f, 4.9f), SvgPt(c, sz, 4.6f, 3.6f), SvgPt(c, sz, 9.3f, 3.6f),
    SvgPt(c, sz, 10.9f, 6.4f), SvgPt(c, sz, 19.5f, 6.4f)
  };
  d->AddPolyline(pts, 8, col, (std::max)(1.3f, 1.5f * s), ImDrawFlags_Closed);
}
static void DrawIconRefresh(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.3f, 1.6f * s);
  d->PathArcTo(SvgPt(c, sz, 12.0f, 12.0f), 7.3f * s, 2.55f, 5.55f, 14);
  d->PathStroke(col, th, 0);
  d->PathArcTo(SvgPt(c, sz, 12.0f, 12.0f), 7.3f * s, -0.60f, 2.40f, 14);
  d->PathStroke(col, th, 0);
  d->AddLine(SvgPt(c, sz, 4.6f, 13.4f), SvgPt(c, sz, 4.0f, 8.8f), col, th);
  d->AddLine(SvgPt(c, sz, 4.0f, 8.8f), SvgPt(c, sz, 8.6f, 8.0f), col, th);
  d->AddLine(SvgPt(c, sz, 19.4f, 10.6f), SvgPt(c, sz, 20.0f, 15.2f), col, th);
  d->AddLine(SvgPt(c, sz, 20.0f, 15.2f), SvgPt(c, sz, 15.4f, 16.0f), col, th);
}
static void DrawIconCheck(ImDrawList* d, ImVec2 c, float sz, ImU32 col) {
  float s = sz / 24.0f;
  float th = (std::max)(1.4f, 1.8f * s);
  d->AddLine(SvgPt(c, sz, 5.0f, 12.5f), SvgPt(c, sz, 10.0f, 17.5f), col, th);
  d->AddLine(SvgPt(c, sz, 10.0f, 17.5f), SvgPt(c, sz, 19.0f, 6.5f), col, th);
}

// Envuelve texto (fuente mono) en hasta maxLines lineas de ancho maxW.
static void WrapText(ImDrawList* d, const std::string& text, ImVec2 pos, float maxW, int maxLines, ImU32 col) {
  if (!g_monoFont) { d->AddText(pos, col, text.c_str()); return; }
  ImGui::PushFont(g_monoFont);
  const float lh = ImGui::GetTextLineHeight();
  std::string line, cur;
  int lines = 0;
  bool done = false;
  const size_t N = text.size();
  size_t i = 0;
  while (i <= N && !done) {
    char ch = (i < N) ? text[i] : ' ';
    if (ch == ' ' || i == N) {
      std::string test = line.empty() ? cur : line + " " + cur;
      if (!cur.empty() && ImGui::CalcTextSize(test.c_str()).x > maxW) {
        d->AddText(ImVec2(pos.x, pos.y + lines * lh), col, line.c_str());
        ++lines;
        line = cur;
        cur.clear();
        if (lines >= maxLines) done = true;
      } else {
        line = test;
        cur.clear();
      }
    } else {
      cur += ch;
    }
    ++i;
  }
  if (!done && !line.empty()) d->AddText(ImVec2(pos.x, pos.y + lines * lh), col, line.c_str());
  ImGui::PopFont();
}

// Recorta un texto con "..." para que quepa en maxW (mono o bold).
static std::string CfgTruncText(std::string txt, float maxW, bool mono) {
  ImFont* f = mono ? g_monoFont : g_boldFont;
  if (!f) return txt;
  ImGui::PushFont(f);
  std::string out = txt;
  const char* ell = "...";
  if (ImGui::CalcTextSize(out.c_str()).x > maxW) {
    while (out.size() > 1 && ImGui::CalcTextSize((out + ell).c_str()).x > maxW) out.pop_back();
    out += ell;
  }
  ImGui::PopFont();
  return out;
}


// ---------------------------------------------------------------------------
// Estados de ventanas flotantes (.cg-window) con soporte para Minimizar y Resize
// ---------------------------------------------------------------------------
struct WindowState {
  bool open = false;
  bool minimized = false;
  ImVec2 pos = ImVec2(100, 100);
  ImVec2 size = ImVec2(440, 460);
  int zOrder = 0;
  // Colision (2026-09-18): 1 = esta lista NO se arrastra pero otra la tapa lo
  // suficiente, asi que esconde sus modulos y se queda solo con el encabezado.
  float hideRows = 0.0f;
  // Altura que tendria la lista con las filas DESPLEGADAS (la calcula el bucle
  // de paneles cada frame). La colision se mide con ESTA, nunca con `size.y`:
  // al plegarse, `size.y` encoge, la colision desaparecia, la lista volvia a
  // desplegarse, volvia a colisionar... y todas las listas parpadeaban
  // (fold/unfold en bucle, bug del 2026-09-23).
  float fullH = 0.0f;
};

static WindowState g_winClickGUI = { false, false, ImVec2(10, 22), ImVec2(340, 510), 21 };
static WindowState g_winKeybinds = { false, false, ImVec2(360, 24), ImVec2(400, 420), 20 };
static WindowState g_winTheme    = { false, false, ImVec2(1080, 24), ImVec2(300, 460), 20 };
// Dropdowns independientes por categoria (Combat reutiliza g_winClickGUI).
// Todas arrancan ocultas: el usuario las activa desde el dock.
static WindowState g_winMovement = { false, false, ImVec2(436, 52), ImVec2(400, 280), 20 };
static WindowState g_winPlayer   = { false, false, ImVec2(852, 52), ImVec2(400, 280), 20 };
static WindowState g_winRender   = { false, false, ImVec2(20, 340), ImVec2(400, 280), 20 };
static WindowState g_winWorld    = { false, false, ImVec2(436, 340), ImVec2(400, 280), 20 };
static WindowState g_winMisc     = { false, false, ImVec2(852, 340), ImVec2(400, 280), 20 };
static bool g_legitCollapsed = false;
static bool g_windowLayoutsLoaded = false;
// Estado de los dropdowns de categoria: colapso, drag, hover, toggle y tarjeta de slider.
static bool s_catCollapsed[6] = { false, false, false, false, false, false };
static bool s_catDragging[6] = { false, false, false, false, false, false };
static float s_catHover[128] = {};
static float s_catPulse[128] = {};   // Pulso de click por modulo (feedback del toggle).
static float s_catOpenT = 0.0f;
static double s_catLastT = 0.0;
static bool s_catExpanded[128] = {};
static float s_catExpandAnim[128] = {}; // progreso eased del despliegue por modulo
// Paginacion de las listas (Settings::catPagination): pagina visible, direccion
// del ultimo cambio (para el lado por el que entra la tanda nueva), progreso de
// esa entrada (1 = recien cambiada) y aviso de "la pagina nueva entra desde
// arriba" si el contenido desborda y hay que soltar el scroll heredado.
static int   s_catPage[6] = {};
static int   s_catPageDir[6] = {};
static float s_catPageAnim[6] = {};
static bool  s_catPageScrollTop[6] = {};


static int g_topZ = 25;
static void BringWindowToFront(WindowState& w) {
  w.zOrder = ++g_topZ;
}

// ---------------------------------------------------------------------------
// KEEP-OUT DE LAS BARRAS (2026-09-18)
// El navbar (dock inferior) y la barra superior (announce) son HUD FIJO: ninguna
// lista desplegable puede quedar encima. Antes el unico limite era y >= 10, asi
// que una lista arrastrada podia tapar el navbar por completo (y el buscador,
// que ahora vive justo encima del navbar, tampoco puede invadirlo).
// ---------------------------------------------------------------------------
static const float kBarTopPad = 14.0f;   // y de la barra superior
static const float kBarTopH   = 36.0f;   // alto de la barra superior
static const float kDockY     = 104.0f;  // el dock arranca en disp.y - 104
static const float kDockH     = 58.0f;   // alto del dock
static const float kBarGap    = 8.0f;    // aire entre las barras y las listas

struct BarKeepOut {
  float top;      // primera Y utilizable (debajo de la barra superior)
  float bottom;   // ultima Y utilizable (encima del navbar)
};
static BarKeepOut ComputeBarKeepOut(const ImVec2& disp) {
  BarKeepOut k;
  k.top = kBarTopPad + kBarTopH + kBarGap;
  k.bottom = disp.y - kDockY - kBarGap;
  // Pantallas muy bajas: siempre queda un hueco utilizable.
  if (k.bottom < k.top + 140.0f) k.bottom = k.top + 140.0f;
  return k;
}
// Deja el rect de una lista dentro del area libre: X siempre dentro de pantalla
// y Y entre las dos barras. `visibleH` = alto que se va a dibujar de verdad.
static void ClampWinToBars(WindowState& w, const ImVec2& disp, const BarKeepOut& k, float visibleH) {
  const float h = (visibleH > 0.0f) ? visibleH : w.size.y;
  const float maxX = (std::max)(12.0f, disp.x - w.size.x - 12.0f);
  w.pos.x = (std::max)(12.0f, (std::min)(maxX, w.pos.x));
  const float maxY = k.bottom - (std::max)(28.0f, h);
  w.pos.y = (std::max)(k.top, (std::min)(maxY, w.pos.y));
}

// ---------------------------------------------------------------------------
// COLISION ENTRE LISTAS: la que NO se esta moviendo esconde sus modulos.
// Mientras arrastras una lista, cualquier otra que quede tapada por encima del
// umbral pliega sus filas (solo enseña el encabezado) y las recupera al
// separarse. El arrastre se anota en g_dragWin; al soltar el raton se limpia.
// ---------------------------------------------------------------------------
static WindowState* g_dragWin = nullptr;
static const float kCollideRatio = 0.28f;   // % del area de la lista tapada

// Area de interseccion de dos rects (0 si no se tocan).
static float RectOverlapArea(const ImVec2& a0, const ImVec2& a1, const ImVec2& b0, const ImVec2& b1) {
  const float w = (std::min)(a1.x, b1.x) - (std::max)(a0.x, b0.x);
  const float h = (std::min)(a1.y, b1.y) - (std::max)(a0.y, b0.y);
  return (w > 0.0f && h > 0.0f) ? w * h : 0.0f;
}
// Evalua la colision de TODAS las listas contra la que se esta arrastrando y
// deja el objetivo (0/1) en hideRows. La lista arrastrada nunca se pliega.
static void UpdateListCollisions(WindowState* const* wins, const int* cats, int count, float dtCol) {
  WindowState* drag = g_dragWin;
  // Sin arrastre no hay colision que evaluar: cualquier plegado residual se
  // limpia DE GOLPE (sin easing). El easing al soltar dejaba hideRows a medio
  // camino durante ~0.1s y ese resto oscilaba solo (bug Misc 2026-09-23).
  if (!drag) {
    for (int i = 0; i < count; i++) wins[i]->hideRows = 0.0f;
    return;
  }
  for (int i = 0; i < count; i++) {
    WindowState& w = *wins[i];
    // Una lista cerrada o colapsada a mano no tiene filas que esconder: fuera
    // del sistema (hideRows = 0). Antes participaba con fullH = 0 / h = 48 y
    // cualquier roce de 30px superaba el 28% de esa area enana -> oscilacion.
    if (!w.open || s_catCollapsed[cats[i]] || w.fullH <= 48.0f) {
      w.hideRows = 0.0f;
      continue;
    }
    float target = 0.0f;
    // Solo lista con lista: una cerrada o colapsada a mano no cuenta. Las que ya
    // estan plegadas se siguen evaluando (target se queda en 1 mientras haya
    // colision), si no el plegado oscilaria al llegar al 100%.
    if (&w != drag) {
      // OJO: la colision se mide con el alto DESPLEGADO (`fullH`), no con el
      // alto ya animado (`size.y`). Si se mide con el plegado, el propio plegado
      // hace desaparecer el solape -> la lista se despliega -> vuelve a colisionar
      // -> oscilacion infinita y los modulos de TODAS las listas parpadean.
      const float visH = (std::max)(w.size.y, w.fullH);
      const ImVec2 a0(w.pos.x, w.pos.y);
      const ImVec2 a1(w.pos.x + w.size.x, w.pos.y + visH);
      const ImVec2 b0(drag->pos.x, drag->pos.y);
      const ImVec2 b1(drag->pos.x + drag->size.x, drag->pos.y + drag->size.y);
      const float overlap = RectOverlapArea(a0, a1, b0, b1);
      const float area = (std::max)(1.0f, w.size.x * visH);
      // Histeresis: para PLEGAR hace falta mas solape que para desplegar. Sin
      // ella, justo en el filo del umbral el objetivo oscila 0<->1 cada frame.
      const float thresh = (w.hideRows > 0.5f) ? kCollideRatio * 0.7f : kCollideRatio;
      if (overlap / area >= thresh) target = 1.0f;
    }
    // Eased: plegar rapido (feedback inmediato), desplegar algo mas suave.
    const float sp = dtCol * (target > w.hideRows ? 14.0f : 9.0f);
    w.hideRows += (std::max)(-sp, (std::min)(sp, target - w.hideRows));
    if (w.hideRows < 0.001f) w.hideRows = 0.0f;
    if (w.hideRows > 0.999f) w.hideRows = 1.0f;
  }
}

// ---------------------------------------------------------------------------
// LISTAS EN MANTENIMIENTO (2026-09-23, TEMPORAL)
// ---------------------------------------------------------------------------
// WORLD ya esta reincorporado (2026-10-23): sus 4 modulos Slinky funcionan y
// tienen paneles normales. MISC (5) sigue sin lista porque el cliente ya no
// conserva modulos propios. Lo que se apaga es SOLO la lista:
//   - su boton sigue en la barra de arriba del navbar, con un icono de
//     advertencia ambar, y al pulsarlo avisa de que no esta disponible;
//   - no se dibuja su panel, no se puede abrir con "TODAS" y su seccion
//     desaparece del Module Manager;
//   - los MODULOS siguen existiendo, funcionando y guardandose en el config
//     (el arraylist del HUD y los keybinds no se tocan).
// Para reincorporar MISC basta poner el ultimo valor a `false`.
// ---------------------------------------------------------------------------
// 2026-10-23: WORLD vuelve a estar disponible (4 modulos Slinky completos).
// MISC sigue restringido porque el cliente ya no conserva modulos propios.
static const bool kCatMaintenance[6] = { false, false, false, false, false, true };
static bool CatMaintenance(int cat) {
  return cat >= 0 && cat < 6 && kCatMaintenance[cat];
}

// Modales y menús
static bool g_showSettingsModal = false;
static bool g_showResetConfirmModal = false;
static bool g_showContextMenu = false;
static ImVec2 g_contextMenuPos(0, 0);

// Barra de anuncios pegajosa
// (La barra superior de datos es permanente: ya no existe el botón de cierre.)

// Estado de ClickGUI
static int g_activeCat = 0; // 0=combate
static int g_densityMode = 0; // 0=comfy, 1=compact
static int g_sortMode = 0; // 0=default, 1=alpha, 2=state
static bool g_sortDropdownOpen = false;
static char g_searchBuf[64] = "";

// Paginación y modal de Keybinds rediseñado (estilo Config Manager)
static int g_keybindsPage = 1;
static const int KEYBINDS_PER_PAGE = 6;
// Barrido de entrada al cambiar de pagina: 0..1 con direccion (+1 siguiente,
// -1 anterior). Las filas de la tabla entran deslizandose y fundiendose.
static float s_keybindsPageAnim = 1.0f;
static int s_keybindsPageDir = 1;
static int g_capturingKeyIdx = -1;
static bool g_showKeybindsModal = false;
static float s_keybindsOpenT = 0.0f;
// Cloud Rewind: modal de grabacion/clips/screenshots.
static bool g_showRewindModal = false;
static float s_rewindOpenT = 0.0f;
static int s_rewindPage = 0;   // 0=Record, 1=Library, 2=Settings
static void RewindClosePlayer();

// Cloud Rewind: historial cacheado + reproductor del modal.
static Rewind::Movie s_rwMovie;
static bool s_rwMovieOpen = false;
static std::string s_rwMoviePath;
static std::vector<Rewind::ClipInfo> s_rwHistory;
static double s_rwHistAt = -1e9;
static int s_rwSel = -1;
static bool s_rwPlaying = false;
static float s_rwPlayPos = 0.0f;
static int s_rwCapIdx = -1;   // 0=REC, 1=clip, 2=shot; -1 libre
static float s_rwPageAnim = 1.0f;   // transicion de pagina 0..1
static int s_rwPageDir = 1;
// Library: filtro/orden/busqueda, marcas de trim, animacion de filas y disco.
static int s_rwFilter = 0;          // 0=All, 1=Clips, 2=Shots
static int s_rwSort = 0;            // 0=Recent, 1=Largest, 2=Longest
static char s_rwSearch[48] = "";
static int s_rwTrimA = -1;          // marca inicio (indice de frame)
static int s_rwTrimB = -1;          // marca fin
static float s_rwSpeed = 1.0f;      // velocidad de reproduccion
static float s_rwListAnim = 1.0f;   // fundido/escala de la lista al filtrar
static int s_rwView = 0;            // 0=lista, 1=rejilla con miniaturas
static int s_rwRename = -1;         // indice en historial en edicion de nombre
static char s_rwRenameBuf[64] = "";
static long long s_rwDiskBytes = 0; // cache de tamano de carpeta (5 s)
static double s_rwDiskAt = -1e9;
static char s_rwToast[96] = "";     // aviso en linea del player (error trim)
static double s_rwToastAt = -1e9;
static void RewindClosePlayer() {
  Rewind::CloseMovie(s_rwMovie);
  s_rwRename = -1;
  s_rwMovieOpen = false;
  s_rwMoviePath.clear();
  Rewind::PngView("");
  s_rwPlaying = false;
  s_rwPlayPos = 0.0f;
  s_rwCapIdx = -1;
}
static void RewindRefreshHistory(bool force) {
  const double now = ImGui::GetTime();
  if (force || now - s_rwHistAt > 3.0) {
    s_rwHistory = Rewind::ScanHistory();
    s_rwHistAt = now;
    int n = (int)s_rwHistory.size();
    if (s_rwSel >= n) {
      s_rwSel = -1;
      RewindClosePlayer();
    }
  }
}
static const char* RewindFmtDur(double secs, char* b, size_t cap) {
  const int s = (int)(secs + 0.5);
  snprintf(b, cap, "%d:%02d", s / 60, s % 60);
  return b;
}
static const char* RewindFmtSize(long long bytes, char* b, size_t cap) {
  if (bytes < 1024) snprintf(b, cap, "%lld B", bytes);
  else if (bytes < 1024LL * 1024LL) snprintf(b, cap, "%.1f KB", bytes / 1024.0);
  else snprintf(b, cap, "%.1f MB", bytes / (1024.0 * 1024.0));
  return b;
}

// (RewindKeyRow y RewindActionRow viven junto a DrawRewindModal, mas abajo:
// usan helpers definidos despues de este punto.)


// (Definicion junto a DrawRewindModal, mas abajo.)
static bool RewindActionRow(const char* id, const char* label, const char* help, const char* btn);
static char s_keybindsSearch[64] = "";

// Filtros de la barra de busqueda del modal Keybinds (boton + panel propio):
//  - mascarilla de categorias (bit 0..5 = Combat/Movement/Player/Render/World/Misc)
//  - estado del bind (0 = todos, 1 = con tecla, 2 = sin tecla)
// La categoria activa NO se filtra por modulo sino por lista, igual que la busqueda.
static bool s_kbFilterOpen = false;
static unsigned int s_kbFilterCatMask = 0x3Fu; // todas las categorias
static int s_kbFilterBind = 0;
// Animacion de apertura del panel de filtros (0..1) para el fundido.
static float s_kbFilterT = 0.0f;

// Submenu del boton teclado: 4 opciones exclusivas (tecla RSHIFT/INSERT +
// modo toggle/mantener-3s) en columna sobre la mini-shell.
static bool g_kbSubmenuOpen = false;

// Submenu del boton ClickGUI: barra horizontal con las 6 categorias,
// cada una despliega su lista (Combat/Movement/Player/Render/World/Misc).
static bool g_clickSubmenuOpen = false;

// Submenu del boton Dynamic Island: selector entre notificaciones normales
// y Dynamic Island, columna sobre el dock.
static bool g_diSubmenuOpen = false;
static ImVec2 g_diDockPos(0.0f, 0.0f);
static ImVec2 g_diDockSize(45.0f, 45.0f);

// Submenu del boton CLOUD MUSIC: 2 opciones (Music Player, el modal de
// configuracion de la musica y sus controles; Visual Settings, la sheet de
// ajustes visuales equivalente a la del Dynamic Island), columna sobre el dock.
static bool g_musicSubmenuOpen = false;
static ImVec2 g_musicDockPos(0.0f, 0.0f);
static ImVec2 g_musicDockSize(45.0f, 45.0f);

// Decodifica el primer codepoint UTF-8 de las macros ICON_FA_* de
// IconFontCppHeaders (son literales "\xef\x86\xb2", no ImWchar). Asi los
// glifos salen SIEMPRE del mismo header que usa todo el menu.
static ImWchar FaCodepoint(const char* s) {
  if (!s) return 0;
  const unsigned char c0 = (unsigned char)s[0];
  if (c0 < 0x80) return (ImWchar)c0;
  if ((c0 & 0xE0) == 0xC0) return (ImWchar)(((c0 & 0x1Fu) << 6) | (s[1] & 0x3F));
  if ((c0 & 0xF0) == 0xE0)
    return (ImWchar)(((c0 & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3F));
  return 0;
}

// Buscador global: COMMAND BAR anclada encima del navbar (Ctrl+F / dock BUSCAR).
// El nombre g_showSpotlight se mantiene por compatibilidad con el resto del
// cliente (dock, HandleMenuEscape, guardas de los submenus).
static bool g_showSpotlight = false;
static char s_spotlightSearch[64] = "";
static int s_spotlightSelectedIndex = 0;
static bool s_spotlightFocusInput = false;
// Fila de filtros del buscador (categoria + estado). Nace PLEGADA: al abrir el
// buscador su estado natural es solo la barra + la lista. El usuario la
// despliega con el boton de filtros si la quiere. Vive a nivel de archivo
// porque la pliegan los dos puntos de entrada (dock BUSCAR y Ctrl+F), que estan
// en ambitos distintos del bloque que la dibuja.
static bool s_spFiltersOpen = false;
// Filtros del buscador (solo sesion). Viven a nivel de archivo por el mismo
// motivo: los puntos de entrada los resetean para que el buscador abra siempre
// sin filtros, y el usuario los active luego con el boton.
static int s_spCat = 0;    // 0 = todas, 1..6 = categoria
static int s_spState = 0;  // 0 = todas, 1 = activadas, 2 = desactivadas

// ---------------------------------------------------------------------------
// CONFIG MANAGER: un único modal de vidrio gestiona todas las configs
// (presets de comunidad integrados, bookmarks, perfiles del usuario y
// archivos .cfg/.json locales). Sustituye a la antigua ventana flotante de Perfiles.
// ---------------------------------------------------------------------------
static bool g_showConfigManager = false;
static float s_cfgOpenT = 0.0f;            // animación de entrada 0..1
static int s_cfgSection = 0;               // 0=Perfiles 1=Archivos 2=Ajustes
static char s_cfgSearch[64] = "";
static char s_cfgSaveBuf[32] = "";

static bool g_showModuleManager = false;
static int  s_mmSection = 0;        // 0..5 = categoria (los binds NO viven aqui)
static int  s_mmSelected = -1;      // modulo seleccionado (indice de allModules)
static char s_mmSearch[64] = "";    // buscador propio (absorbe CTRL+F)
static bool s_mmWantFocus = false;  // foco diferido: se aplica al dibujar el campo

// ---------------------------------------------------------------------------
// MODULE MANAGER: PAGINAS ACOGIDAS (2026-09-27)
// ---------------------------------------------------------------------------
// El gestor deja de ser SOLO la lista de modulos: su sidebar pasa a tener TRES
// SECCIONES con divisor (MODULOS / HERRAMIENTAS / CONFIGURACIONES) y las
// herramientas viven DENTRO de su tarjeta de contenido en vez de ser modales
// aparte. Absorbe: Keybinds, Config Manager, Theme Studio, Ajustes y Salir.
// `s_mmPage == MmPageNone` = lista/detalle de la categoria `s_mmSection`.
enum MmPageId {
  MmPageNone = -1,
  MmPageKeybinds = 0,   // Keybinds            (herramienta)
  MmPageConfigs,        // Config Manager      (herramienta)
  MmPageTheme,          // Theme Studio        (herramienta)
  MmPageSettings,       // Ajustes             (configuracion)
};
static int s_mmPage = MmPageNone;
// Rect de la TARJETA DE CONTENIDO del gestor. Lo publica DrawModuleManager cada
// frame y lo consumen las herramientas acogidas para dibujarse ahi dentro (con
// su cabecera y su sidebar, pero sin telon, sin placa y sin sombra propias).
// `s_mmHostReady` se limpia al principio de DrawMenu: un rect de un frame viejo
// dibujaria la herramienta sobre un gestor que ya no esta.
static ImVec2 s_mmHostPos(0.0f, 0.0f);
static ImVec2 s_mmHostSize(0.0f, 0.0f);
static bool s_mmHostReady = false;
// Tamano ANIMADO del gestor: al acoger una herramienta crece (Theme Studio pide
// 1000px de contenido) y al volver a la lista recupera su medida.
static float s_mmWinW = 0.0f, s_mmWinH = 0.0f;

// Cierra absolutamente todas las ventanas/listas flotantes del menú. Se usa al
// entrar al Config Manager o Keybinds: en pantalla solo puede quedar un modal.
static void CloseAllWindows() {
  g_winClickGUI.open = g_winKeybinds.open = g_winTheme.open = false;
  g_winMovement.open = g_winPlayer.open = g_winRender.open = false;
  g_winWorld.open = g_winMisc.open = false;
  g_showKeybindsModal = false;
  g_showRewindModal = false;
  g_showConfigManager = false;
  g_showModuleManager = false;
  s_mmPage = MmPageNone;      // el gestor vuelve a abrirse en la lista
  s_mmHostReady = false;
  g_showSettingsModal = false;
  g_showResetConfirmModal = false;
  g_showContextMenu = false;
  g_sortDropdownOpen = false;
  g_showSpotlight = false;
  g_kbSubmenuOpen = false;
  g_clickSubmenuOpen = false;
  g_diSubmenuOpen = false;
  Render::DynamicIsland::CloseConfig();
  // CLOUD MUSIC: el submenu y las dos superficies del reproductor tambien
  // entran en el patron de exclusividad de los modales.
  g_musicSubmenuOpen = false;
  Render::MusicPlayer::CloseModal();
  Render::MusicPlayer::CloseSheet();
  s_kbFilterOpen = false;
}

// Memoria de estado de ventanas previas al abrir un modal exclusivo (Keybinds / Config Manager)
struct SavedWindowState {
  bool valid = false;
  bool clickGui = false;
  bool movement = false;
  bool player = false;
  bool render = false;
  bool world = false;
  bool misc = false;
  bool theme = false;
};
static SavedWindowState s_savedStateBeforeModal{};

static void SaveOpenStateAndCloseAll() {
  // Solo guardar el estado si no habia un modal ya abierto (para preservar el estado original)
  if (!g_showConfigManager && !g_showKeybindsModal && !g_showRewindModal && !g_showSpotlight && !g_showSettingsModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen() && !s_savedStateBeforeModal.valid) {
    s_savedStateBeforeModal.valid = true;
    s_savedStateBeforeModal.clickGui = g_winClickGUI.open;
    s_savedStateBeforeModal.movement = g_winMovement.open;
    s_savedStateBeforeModal.player = g_winPlayer.open;
    s_savedStateBeforeModal.render = g_winRender.open;
    s_savedStateBeforeModal.world = g_winWorld.open;
    s_savedStateBeforeModal.misc = g_winMisc.open;
    s_savedStateBeforeModal.theme = g_winTheme.open;
  }
  CloseAllWindows();
}

static void RestoreSavedOpenState() {
  if (s_savedStateBeforeModal.valid) {
    g_winClickGUI.open = s_savedStateBeforeModal.clickGui;
    g_winMovement.open = s_savedStateBeforeModal.movement;
    g_winPlayer.open = s_savedStateBeforeModal.player;
    g_winRender.open = s_savedStateBeforeModal.render;
    g_winWorld.open = s_savedStateBeforeModal.world;
    g_winMisc.open = s_savedStateBeforeModal.misc;
    g_winTheme.open = s_savedStateBeforeModal.theme;
    s_savedStateBeforeModal.valid = false;
  }
}

bool IsCapturingKeybind() { return g_capturingKeyIdx >= 0; }

// ---------------------------------------------------------------------------
// MODULE MANAGER: gestor central de modulos (2026-09-20)
// ---------------------------------------------------------------------------
// Con `Settings::moduleManager` activo (Ajustes > Interfaz) las 6 listas
// desplegables del ClickGUI NO se dibujan y este modal absorbe TODA la gestion
// de modulos: activar (switch por fila), configurar (la subconfig real del
// modulo), keybinds (chips con captura + restaurar) y buscar (CTRL+F). El
// buscador interno usa ModSearch (funcion pura, probada por un probe).
// Apagado, absolutamente nada cambia respecto al comportamiento anterior.
// (El estado vive ARRIBA, junto a los flags de ventanas: CloseAllWindows lo
// limpia y tiene que estar declarado antes.)

static void ModuleManagerOpen(int section, bool focusSearch) {
  SaveOpenStateAndCloseAll();
  g_showModuleManager = true;
  s_mmPage = MmPageNone;     // siempre entra por la LISTA de modulos
  s_mmSelected = -1;
  s_mmSection = (section < 0) ? 0 : (section > 5 ? 5 : section);
  // Las categorias en mantenimiento no tienen seccion: se cae a la primera.
  if (CatMaintenance(s_mmSection)) s_mmSection = 0;
  s_mmWantFocus = focusSearch;
  if (focusSearch) s_mmSearch[0] = 0;   // el buscador arranca limpio (CTRL+F)
}

static void ModuleManagerToggle(int section, bool focusSearch) {
  if (g_showModuleManager) {
    // Ya abierto: el dock reusa el mismo modal y solo cambia de seccion.
    if (section >= 0) s_mmSection = (section > 5 ? 5 : section);
    if (CatMaintenance(s_mmSection)) s_mmSection = 0;
    if (focusSearch) {
      s_mmWantFocus = true;
      s_mmSearch[0] = 0;
    }
    return;
  }
  ModuleManagerOpen(section, focusSearch);
}

static void ModuleManagerClose() {
  g_showModuleManager = false;
  s_mmWantFocus = false;
  RestoreSavedOpenState();
}

// ---------------------------------------------------------------------------
// Captura de keybinds SIN depender del feed de ImGui (ver el bloque de captura
// en DrawMenu). Devuelve el VK que acaba de pulsarse o 0. Usa el flanco de
// subida del estado real del teclado, asi funciona aunque ImGui no haya visto
// el WM_KEYDOWN. Se llama solo mientras hay una captura abierta.
// ---------------------------------------------------------------------------
static int RawKeyPressedVK() {
  static bool s_prev[256] = {};
  static int s_captureFor = -1;
  if (s_captureFor != g_capturingKeyIdx) {
    // Primera llamada de esta captura: memoriza lo que YA estaba pulsado para
    // no asignar una tecla que el usuario tenia sujeta de antes.
    s_captureFor = g_capturingKeyIdx;
    for (int vk = 0x08; vk < 256; ++vk) s_prev[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    return 0;
  }
  for (int vk = 0x08; vk < 256; ++vk) {
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool justPressed = down && !s_prev[vk];
    s_prev[vk] = down;
    if (justPressed) return vk;
  }
  return 0;
}
bool HandleMenuEscape() {
  // 0. Captura de keybind abierta: ESC la cancela (el bind queda como estaba).
  //    Es un modo explicito del usuario, asi que manda sobre cualquier cierre:
  //    antes ESC cerraba primero el Spotlight y la captura se quedaba abierta.
  if (g_capturingKeyIdx >= 0) {
    g_capturingKeyIdx = -1;
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // Renombrado de clip en Cloud Rewind: ESC cancela la edicion sin cerrar.
  if (s_rwRename >= 0) {
    s_rwRename = -1;
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // 1. Si el submenu del teclado está abierto, cerrarlo
  if (g_kbSubmenuOpen) {
    g_kbSubmenuOpen = false;
    return true;
  }
  // 0b. Si la barra de categorias está abierta, cerrarla (las listas quedan abiertas)
  if (g_clickSubmenuOpen) {
    g_clickSubmenuOpen = false;
    return true;
  }
  // 0b2. Submenu Dynamic Island
  if (g_diSubmenuOpen) {
    g_diSubmenuOpen = false;
    return true;
  }
  // 0b2b. Submenu Cloud Music
  if (g_musicSubmenuOpen) {
    g_musicSubmenuOpen = false;
    return true;
  }
  // 0b3. Panel de configuración de Dynamic Island
  if (Render::DynamicIsland::IsConfigOpen()) {
    Render::DynamicIsland::CloseConfig();
    return true;
  }
  // 0b3b. Sheet de ajustes visuales de Cloud Music
  if (Render::MusicPlayer::IsSheetOpen()) {
    Render::MusicPlayer::CloseSheet();
    return true;
  }
  // 0c. Panel de filtros del buscador de Keybinds: se cierra el primero.
  if (s_kbFilterOpen) {
    s_kbFilterOpen = false;
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // 0b. Si el Spotlight está abierto, cerrarlo
  if (g_showSpotlight) {
    g_showSpotlight = false;
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // 0d. GESTOR CENTRAL DE MODULOS: ESC es el boton "Volver" y despues "Salir".
  //     Con una subconfig de modulo abierta vuelve a la lista (consume la tecla);
  //     si ya estas en la lista, devuelve false para que el menu se cierre como
  //     siempre.
  if (g_showModuleManager) {
    // 0d.1 La confirmacion de "restaurar keybinds" se dibuja ENCIMA del gestor
    //      cuando su pagina de Keybinds esta acogida: ESC la cierra primero.
    if (g_showResetConfirmModal) {
      g_showResetConfirmModal = false;
      Sound::Play(Sound::Kind::Close);
      return true;
    }
    // Con una HERRAMIENTA acogida (Keybinds, Theme Studio, Ajustes...) ESC
    // vuelve a la LISTA de modulos: el gestor no secuestra la tecla, el
    // siguiente ESC cierra el menu como con cualquier otra ventana.
    if (s_mmPage != MmPageNone) {
      s_mmPage = MmPageNone;
      Sound::Play(Sound::Kind::Close);
      return true;
    }
    if (s_mmSelected >= 0) {
      s_mmSelected = -1;
      Sound::Play(Sound::Kind::Close);
      return true;
    }
    return false;
  }
  // 2. Si el modal de confirmacion de restaurar esta abierto, cerrarlo
  if (g_showResetConfirmModal) {
    g_showResetConfirmModal = false;
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // 2b. Modal de Cloud Music (reproductor): se cierra y restaura las ventanas
  //     previas. CloseModal ya suena por su cuenta.
  if (Render::MusicPlayer::IsModalOpen()) {
    Render::MusicPlayer::CloseModal();
    RestoreSavedOpenState();
    return true;
  }
  // 3. Si el modal de Keybinds esta abierto, cerrarlo y restaurar ventanas previas
  if (g_showKeybindsModal) {
    g_showKeybindsModal = false;
    RestoreSavedOpenState();
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // 3b. Cloud Rewind: se cierra (player incluido) y restaura las ventanas.
  if (g_showRewindModal) {
    g_showRewindModal = false;
    RewindClosePlayer();
    RestoreSavedOpenState();
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // 4. Si el Config Manager esta abierto, cerrarlo y restaurar ventanas previas
  if (g_showConfigManager) {
    g_showConfigManager = false;
    RestoreSavedOpenState();
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // 4b. Theme Studio (modal): se cierra y restaura las ventanas previas
  if (g_winTheme.open) {
    g_winTheme.open = false;
    RestoreSavedOpenState();
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  // 5. Si el modal de configuracion general esta abierto, cerrarlo
  if (g_showSettingsModal) {
    g_showSettingsModal = false;
    RestoreSavedOpenState();
    Sound::Play(Sound::Kind::Close);
    return true;
  }
  return false;
}

static std::string CfgLower(std::string v) {
  for (auto& ch : v) ch = (char)tolower((unsigned char)ch);
  return v;
}
static std::string CfgTrim(const std::string& v) {
  const size_t a = v.find_first_not_of(" \t\r\n");
  const size_t b = v.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
}

// --- Informacion REAL de perfiles .json/.cfg del disco. El Config Manager ya no
//     inventa configs T("de comunidad"): solo muestra datos verdaderos. ---
struct CfgFileInfo {
  std::string file;    // ruta real (absoluta o relativa a la carpeta del juego)
  std::string title;   // nombre sin extension
  std::string when;    // ultima modificacion "dd/mm hh:mm"
  std::string size;    // tamano legible
  std::time_t stamp;   // para ordenar por mas reciente
  bool isMain;         // config principal del cliente
  bool external;       // vive fuera del cliente (~/.slinky): solo lectura
};

static std::filesystem::path CfgProfilePath(const std::string& nm) {
  // Misma carpeta/extension que Profiles::Save (perfiles Slinky-compatibles).
  return std::filesystem::path("CloudClient") / "configs" / (nm + ".json");
}

static void CfgStatPath(const std::filesystem::path& p, std::string& when, std::string& size,
                        std::time_t& stamp) {
  when = "--"; size = "--"; stamp = 0;
  std::error_code ec;
  const auto wt = std::filesystem::last_write_time(p, ec);
  if (!ec) {
    const auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        wt - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
    const std::time_t tt = std::chrono::system_clock::to_time_t(sctp);
    stamp = tt;
    struct tm lt;
    localtime_s(&lt, &tt);
    char buf[24];
    std::strftime(buf, sizeof(buf), "%d/%m %H:%M", &lt);
    when = buf;
  }
  const auto sz = std::filesystem::file_size(p, ec);
  if (!ec) {
    char buf[24];
    if (sz >= 1024) snprintf(buf, sizeof(buf), "%.1f KB", (double)sz / 1024.0);
    else snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)sz);
    size = buf;
  }
}

static std::string CfgLowerStr(std::string v) {
  std::transform(v.begin(), v.end(), v.begin(),
                 [](unsigned char c) { return (char)std::tolower(c); });
  return v;
}

// Un .json solo interesa al Config Manager si parece un perfil de Slinky o del
// cliente; asi la carpeta del juego no llena la lista con JSON ajenos.
static bool CfgLooksLikeProfile(const std::filesystem::path& p) {
  if (CfgLowerStr(p.filename().string()).find("slinky") != std::string::npos) return true;
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::string text;
  text.resize(16384);
  f.read(text.data(), (std::streamsize)text.size());
  text.resize((size_t)f.gcount());
  return text.find("\"cloud_client\"") != std::string::npos ||
         text.find("\"modules\"") != std::string::npos ||
         text.find("\"Aim Assist\"") != std::string::npos ||
         text.find("\"Player ESP\"") != std::string::npos;
}

static std::vector<CfgFileInfo> CfgScanLocalFiles() {
  std::vector<CfgFileInfo> out;
  std::unordered_set<std::string> seen;
  auto addPath = [&](const std::filesystem::path& path, bool main, bool trusted = false,
                     bool external = false) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) return;
    std::string ext = CfgLowerStr(path.extension().string());
    if (ext != ".cfg" && ext != ".json") return;
    if (ext == ".json" && !main && !trusted && !CfgLooksLikeProfile(path)) return;
    const std::filesystem::path abs = std::filesystem::absolute(path, ec).lexically_normal();
    const std::string key = CfgLowerStr((ec ? path : abs).string());
    if (!seen.insert(key).second) return;

    CfgFileInfo fi;
    fi.file = (ec ? path : abs).string();
    fi.title = path.stem().string();
    fi.isMain = main;
    fi.external = external;
    CfgStatPath(ec ? path : abs, fi.when, fi.size, fi.stamp);
    out.push_back(std::move(fi));
  };

  addPath("cloudclient.cfg", true);
  const std::filesystem::path dirs[] = {
    ".", "CloudClient/configs", "config"
  };
  for (const auto& dir : dirs) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, ec);
    if (ec) continue;
    const bool trusted = (dir == std::filesystem::path("CloudClient/configs"));
    for (const auto& entry : it) {
      std::error_code ec2;
      if (!entry.is_regular_file(ec2) || ec2) continue;
      addPath(entry.path(), false, trusted);
    }
  }

  // Perfiles nativos de Slinky: ~/.slinky/profiles/*.json y su config global.
  if (const char* home = std::getenv("USERPROFILE")) {
    const std::filesystem::path slinky = std::filesystem::path(home) / ".slinky";
    std::error_code ec;
    std::filesystem::directory_iterator it(slinky / "profiles", ec);
    if (!ec) {
      for (const auto& entry : it) {
        std::error_code ec2;
        if (!entry.is_regular_file(ec2) || ec2) continue;
        addPath(entry.path(), false, true, true);
      }
    }
    addPath(slinky / "slinky-semantic.json", false, true, true);
  }

  std::stable_sort(out.begin(), out.end(), [](const CfgFileInfo& a, const CfgFileInfo& b) {
    if (a.isMain != b.isMain) return a.isMain;   // la principal primero
    return a.stamp > b.stamp;                    // resto: mas recientes primero
  });
  return out;
}

// ---------------------------------------------------------------------------
// Definición unificada de módulos
// ---------------------------------------------------------------------------
struct ModuleInfo {
  std::string id;
  std::string name;
  std::string desc;
  int cat; // 0..5
  bool* pEnabled;
  int* pKey;
  // Slider opcional
  bool hasSlider;
  const char* sliderLabel;
  float* pSliderVal;
  float sliderMin;
  float sliderMax;
  float sliderStep;
  const char* sliderUnit;
};

static std::string KeyToStr(int vk, const std::string& modId = "") {
  if (vk == 0) return "—";
  if (modId == "killaura" && (vk == 'K' || vk == ('K' | 0x1000) || vk == 'X' || vk == ('X' | 0x1000))) return "LSHIFT+K";
  if (modId == "freecam" && (vk == 'C' || vk == ('C' | 0x2000))) return "LALT+C";
  if (vk == VK_LSHIFT) return "LSHIFT";
  if (vk == VK_RSHIFT) return "RSHIFT";
  if (vk == VK_SHIFT)  return "SHIFT";
  if (vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_CONTROL) return "CTRL";
  if (vk == VK_LMENU || vk == VK_RMENU || vk == VK_MENU) return "ALT";
  if (vk == VK_SPACE) return "SPACE";
  if (vk == VK_INSERT) return "INS";
  if (vk == VK_DELETE) return "DEL";
  if (vk >= 'A' && vk <= 'Z') return std::string(1, (char)vk);
  if (vk >= '0' && vk <= '9') return std::string(1, (char)vk);
  char buf[16];
  snprintf(buf, sizeof(buf), "KEY_%d", vk);
  return buf;
}

// ---------------------------------------------------------------------------
// Multiplicador global de animaciones (Theme Studio > Movimiento). Se sincroniza
// una vez por frame en DrawMenu desde Settings::uiAnimSpeed, igual que el
// volumen de los sonidos: asi los ~60 sitios que llaman a los helpers de easing
// no necesitan saber de donde viene la velocidad. 1.0 = ritmo de fabrica.
// ---------------------------------------------------------------------------
static float g_animScale = 1.0f;

// ---------------------------------------------------------------------------
// Animaciones de hover persistentes por clave (botones, filas, toggles, dock).
// Devuelven un float 0..1 que se acerca a su objetivo con velocidad distinta
// al entrar (rapida) y al salir (suave): la base de todos los micro-detalles.
// ---------------------------------------------------------------------------
static float& HoverAnim(const std::string& key) {
  static std::unordered_map<std::string, float> s_map;
  return s_map[key];
}
static float EaseHover(float& v, bool active, float dt, float up = 11.0f, float dn = 7.5f) {
  dt *= g_animScale;   // velocidad global (Theme Studio > Movimiento)
  const float want = active ? 1.0f : 0.0f;
  const float sp = (want > v) ? dt * up : dt * dn;
  v += (std::max)(-sp, (std::min)(sp, want - v));
  if (v < 0.0f) v = 0.0f;
  if (v > 1.0f) v = 1.0f;
  return v;
}
static float Smooth01(float x) {
  x = (std::max)(0.0f, (std::min)(1.0f, x));
  return x * x * (3.0f - 2.0f * x);
}

// ---------------------------------------------------------------------------
// APARICION / FUNDIDO por superficie (ventanas, dropdowns, dock, modales).
//
// Todo el panel se dibuja a mano con colores literales, asi que en vez de
// reescribir cientos de colores se guarda un progreso 0..1 por superficie y,
// justo antes de cerrar el frame, se escala el canal alfa de los vertices ya
// emitidos (vidrio, textos, iconos, sliders) en una sola pasada. El resultado:
// cualquier panel entra y sale con fundido y deslizamiento sin tocar su diseño.
// ---------------------------------------------------------------------------
static float& AppearAnim(const std::string& key) {
  static std::unordered_map<std::string, float> s_map;
  return s_map[key];
}

// Progreso 0..1 de aparicion. Sube rapido al abrir y baja algo mas lento al
// cerrar; con "reducir movimiento" el estado se aplica al instante.
static float EaseAppear(const std::string& key, bool open, float dt, float up = 11.0f, float dn = 15.0f) {
  float& v = AppearAnim(key);
  if (!g_visualTheme.motion) {
    v = open ? 1.0f : 0.0f;
    return v;
  }
  dt *= g_animScale;   // velocidad global (Theme Studio > Movimiento)
  const float want = open ? 1.0f : 0.0f;
  const float sp = (want > v) ? dt * up : dt * dn;
  v += (std::max)(-sp, (std::min)(sp, want - v));
  if (v < 0.0f) v = 0.0f;
  if (v > 1.0f) v = 1.0f;
  return v;
}

// Escala el alfa de los vertices [firstVertex, fin) de un draw list: funde
// exactamente lo dibujado desde ese punto, sin tocar el resto del frame.
static void FadeVertsFrom(ImDrawList* d, int firstVertex, float alpha) {
  if (!d || alpha >= 0.999f) return;
  if (alpha < 0.0f) alpha = 0.0f;
  for (int i = firstVertex; i < d->VtxBuffer.Size; i++) {
    ImDrawVert& v = d->VtxBuffer[i];
    const ImU32 a = (v.col & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
    v.col = (v.col & ~IM_COL32_A_MASK) | ((ImU32)(a * alpha) << IM_COL32_A_SHIFT);
  }
}

// Igual que FadeVertsFrom, pero para una ventana completa ya cerrada con End().
static void FadeWindowDrawList(const char* winName, float alpha) {
  if (alpha >= 0.999f) return;
  ImGuiWindow* win = ImGui::FindWindowByName(winName);
  if (!win || !win->DrawList) return;
  FadeVertsFrom(win->DrawList, 0, alpha);
}

// Modula el alfa de un color literal: necesario para sombras y halos que van a
// la lista de fondo (fuera del draw list de la ventana que se esta fundiendo).
static inline ImU32 FadeCol(ImU32 c, float mul) {
  if (mul >= 0.999f) return c;
  if (mul <= 0.0f) return c & ~IM_COL32_A_MASK;
  const ImU32 a = (c & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
  return (c & ~IM_COL32_A_MASK) | ((ImU32)(a * mul) << IM_COL32_A_SHIFT);
}

// Mueve el cursor a `pos` DEJANDO ese punto registrado como contenido de la
// ventana. ImGui avisa (assert recuperable "Code uses SetCursorPos()/
// SetCursorScreenPos() to extend window/parent boundaries") cuando se mueve el
// cursor sin enviar un item despues, y al ser un Dummy el que avanza la linea
// tampoco sirve para conservar la X. Los widgets de abajo posicionan todo en
// absoluto, asi que registrar la posicion a mano conserva la Y contractual que
// esperan las columnas del menu y silencia el aviso sin mover nada.
static inline void SetCursorAfterWidget(const ImVec2& pos) {
  ImGuiWindow* w = ImGui::GetCurrentWindow();
  w->DC.CursorPos = pos;
  w->DC.CursorMaxPos = ImMax(w->DC.CursorMaxPos, pos);
  w->DC.IsSetPos = false;
}

// ---------------------------------------------------------------------------
// Helper de Switches y Sliders Personalizados (Exactos de preview.html)
// ---------------------------------------------------------------------------
static bool CustomSwitchSmall(const char* id, bool* pVal) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  float w = 31.0f;
  float h = 17.0f;

  ImGui::PushID(id);
  ImGui::InvisibleButton("##sw_sm_btn", ImVec2(w, h));
  bool clicked = ImGui::IsItemClicked();
  if (ImGui::IsItemHovered()) Sound::Hover(std::string("sws::").append(id).c_str());
  if (clicked) {
    *pVal = !(*pVal);
    Sound::Play(Sound::Kind::Toggle);
  }
  ImGui::PopID();

  ImDrawList* d = ImGui::GetWindowDrawList();
  bool on = *pVal;

  // Progreso animado del thumb (0=apagado, 1=encendido): entrada rapida,
  // retorno suave. Color y posicion se interpolan con el mismo progreso.
  float& k = HoverAnim(std::string("sws::") + id);
  {
    const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
    const float want = on ? 1.0f : 0.0f;
    const float sp = (want > k) ? dt * 13.0f : dt * 9.0f;
    k += (std::max)(-sp, (std::min)(sp, want - k));
    if (k < 0.0f) k = 0.0f;
    if (k > 1.0f) k = 1.0f;
  }
  const float ke = Smooth01(k);

  const int hovBoost = ImGui::IsItemHovered() ? 12 : 0;
  float thumbR = 5.5f;
  const float offX = p.x + 2.5f + thumbR;
  const float onX = p.x + 13.0f + 2.5f + thumbR;
  const float thumbX = offX + (onX - offX) * ke;
  const float thumbY = p.y + 3.0f + thumbR;

  if (ke < 0.999f) {
    const float o = 1.0f - ke;
    d->AddRectFilled(p, ImVec2(p.x + w, p.y + h), C32(255, 255, 255, (int)(20 * o) + hovBoost), 8.5f);
    d->AddRect(p, ImVec2(p.x + w, p.y + h), C32(255, 255, 255, (int)(30 * o) + hovBoost), 8.5f, 1.0f, 0);
    d->AddCircleFilled(ImVec2(thumbX, thumbY), thumbR, C32(183, 188, 195, (int)(255 * o)));
  }
  if (ke > 0.001f) {
    d->AddRectFilled(p, ImVec2(p.x + w, p.y + h), Visual::Accent(g_visualTheme, 0.18f * ke), 8.5f);
    d->AddRect(p, ImVec2(p.x + w, p.y + h), Visual::Accent(g_visualTheme, 0.32f * ke), 8.5f, 1.0f, 0);
    d->AddCircleFilled(ImVec2(thumbX, thumbY), thumbR + 2.8f,
                       Visual::Accent(g_visualTheme, 0.30f * ke * g_visualTheme.glow));
    d->AddCircleFilled(ImVec2(thumbX, thumbY), thumbR * (0.9f + 0.1f * ke), COL_SPECTRAL);
  }

  return clicked;
}

// Slider de barra puro para Theme Studio (cg-slider-track sin etiquetas internas)
static bool CustomTrackSlider(const char* id, float* pVal, float minVal, float maxVal, float step) {
  if (!pVal) return false;
  float curVal = *pVal;
  bool changed = false;

  float availW = (std::min)(ImGui::GetContentRegionAvail().x, ImGui::CalcItemWidth());
  ImVec2 trackPos = ImGui::GetCursorScreenPos();
  float trackH = 14.0f;
  ImDrawList* d = ImGui::GetWindowDrawList();

  ImGui::PushID(id);
  ImGui::InvisibleButton("##track_btn", ImVec2(availW, trackH));

  bool active = ImGui::IsItemActive();
  if (ImGui::IsItemHovered()) Sound::Hover(id);
  if (active && ImGui::IsMouseDown(0)) {
    float mx = ImGui::GetIO().MousePos.x;
    float pct = (mx - trackPos.x) / availW;
    pct = (std::max)(0.0f, (std::min)(1.0f, pct));
    float newVal = minVal + pct * (maxVal - minVal);
    if (step > 0.0f) newVal = roundf(newVal / step) * step;
    if (fabsf(newVal - *pVal) > 0.0001f) {
      *pVal = newVal;
      changed = true;
    }
  }
  ImGui::PopID();

  float barY = trackPos.y + (trackH - 4.0f) * 0.5f;
  // Inset oscuro (recibe contenido): más hundido que la superficie.
  d->AddRectFilled(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + availW, barY + 4.0f),
                   C32(0, 0, 0, 52), 4.0f);
  d->AddRectFilled(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + availW, barY + 4.0f),
                   C32(255, 255, 255, 12), 4.0f);
  d->AddRect(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + availW, barY + 4.0f),
             C32(255, 255, 255, 18), 4.0f, 1.0f, 0);

  float pct = (*pVal - minVal) / (maxVal - minVal);
  pct = (std::max)(0.0f, (std::min)(1.0f, pct));
  float fillW = pct * availW;

  // fill: background:rgba(var(--spectral-rgb),.55);
  if (fillW > 0.0f) {
    d->AddRectFilled(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + fillW, barY + 4.0f),
                     Visual::Accent(g_visualTheme, .55f), 4.0f);
    // Sheen superior del llenado (look vidrio).
    d->AddRectFilled(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + fillW, barY + 1.4f),
                     C32(255, 255, 255, 44), 2.0f);
  }

  // thumb: background:var(--spectral); width:11px; height:11px; + halo reactivo
  const bool thumbHot = ImGui::IsItemHovered() || active;
  float& ht = HoverAnim(std::string("trs::") + id);
  EaseHover(ht, thumbHot, ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f);
  float thumbX = trackPos.x + fillW;
  float thumbY = trackPos.y + trackH * 0.5f;
  const float tr = 5.5f + 1.4f * Smooth01(ht);
  d->AddCircleFilled(ImVec2(thumbX, thumbY), tr + 3.0f,
                     Visual::Accent(g_visualTheme, (0.20f + 0.20f * Smooth01(ht)) * g_visualTheme.glow));
  d->AddCircleFilled(ImVec2(thumbX, thumbY), tr, COL_SPECTRAL);
  d->AddCircleFilled(ImVec2(thumbX - tr * 0.28f, thumbY - tr * 0.34f), tr * 0.30f, C32(255, 255, 255, 165));

  ImGui::Dummy(ImVec2(0, 4.0f));
  return changed;
}

// Secuencia por frame: los sliders historicos solo reciben la etiqueta visible y
// hay modulos (Velocity, Criticals...) con dos "Chance"/"FOV". ImGui necesita un
// ID unico por widget visible; el sufijo se reinicia al empezar cada DrawMenu,
// asi el ID sigue siendo estable entre frames y se puede arrastrar.
static int g_widgetSeq = 0;

static bool CustomSliderCompact(const char* label, float* pVal, float minVal, float maxVal, float step, const char* unit) {
  if (!pVal) return false;
  float curVal = *pVal;
  bool changed = false;

  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 curPos = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();

  char valBuf[32];
  if (step < 0.001f) snprintf(valBuf, sizeof(valBuf), "%.3f%s", curVal, unit ? unit : "");
  else if (step < 1.0f) snprintf(valBuf, sizeof(valBuf), "%.1f%s", curVal, unit ? unit : "");
  else snprintf(valBuf, sizeof(valBuf), "%.0f%s", curVal, unit ? unit : "");

  // ---- Tarjeta oscura solida: etiqueta + valor arriba, pista interactiva abajo.
  const float padX = 9.0f;
  const float cardH = 47.0f;
  const float trackX0 = curPos.x + padX;
  const float trackW = (std::max)(40.0f, availW - padX * 2.0f);
  const float barH = 6.0f;
  const float barY = curPos.y + cardH - 18.0f;

  char cardId[192];
  snprintf(cardId, sizeof(cardId), "##sld_%s_%d", label, g_widgetSeq++);
  ImGui::SetCursorScreenPos(curPos);
  ImGui::InvisibleButton(cardId, ImVec2(availW, cardH));
  bool hovered = ImGui::IsItemHovered();
  bool active = ImGui::IsItemActive();
  if (hovered) Sound::Hover(cardId);
  if (active && ImGui::IsMouseDown(0)) {
    float mx = ImGui::GetIO().MousePos.x;
    float pct = (mx - trackX0) / trackW;
    pct = (std::max)(0.0f, (std::min)(1.0f, pct));
    float newVal = minVal + pct * (maxVal - minVal);
    if (step > 0.0f) newVal = roundf(newVal / step) * step;
    if (fabsf(newVal - *pVal) > 0.0001f) {
      *pVal = newVal;
      changed = true;
    }
  }

  char animId[64];
  snprintf(animId, sizeof(animId), "slc_h::%s", label);
  float& ht = HoverAnim(animId);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  EaseHover(ht, hovered || active, dt);
  const float hte = Smooth01(ht);

  // Contenedor: fill solido + filo claro + hairline cenital (sin vidrio).
  const ImVec2 c1(curPos.x + availW, curPos.y + cardH);
  d->AddRectFilled(curPos, c1, hte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(curPos, c1, hte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(curPos.x + bc, curPos.y + 0.5f), ImVec2(c1.x - bc, curPos.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * hte)), 1.0f);
  }

  // Texto: etiqueta a la izquierda, valor en blanco a la derecha.
  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(curPos.x + padX, curPos.y + 8.0f), hte > 0.01f ? SUB_LABEL_HOV : SUB_LABEL, label);
  ImVec2 valSz = ImGui::CalcTextSize(valBuf);
  d->AddText(ImVec2(c1.x - padX - valSz.x, curPos.y + 8.0f), SUB_VALUE, valBuf);
  if (g_bodyFont) ImGui::PopFont();

  // Pista hundida + relleno rojo (estado activo del navbar).
  d->AddRectFilled(ImVec2(trackX0, barY), ImVec2(trackX0 + trackW, barY + barH), SUB_TRACK, barH * 0.5f);
  d->AddRect(ImVec2(trackX0, barY), ImVec2(trackX0 + trackW, barY + barH), SUB_TRACK_EDGE, barH * 0.5f, 1.0f, 0);

  float pct = (*pVal - minVal) / (fabsf(maxVal - minVal) > 0.0001f ? (maxVal - minVal) : 1.0f);
  pct = (std::max)(0.0f, (std::min)(1.0f, pct));
  float fillW = pct * trackW;

  if (fillW > 0.5f) {
    if (g_visualTheme.glow > 0.01f) {
      Visual::OuterGlow(d, ImVec2(trackX0, barY), ImVec2(trackX0 + fillW, barY + barH), 3.0f,
                        WithA(SUB_RED, (int)(72 * g_visualTheme.glow)), 1.0f, 3.0f);
    }
    d->AddRectFilled(ImVec2(trackX0, barY), ImVec2(trackX0 + fillW, barY + barH), SUB_RED, barH * 0.5f);
    d->AddRectFilled(ImVec2(trackX0 + 1.0f, barY + 1.0f), ImVec2(trackX0 + fillW - 1.0f, barY + 2.6f),
                     C32(255, 255, 255, 56), 1.0f);
  }

  // Thumb: pastilla blanca con anillo rojo; el halo crece en hover.
  const float thumbX = trackX0 + fillW;
  const float thumbY = barY + barH * 0.5f;
  const float tr = 5.4f + 1.5f * hte;
  d->AddCircleFilled(ImVec2(thumbX, thumbY), tr + 2.6f,
                     WithA(SUB_RED, (int)((40 + 46 * hte) * g_visualTheme.glow)));
  d->AddCircleFilled(ImVec2(thumbX, thumbY), tr, C32(255, 255, 255, 255));
  d->AddCircle(ImVec2(thumbX, thumbY), tr + 0.7f, SUB_RED, 24, 1.2f);

  // Cierra el widget en la misma Y de siempre, dejando la posicion registrada
  // (antes quedaba un SetCursorScreenPos sin item: assert de ImGui).
  SetCursorAfterWidget(ImVec2(curPos.x, curPos.y + cardH + 5.0f));
  return changed;
}

static bool CustomSwitch(const char* id, bool* pVal) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  // Switch: width:36px; height:21px;
  float w = 36.0f;
  float h = 21.0f;

  ImGui::PushID(id);
  ImGui::InvisibleButton("##sw_btn", ImVec2(w, h));
  bool clicked = ImGui::IsItemClicked();
  if (ImGui::IsItemHovered()) Sound::Hover(std::string("sw::").append(id).c_str());
  if (clicked) {
    *pVal = !(*pVal);
    Sound::Play(Sound::Kind::Toggle);
  }
  ImGui::PopID();

  ImDrawList* d = ImGui::GetWindowDrawList();
  bool on = *pVal;

  // Track: capa hundida (SUB_TRACK) cuando esta apagado; al encender se vuelve
  // el rojo del navbar (SUB_RED) con el mismo filo cenital que los demas
  // controles del menu nuevo. Antes usaba Visual::Accent y en el modal de
  // Ajustes el estado ON salia menta/azulado, fuera del lenguaje rojo.
  // Progreso animado del thumb: el switch se desliza en lugar de saltar.
  float& k = HoverAnim(std::string("sw::") + id);
  {
    const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
    const float want = on ? 1.0f : 0.0f;
    const float sp = (want > k) ? dt * 13.0f : dt * 9.0f;
    k += (std::max)(-sp, (std::min)(sp, want - k));
    if (k < 0.0f) k = 0.0f;
    if (k > 1.0f) k = 1.0f;
  }
  const float ke = Smooth01(k);

  if (ke < 0.999f) {
    const float o = 1.0f - ke;
    d->AddRectFilled(p, ImVec2(p.x + w, p.y + h), FadeCol(SUB_TRACK, o), 10.5f);
    d->AddRect(p, ImVec2(p.x + w, p.y + h), FadeCol(SUB_TRACK_EDGE, o), 10.5f, 1.0f, 0);
  }
  if (ke > 0.001f) {
    if (g_visualTheme.glow > 0.01f) {
      Visual::OuterGlow(d, p, ImVec2(p.x + w, p.y + h), 9.0f,
                        WithA(SUB_RED, (int)(86 * ke * g_visualTheme.glow)), 1.0f, 3.5f);
    }
    d->AddRectFilled(p, ImVec2(p.x + w, p.y + h), SUB_RED, 10.5f);
    d->AddRect(p, ImVec2(p.x + w, p.y + h), C32(0, 0, 0, (int)(140 * ke)), 10.5f, 1.0f, 0);
    d->AddLine(ImVec2(p.x + 5.0f, p.y + 0.5f), ImVec2(p.x + w - 5.0f, p.y + 0.5f),
               C32(255, 255, 255, (int)(110 * ke)), 1.0f);
  }

  // Thumb: disco claro que se funde a blanco puro al encender; con el rojo
  // lleva la sombra proyectada del diseno nuevo (igual que CustomSubToggle).
  const float thumbR = 7.5f;
  const float offX = p.x + 2.5f + thumbR;
  const float onX = p.x + 18.5f + thumbR;
  const float thumbX = offX + (onX - offX) * ke;
  const float thumbY = p.y + 3.0f + thumbR;

  if (ke < 0.999f) {
    d->AddCircleFilled(ImVec2(thumbX, thumbY), thumbR,
                       C32(178, 184, 192, (int)(255 * (1.0f - ke))));
  }
  if (ke > 0.001f) {
    d->AddCircleFilled(ImVec2(thumbX + 0.5f, thumbY + 1.2f), thumbR,
                       C32(0, 0, 0, (int)(90 * ke)));
    d->AddCircleFilled(ImVec2(thumbX, thumbY), thumbR,
                       C32(255, 255, 255, (int)(255 * ke)));
    d->AddCircleFilled(ImVec2(thumbX - 1.2f, thumbY - 1.2f), 1.5f,
                       C32(255, 255, 255, (int)(180 * ke)));
  }

  return clicked;
}

static bool CustomSlider(const char* label, float* pVal, float minVal, float maxVal, float step, const char* unit) {
  float curVal = *pVal;
  bool changed = false;

  float availW = ImGui::GetContentRegionAvail().x;
  ImVec2 curPos = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();

  char valBuf[32];
  if (step < 1.0f) snprintf(valBuf, sizeof(valBuf), "%.1f%s", curVal, unit ? unit : "");
  else snprintf(valBuf, sizeof(valBuf), "%.0f%s", curVal, unit ? unit : "");

  // Label: cg-slider-label: mono 10px #8d939c; value: bold white
  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(curPos, C32(141, 147, 156, 255), label);
  ImVec2 valSz = ImGui::CalcTextSize(valBuf);
  d->AddText(ImVec2(curPos.x + availW - valSz.x, curPos.y), C32(241, 244, 245, 255), valBuf);
  if (g_bodyFont) ImGui::PopFont();

  ImGui::Dummy(ImVec2(availW, 14.0f));

  // cg-slider-track: height:14px; base:4px; thumb:11px
  ImVec2 trackPos = ImGui::GetCursorScreenPos();
  float trackH = 14.0f;
  ImGui::InvisibleButton(label, ImVec2(availW, trackH));

  bool active = ImGui::IsItemActive();
  if (ImGui::IsItemHovered()) Sound::Hover(label);
  if (active && ImGui::IsMouseDown(0)) {
    float mx = ImGui::GetIO().MousePos.x;
    float pct = (mx - trackPos.x) / availW;
    pct = (std::max)(0.0f, (std::min)(1.0f, pct));
    float newVal = minVal + pct * (maxVal - minVal);
    if (step > 0.0f) newVal = roundf(newVal / step) * step;
    if (fabsf(newVal - *pVal) > 0.0001f) {
      *pVal = newVal;
      changed = true;
    }
  }

  float barY = trackPos.y + (trackH - 4.0f) * 0.5f;
  // Base bar: height:4px; border-radius:4px; background:var(--elevated-2); border:1px solid var(--border-soft);
  d->AddRectFilled(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + availW, barY + 4.0f),
                   C32(32, 37, 43, 255), 4.0f);
  d->AddRect(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + availW, barY + 4.0f),
             C32(255, 255, 255, 26), 4.0f, 1.0f, 0);

  float pct = (*pVal - minVal) / (maxVal - minVal);
  pct = (std::max)(0.0f, (std::min)(1.0f, pct));
  float fillW = pct * availW;

  // Fill bar: linear-gradient(90deg,rgba(143,243,214,.55),var(--spectral)); box-shadow:0 0 10px rgba(143,243,214,.5)
  if (fillW > 0.0f) {
    d->AddRectFilled(ImVec2(trackPos.x, barY - 1.0f), ImVec2(trackPos.x + fillW, barY + 5.0f),
                     Visual::Accent(g_visualTheme, .22f * g_visualTheme.glow), 4.0f);
    d->AddRectFilled(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + fillW, barY + 4.0f),
                     COL_SPECTRAL, 4.0f);
    // Sheen superior del llenado (micro-brillo de vidrio).
    d->AddRectFilled(ImVec2(trackPos.x, barY), ImVec2(trackPos.x + fillW, barY + 1.4f),
                     C32(255, 255, 255, 46), 2.0f);
  }

  // Thumb: width:11px; height:11px; border-radius:50%; background:var(--spectral); box-shadow:0 0 8px rgba(143,243,214,.65)
  const bool thumbHot = ImGui::IsItemHovered() || active;
  float& ht = HoverAnim(std::string("slr::") + label);
  EaseHover(ht, thumbHot, ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f);
  float thumbX = trackPos.x + fillW;
  float thumbY = trackPos.y + trackH * 0.5f;
  const float tr = 5.5f + 1.5f * Smooth01(ht);
  d->AddCircleFilled(ImVec2(thumbX, thumbY), tr + 2.5f,
                     Visual::Accent(g_visualTheme, (0.32f + 0.18f * Smooth01(ht)) * g_visualTheme.glow));
  d->AddCircleFilled(ImVec2(thumbX, thumbY), tr, COL_SPECTRAL);
  d->AddCircleFilled(ImVec2(thumbX - tr * 0.28f, thumbY - tr * 0.34f), tr * 0.30f, C32(255, 255, 255, 165));

  ImGui::Dummy(ImVec2(0, 4.0f));
  return changed;
}

// ---------------------------------------------------------------------------
// SUBCONFIGURACIONES MODERNAS DE MÓDULOS (Estilo referencia: limpio, sin solapamientos)
// ---------------------------------------------------------------------------
static bool CustomDualSlider(const char* id, const char* label, float* pMinVal, float* pMaxVal, float minBound, float maxBound, float step, const char* unit) {
  if (!pMinVal || !pMaxVal) return false;
  bool changed = false;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 curPos = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();

  char valBuf[48];
  if (step < 1.0f) snprintf(valBuf, sizeof(valBuf), "%.1f - %.1f %s", *pMinVal, *pMaxVal, unit ? unit : "");
  else snprintf(valBuf, sizeof(valBuf), "%.0f - %.0f %s", *pMinVal, *pMaxVal, unit ? unit : "");

  // ---- Tarjeta oscura: etiqueta + rango arriba, pista de dos tiradores abajo.
  const float padX = 9.0f;
  const float cardH = 47.0f;
  const float trackX0 = curPos.x + padX;
  const float trackW = (std::max)(40.0f, availW - padX * 2.0f);
  const float barH = 6.0f;
  const float barY = curPos.y + cardH - 18.0f;

  ImGui::PushID(id);
  ImGui::SetCursorScreenPos(curPos);
  ImGui::InvisibleButton("##dual_btn", ImVec2(availW, cardH));
  bool active = ImGui::IsItemActive();
  bool hovered = ImGui::IsItemHovered();
  if (hovered) Sound::Hover(id);
  ImGui::PopID();

  float range = (maxBound > minBound) ? (maxBound - minBound) : 1.0f;
  float pctMin = (*pMinVal - minBound) / range;
  float pctMax = (*pMaxVal - minBound) / range;
  pctMin = (std::max)(0.0f, (std::min)(1.0f, pctMin));
  pctMax = (std::max)(0.0f, (std::min)(1.0f, pctMax));
  if (pctMin > pctMax) std::swap(pctMin, pctMax);

  float xMin = trackX0 + pctMin * trackW;
  float xMax = trackX0 + pctMax * trackW;

  static std::string s_activeDualId = "";
  static int s_activeDualHandle = -1;
  if (ImGui::IsMouseClicked(0) && hovered) {
    float mx = ImGui::GetIO().MousePos.x;
    s_activeDualId = id;
    s_activeDualHandle = (fabsf(mx - xMin) <= fabsf(mx - xMax)) ? 0 : 1;
  }
  if (!ImGui::IsMouseDown(0)) {
    s_activeDualId = "";
    s_activeDualHandle = -1;
  }

  if (active && ImGui::IsMouseDown(0) && s_activeDualId == id) {
    float mx = ImGui::GetIO().MousePos.x;
    float pct = (std::max)(0.0f, (std::min)(1.0f, (mx - trackX0) / trackW));
    float newVal = minBound + pct * range;
    if (step > 0.0f) newVal = roundf(newVal / step) * step;

    if (s_activeDualHandle == 0) {
      newVal = (std::min)(newVal, *pMaxVal);
      newVal = (std::max)(minBound, newVal);
      if (fabsf(newVal - *pMinVal) > 0.0001f) {
        *pMinVal = newVal;
        changed = true;
      }
    } else {
      newVal = (std::max)(newVal, *pMinVal);
      newVal = (std::min)(maxBound, newVal);
      if (fabsf(newVal - *pMaxVal) > 0.0001f) {
        *pMaxVal = newVal;
        changed = true;
      }
    }
  }

  char animId[64];
  snprintf(animId, sizeof(animId), "dsl_h::%s", id);
  float& ht = HoverAnim(animId);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  EaseHover(ht, hovered || active, dt);
  const float hte = Smooth01(ht);

  // Contenedor: mismo lenguaje que el resto de subconfigs.
  const ImVec2 card1(curPos.x + availW, curPos.y + cardH);
  d->AddRectFilled(curPos, card1, hte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(curPos, card1, hte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(curPos.x + bc, curPos.y + 0.5f), ImVec2(card1.x - bc, curPos.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * hte)), 1.0f);
  }

  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(curPos.x + padX, curPos.y + 8.0f), hte > 0.01f ? SUB_LABEL_HOV : SUB_LABEL, label);
  ImVec2 valSz = ImGui::CalcTextSize(valBuf);
  d->AddText(ImVec2(card1.x - padX - valSz.x, curPos.y + 8.0f), SUB_VALUE, valBuf);
  if (g_bodyFont) ImGui::PopFont();

  // Pista hundida + rango rojo entre tiradores.
  d->AddRectFilled(ImVec2(trackX0, barY), ImVec2(trackX0 + trackW, barY + barH), SUB_TRACK, barH * 0.5f);
  d->AddRect(ImVec2(trackX0, barY), ImVec2(trackX0 + trackW, barY + barH), SUB_TRACK_EDGE, barH * 0.5f, 1.0f, 0);

  if (xMax - xMin > 0.5f) {
    if (g_visualTheme.glow > 0.01f) {
      Visual::OuterGlow(d, ImVec2(xMin, barY), ImVec2(xMax, barY + barH), 3.0f,
                        WithA(SUB_RED, (int)(72 * g_visualTheme.glow)), 1.0f, 3.0f);
    }
    d->AddRectFilled(ImVec2(xMin, barY), ImVec2(xMax, barY + barH), SUB_RED, barH * 0.5f);
    d->AddRectFilled(ImVec2(xMin + 1.0f, barY + 1.0f), ImVec2(xMax - 1.0f, barY + 2.6f),
                     C32(255, 255, 255, 56), 1.0f);
  }

  // Dos tiradores: circulo blanco con anillo rojo y halo reactivo.
  const float thumbY = barY + barH * 0.5f;
  const float tr = 5.4f + 1.4f * hte;
  for (int i = 0; i < 2; i++) {
    const float tx = (i == 0) ? xMin : xMax;
    d->AddCircleFilled(ImVec2(tx, thumbY), tr + 2.6f,
                       WithA(SUB_RED, (int)((40 + 46 * hte) * g_visualTheme.glow)));
    d->AddCircleFilled(ImVec2(tx, thumbY), tr, C32(255, 255, 255, 255));
    d->AddCircle(ImVec2(tx, thumbY), tr + 0.7f, SUB_RED, 24, 1.2f);
  }

  SetCursorAfterWidget(ImVec2(curPos.x, curPos.y + cardH + 5.0f));
  return changed;
}

// Estado compartido de los desplegables (una sola lista abierta a la vez).
static std::string s_dropOpenId;      // id del desplegable abierto ("" = ninguno)
static int s_dropOpenFrame = -1000;   // frame de apertura (traga el clic inicial)
static int s_dropSeenFrame = -1000;   // ultimo frame en el que se dibujo

// ---------------------------------------------------------------------------
//  LISTA DESPLEGABLE de un dropdown: se pinta en la lista de PRIMER PLANO.
//
// Antes era una ventana de ImGui creada dentro del modal. El orden de dibujo de
// ImGui es el de sus ventanas, y como el popup lleva NoBringToFrontOnFocus el
// modal (que si se trae al frente al interactuar) acababa pintandose DESPUES: la
// lista quedaba oscurecida bajo la placa del modal y el pie del modal por encima
// de las opciones. La lista de PRIMER PLANO se renderiza SIEMPRE despues de
// todas las ventanas (modales, dock, HUD), asi que la lista sale encima sin
// depender del orden ni del foco. El hit-test es manual, como el resto de los
// widgets del cliente, y la rueda desplaza la lista cuando hay mas de 9 opciones
// (barra fina a la derecha, como las demas listas).
// ---------------------------------------------------------------------------
// Rectangulo de la lista abierta: la caja del dropdown lo consulta para no
// cerrarla cuando el clic cae en la propia lista (se abre hacia ARRIBA y la tapa).
static ImVec2 s_dropRectMin(0.0f, 0.0f), s_dropRectMax(0.0f, 0.0f);
static bool s_dropRectValid = false;

static void DropdownPopup(const char* id, const ImVec2& boxPos, const ImVec2& boxSize,
                          int* pSelected, const char* const items[], int itemCount, bool& changed) {
  // Solo se dibuja si sigue siendo LA lista abierta: si otro desplegable (u otro
  // evento) la cerro en este mismo frame, no se pinta ni lee clics.
  if (s_dropOpenId != id) return;
  ImGuiIO& io = ImGui::GetIO();
  const float availW = boxSize.x;
  const float rowH = 24.0f;
  const int maxVisible = 9;
  const int shown = (std::min)(itemCount, maxVisible);
  const float listH = 8.0f + (float)shown * rowH + (float)(shown - 1);
  ImVec2 popPos(boxPos.x, boxPos.y + boxSize.y + 4.0f);
  // Si no cabe debajo de la caja se abre hacia arriba; nunca fuera de pantalla.
  const ImVec2 ds = io.DisplaySize;
  if (popPos.y + listH > ds.y - 6.0f) popPos.y = (std::max)(6.0f, boxPos.y - listH - 4.0f);
  if (popPos.x + availW > ds.x - 6.0f) popPos.x = (std::max)(6.0f, ds.x - 6.0f - availW);
  const ImVec2 q0 = popPos;
  const ImVec2 q1(popPos.x + availW, popPos.y + listH);
  s_dropRectMin = q0;
  s_dropRectMax = q1;
  s_dropRectValid = true;

  const int selNow = (std::max)(0, (std::min)(itemCount - 1, *pSelected));
  const bool freshOpen = (ImGui::GetFrameCount() == s_dropOpenFrame);
  const bool over = ImGui::IsMouseHoveringRect(q0, q1, false);

  // ---- Rueda: si hay mas opciones que filas visibles, la lista se desplaza.
  static float s_dropScroll = 0.0f;
  const int maxFirst = (std::max)(0, itemCount - shown);
  if (freshOpen) {
    // Al abrir, la opcion activa queda a la vista.
    s_dropScroll = (float)(std::max)(0, (std::min)(maxFirst, selNow - shown / 2));
  }
  if (over && maxFirst > 0 && io.MouseWheel != 0.0f) {
    s_dropScroll -= io.MouseWheel;
    s_dropScroll = (std::max)(0.0f, (std::min)((float)maxFirst, s_dropScroll));
    io.MouseWheel = 0.0f;   // la rueda la consume la lista
  }
  int first = (int)(s_dropScroll + 0.5f);
  first = (std::max)(0, (std::min)(maxFirst, first));

  // ---- Fila bajo el puntero (hit-test manual: la lista no es una ventana).
  int hoverRow = -1;
  if (over) {
    for (int i = 0; i < shown; i++) {
      const ImVec2 r0(q0.x + 4.0f, q0.y + 4.0f + (float)i * (rowH + 1.0f));
      const ImVec2 r1(r0.x + availW - 8.0f, r0.y + rowH);
      if (ImGui::IsMouseHoveringRect(r0, r1, false)) { hoverRow = i; break; }
    }
  }

  // ---- Cierre: clic fuera de la lista (elegir una fila ya la cierra) o Esc.
  if (!freshOpen) {
    if (ImGui::IsMouseClicked(0) && !over) {
      s_dropOpenId.clear();
      s_dropRectValid = false;
      return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      s_dropOpenId.clear();
      s_dropRectValid = false;
      return;
    }
  }

  // ---- Pintura en el PRIMER PLANO: encima de modales, dock y HUD.
  ImDrawList* pd = ImGui::GetForegroundDrawList();
  pd->AddRectFilled(ImVec2(q0.x + 2.0f, q0.y + 3.0f), ImVec2(q1.x + 2.0f, q1.y + 4.0f),
                    C32(0, 0, 0, 90), 10.0f);
  pd->AddRectFilled(q0, q1, C32(8, 8, 8, 240), 10.0f);
  {
    const float cut = Visual::BevelCut(10.0f);
    pd->AddLine(ImVec2(q0.x + cut, q0.y + 0.5f), ImVec2(q1.x - cut, q0.y + 0.5f),
                C32(255, 255, 255, 22), 1.0f);
  }
  pd->AddRect(q0, q1, C32(255, 255, 255, 22), 10.0f, 1.0f, 0);
  pd->AddRect(q0, q1, C32(58, 60, 66, 210), 10.0f, 1.5f, 0);
  pd->PushClipRect(q0, q1, true);   // las filas no se salen de la placa
  const float lt = ImGui::GetTextLineHeight();
  const float dtp = io.DeltaTime > 0.0f ? io.DeltaTime : 0.016f;
  for (int i = 0; i < shown; i++) {
    const int item = first + i;               // indice REAL de la opcion
    const ImVec2 r0(q0.x + 4.0f, q0.y + 4.0f + (float)i * (rowH + 1.0f));
    const ImVec2 r1(r0.x + availW - 8.0f, r0.y + rowH);
    const bool ih = (hoverRow == i);

    char hid[96];
    snprintf(hid, sizeof(hid), "dpop_%s_%d", id, item);
    float& hh = HoverAnim(hid);
    EaseHover(hh, ih, dtp);
    if (ih) Sound::Hover(hid);
    const float h = Smooth01(hh);

    if (item == selNow) {
      // Opcion activa: pastilla con el acento (sigue el degradado si esta on).
      const float u = (itemCount > 1) ? (float)item / (float)(itemCount - 1) : 0.0f;
      pd->AddRectFilled(r0, r1, WithA(Visual::AccentAt(g_visualTheme, u), (int)(64 + 24 * h)), 6.0f);
    } else if (h > 0.01f) {
      pd->AddRectFilled(r0, r1, C32(255, 255, 255, (int)(18 * h)), 6.0f);
    }
    if (g_bodyFont) ImGui::PushFont(g_bodyFont);
    pd->AddText(ImVec2(r0.x + 8.0f, r0.y + (rowH - lt) * 0.5f),
                item == selNow ? C32(255, 255, 255, 255)
                               : (ih ? SUB_LABEL_HOV : SUB_LABEL), items[item]);
    if (g_bodyFont) ImGui::PopFont();
    if (item == selNow && g_iconFont) {
      Visual::DrawIconGlyph(pd, g_iconFont, (ImWchar)0xf00c,
                            ImVec2(r1.x - 13.0f, r0.y + rowH * 0.5f), 11.0f,
                            C32(255, 255, 255, 235), 0.0f);
    }

    // La fila se elige con el clic; el frame de apertura se ignora para que el
    // clic que abrio la lista no seleccione la opcion que cae justo debajo.
    if (!freshOpen && ih && ImGui::IsMouseClicked(0)) {
      *pSelected = item;
      changed = true;
      s_dropOpenId.clear();
      s_dropRectValid = false;
      Sound::Play(Sound::Kind::Click);
      io.MouseClicked[0] = false;     // el clic lo consume la lista
      io.MouseClickedCount[0] = 0;
    }
  }

  // Barra fina a la derecha cuando quedan filas ocultas.
  if (maxFirst > 0) {
    const float barTrackY = q0.y + 6.0f, barTrackH = listH - 12.0f;
    const float barH = (std::max)(18.0f, barTrackH * (float)shown / (float)itemCount);
    const float barY = barTrackY + (barTrackH - barH) * ((float)first / (float)maxFirst);
    pd->AddRectFilled(ImVec2(q1.x - 7.0f, barTrackY), ImVec2(q1.x - 3.0f, barTrackY + barTrackH),
                      C32(255, 255, 255, 18), 2.0f);
    pd->AddRectFilled(ImVec2(q1.x - 7.0f, barY), ImVec2(q1.x - 3.0f, barY + barH),
                      C32(255, 255, 255, 70), 2.0f);
  }
  pd->PopClipRect();

  // El clic sobre la placa (entre filas) tambien lo consume la lista: los
  // controles manuales del modal que quedan debajo no deben activarse.
  if (over) {
    io.MouseClicked[0] = false;
    io.MouseClickedCount[0] = 0;
  }
  s_dropSeenFrame = ImGui::GetFrameCount();
}


// ---------------------------------------------------------------------------
//  DROPDOWN con LISTA DESPLEGABLE (rediseno 2026-09-19)
// ---------------------------------------------------------------------------
// Antes esto NO era un dropdown: cada clic CICLABA el valor (0 -> 1 -> 2 -> 0)
// y nunca se veian las opciones guardadas ni se podia elegir una sin pasar por
// las intermedias (con 8 packs de sonido, tres clics para volver al primero).
// Ahora:
//   - la caja es el mismo chip hundido con chevron (se gira al desplegar);
//   - al hacer clic se abre DEBAJO una tarjeta con TODAS las opciones;
//   - la opcion activa lleva el acento + check, el hover un velo blanco;
//   - se elige con un clic y se cierra con clic fuera, Esc o cambio de pagina;
//   - si hay muchas opciones (8 packs, 10 perfiles) la lista se limita a 9
//     filas y se desplaza con la rueda (barra fina a la derecha).
// El desplegable se pinta en la lista de PRIMER PLANO (siempre por encima de
// modales, dock y HUD) y su hit-test es manual: al elegir se CONSUME el clic
// (io.MouseClicked[0] = false) para que los controles manuales del modal que
// quedan debajo no se activen en el mismo clic.
// ---------------------------------------------------------------------------
static bool CustomDropdown(const char* id, const char* label, int* pSelected, const char* const items[], int itemCount) {
  if (!pSelected || itemCount <= 0) return false;
  bool changed = false;
  // Si el desplegable abierto dejo de dibujarse (cambio de pagina, modal
  // cerrado) se limpia solo en cuanto pasan frames sin verlo. El frame de
  // APERTURA cuenta como "visto" (la lista nace y se pinta en el mismo frame):
  // sin esto, el guardia cerraba el desplegable recien abierto antes de que
  // llegara a dibujarse y NINGUNA lista llegaba a verse.
  if (!s_dropOpenId.empty() &&
      ImGui::GetFrameCount() - (std::max)(s_dropSeenFrame, s_dropOpenFrame) > 1) {
    s_dropOpenId.clear();
    s_dropRectValid = false;
  }
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 curPos = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();

  if (label && label[0]) {
    if (g_bodyFont) ImGui::PushFont(g_bodyFont);
    d->AddText(ImVec2(curPos.x + 2.0f, curPos.y), SUB_LABEL, label);
    if (g_bodyFont) ImGui::PopFont();
    ImGui::Dummy(ImVec2(availW, 15.0f));
  }

  // El Dummy de la etiqueta cierra la linea y ImGui reinicia la X al borde
  // izquierdo de la ventana: sin re-anclar el cursor, el cuadro del dropdown Y
  // su zona de clic se dibujaban pegados al borde (encima del sidebar) en vez
  // de en su columna.
  ImGui::SetCursorScreenPos(ImVec2(curPos.x, ImGui::GetCursorScreenPos().y));
  ImVec2 boxPos = ImGui::GetCursorScreenPos();
  float boxH = 26.0f;

  char btnId[64];
  snprintf(btnId, sizeof(btnId), "##drop_%s", id);
  ImGui::InvisibleButton(btnId, ImVec2(availW, boxH));
  bool hovered = ImGui::IsItemHovered();
  if (hovered) Sound::Hover(btnId);
  // Un clic ABRE la lista de opciones (ya no cicla el valor) y otro la cierra.
  // La lista se dibuja en ESTE mismo frame (mas abajo): si se abriera al frame
  // siguiente, el guardia de T("dejo de dibujarse") la cerraria antes de nacer y el
  // desplegable no se veria nunca. El frame de apertura se recuerda en
  // s_dropOpenFrame para que el clic que abre no seleccione la fila que cae justo
  // debajo de la caja.
  const bool wasOpen = (s_dropOpenId == id);
  // Si la lista esta abierta y el clic cae ENCIMA de ella (se abre hacia arriba y
  // tapa la propia caja), la caja no debe cerrarla: ese clic es de la lista.
  const bool clickOnList = s_dropRectValid &&
                           ImGui::IsMouseHoveringRect(s_dropRectMin, s_dropRectMax, false);
  if (!clickOnList && (ImGui::IsItemClicked(0) || ImGui::IsItemClicked(1))) {
    if (wasOpen) {
      s_dropOpenId.clear();
      s_dropRectValid = false;
      Sound::Play(Sound::Kind::Close);
    } else {
      s_dropOpenId = id;
      s_dropOpenFrame = ImGui::GetFrameCount();
      Sound::Play(Sound::Kind::Open);
    }
  }
  const bool dropOpen = (s_dropOpenId == id);

  char animId[64];
  snprintf(animId, sizeof(animId), "drop_h::%s", id);
  float& ht = HoverAnim(animId);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  EaseHover(ht, hovered, dt);
  const float hte = Smooth01(ht);

  // Contenedor oscuro solido (mismo lenguaje que sliders/toggles). Con la lista
  // desplegada el chip se marca con el acento del tema, para que se vea de que
  // caja salen las opciones.
  if (dropOpen) {
    if (g_visualTheme.glow > 0.01f) {
      Visual::OuterGlow(d, boxPos, ImVec2(boxPos.x + availW, boxPos.y + boxH), 8.0f,
                        WithA(Visual::Accent(g_visualTheme), (int)(70 * g_visualTheme.glow)), 1.0f, 3.0f);
    }
    d->AddRectFilled(boxPos, ImVec2(boxPos.x + availW, boxPos.y + boxH), SUB_CARD_HOV, 7.0f);
    d->AddRect(boxPos, ImVec2(boxPos.x + availW, boxPos.y + boxH),
               WithA(Visual::Accent(g_visualTheme), 190), 7.0f, 1.2f, 0);
  } else {
    d->AddRectFilled(boxPos, ImVec2(boxPos.x + availW, boxPos.y + boxH),
                     hte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 7.0f);
    d->AddRect(boxPos, ImVec2(boxPos.x + availW, boxPos.y + boxH),
               hte > 0.01f ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 7.0f, 1.0f, 0);
  }

  int sel = *pSelected;
  if (sel < 0) sel = 0;
  if (sel >= itemCount) sel = itemCount - 1;

  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(boxPos.x + 10.0f, boxPos.y + 6.0f), SUB_VALUE, items[sel]);

  // Chevron a la derecha: apunta hacia ABAJO cerrado y hacia ARRIBA desplegado.
  float chevX = boxPos.x + availW - 14.0f;
  float chevY = boxPos.y + boxH * 0.5f - 1.0f;
  ImU32 chevCol = dropOpen ? C32(255, 255, 255, 245)
                           : (hte > 0.01f ? C32(226, 230, 236, 255) : SUB_LABEL);
  const float cy0 = dropOpen ? chevY + 2.0f : chevY - 2.0f;
  const float cy1 = dropOpen ? chevY - 2.0f : chevY + 2.0f;
  d->AddLine(ImVec2(chevX - 4.0f, cy0), ImVec2(chevX, cy1), chevCol, 1.3f);
  d->AddLine(ImVec2(chevX, cy1), ImVec2(chevX + 4.0f, cy0), chevCol, 1.3f);
  if (g_bodyFont) ImGui::PopFont();

  // ---------------- Lista desplegada (ventana propia, encima del modal) ------
  if (dropOpen) {
    DropdownPopup(id, boxPos, ImVec2(availW, boxH), pSelected, items, itemCount, changed);
  }

  ImGui::Dummy(ImVec2(0, 4.0f));
  return changed;
}

static bool CustomSegmentedControl(const char* id, const char* label, int* pSelected, const char* const items[], int itemCount) {
  if (!pSelected || itemCount <= 0) return false;
  bool changed = false;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 curPos = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();

  // ---- Tarjeta oscura: etiqueta arriba + carril segmentado abajo.
  const float padX = 9.0f;
  const float cardH = 58.0f;
  const float barH = 28.0f;
  const float barW = (std::max)(60.0f, availW - padX * 2.0f);
  const float segW = barW / (float)itemCount;
  ImVec2 barPos(curPos.x + padX, curPos.y + cardH - barH - 8.0f);

  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;

  char cardAnimId[64];
  snprintf(cardAnimId, sizeof(cardAnimId), "segc_h::%s", id);
  float& cht = HoverAnim(cardAnimId);
  const bool cardHov = ImGui::IsMouseHoveringRect(curPos, ImVec2(curPos.x + availW, curPos.y + cardH), true);
  EaseHover(cht, cardHov, dt);
  const float chte = Smooth01(cht);

  const ImVec2 card1(curPos.x + availW, curPos.y + cardH);
  d->AddRectFilled(curPos, card1, chte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(curPos, card1, chte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(curPos.x + bc, curPos.y + 0.5f), ImVec2(card1.x - bc, curPos.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * chte)), 1.0f);
  }

  if (label && label[0]) {
    if (g_bodyFont) ImGui::PushFont(g_bodyFont);
    d->AddText(ImVec2(curPos.x + padX, curPos.y + 8.0f), chte > 0.01f ? SUB_LABEL_HOV : SUB_LABEL, label);
    if (g_bodyFont) ImGui::PopFont();
  }

  // Carril hundido (recibe el grupo de botones).
  d->AddRectFilled(barPos, ImVec2(barPos.x + barW, barPos.y + barH), SUB_TRACK, 7.0f);
  d->AddRect(barPos, ImVec2(barPos.x + barW, barPos.y + barH), SUB_TRACK_EDGE, 7.0f, 1.0f, 0);

  for (int i = 0; i < itemCount; i++) {
    ImVec2 s0(barPos.x + (float)i * segW, barPos.y);
    ImVec2 s1(s0.x + segW, barPos.y + barH);

    char segBtnId[48];
    snprintf(segBtnId, sizeof(segBtnId), "##seg_%s_%d", id, i);
    ImGui::SetCursorScreenPos(s0);
    ImGui::InvisibleButton(segBtnId, ImVec2(segW, barH));
    bool hovered = ImGui::IsItemHovered();
    if (hovered) Sound::Hover(segBtnId);
    if (ImGui::IsItemClicked(0)) {
      if (*pSelected != i) {
        *pSelected = i;
        changed = true;
        Sound::Play(Sound::Kind::Click);
      }
    }

    bool isSel = (*pSelected == i);

    char animId[64];
    snprintf(animId, sizeof(animId), "seg_h::%s_%d", id, i);
    float& ht = HoverAnim(animId);
    EaseHover(ht, hovered && !isSel, dt);
    const float hte = Smooth01(ht);

    if (isSel) {
      ImVec2 pill0(s0.x + 2.0f, s0.y + 2.0f);
      ImVec2 pill1(s1.x - 2.0f, s1.y - 2.0f);
      if (g_visualTheme.glow > 0.01f) {
        Visual::OuterGlow(d, pill0, pill1, 4.0f,
                          WithA(SUB_RED, (int)(72 * g_visualTheme.glow)), 1.0f, 3.0f);
      }
      d->AddRectFilled(pill0, pill1, SUB_RED, 6.0f);
      d->AddRect(pill0, pill1, C32(0, 0, 0, 140), 6.0f, 1.0f, 0);
      d->AddLine(ImVec2(pill0.x + 3.0f, pill0.y + 0.5f), ImVec2(pill1.x - 3.0f, pill0.y + 0.5f),
                 C32(255, 255, 255, 90), 1.0f);
    } else if (hte > 0.01f) {
      d->AddRectFilled(ImVec2(s0.x + 2.0f, s0.y + 2.0f), ImVec2(s1.x - 2.0f, s1.y - 2.0f),
                       C32(255, 255, 255, (int)(16 * hte)), 6.0f);
    }

    if (g_bodyFont) ImGui::PushFont(g_bodyFont);
    ImVec2 txtSz = ImGui::CalcTextSize(items[i]);
    ImVec2 txtPos(s0.x + (segW - txtSz.x) * 0.5f, s0.y + (barH - txtSz.y) * 0.5f);
    d->AddText(txtPos, isSel ? Visual::OnNav(IM_COL32(255, 255, 255, 255))
                             : (hovered ? C32(214, 219, 227, 255) : SUB_MUTED), items[i]);
    if (g_bodyFont) ImGui::PopFont();
  }

  // Cierra el grupo en la misma Y de siempre, dejando la posicion registrada:
  // este SetCursorScreenPos era el que disparaba el assert de ImGui en el modal
  // de Ajustes (seccion Audio) porque nada enviaba un item despues.
  SetCursorAfterWidget(ImVec2(curPos.x, curPos.y + cardH + 5.0f));
  return changed;
}

// ---------------------------------------------------------------------------
// BUTTON GROUP DE APARIENCIA (2026-09-27)
//
// El control que cambia entre modo OSCURO y CLARO. Vive en Theme Studio
// (pagina Apariencia) y en Ajustes > Interfaz.
//
// Los dos botones llevan ICONOS REALES de Font Awesome Solid -- `ICON_FA_SUN`
// (f185) y `ICON_FA_MOON` (f186) del header vendorizado IconFontCppHeaders y del
// atlas `fa-solid-900.ttf` que ya hornea el cliente -- nunca iconos dibujados a
// mano: salen del mismo atlas que el resto del dock y comparten grosor optico.
// (`FaCodepoint` los decodifica porque las macros son literales UTF-8.)
//
// El carril es el hundido (SUB_TRACK) del resto de los controles, el boton
// elegido vive con el relleno de ACCION del tema y su halo, y el otro se
// ilumina con un velo blanco al pasar el puntero. Devuelve true el frame en que
// el modo cambia, para que el llamante pueda sonar/notificar.
// ---------------------------------------------------------------------------
static bool CustomAppearanceGroup(const char* id, int* pThemeMode, bool* pDarkMode = nullptr) {
  if (!pThemeMode && !pDarkMode) return false;
  bool changed = false;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 140.0f) availW = 140.0f;
  ImVec2 curPos = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;

  const float padX = 9.0f;
  const float cardH = 88.0f;
  const float barH = 40.0f;
  const float barW = (std::max)(120.0f, availW - padX * 2.0f);
  const float segW = barW / 3.0f;
  const ImVec2 barPos(curPos.x + padX, curPos.y + cardH - barH - 9.0f);

  // ---- Tarjeta (mismo lenguaje que el resto de los controles compuestos).
  char cardId[64];
  snprintf(cardId, sizeof(cardId), "appc_h::%s", id);
  float& cht = HoverAnim(cardId);
  const bool cardHov =
      ImGui::IsMouseHoveringRect(curPos, ImVec2(curPos.x + availW, curPos.y + cardH), true);
  EaseHover(cht, cardHov, dt);
  const float chte = Smooth01(cht);
  const ImVec2 card1(curPos.x + availW, curPos.y + cardH);
  d->AddRectFilled(curPos, card1, chte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(curPos, card1, chte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(curPos.x + bc, curPos.y + 0.5f), ImVec2(card1.x - bc, curPos.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * chte)), 1.0f);
  }

  if (g_monoFont) ImGui::PushFont(g_monoFont);
  d->AddText(ImVec2(curPos.x + padX, curPos.y + 9.0f), SUB_SEC_LABEL, T("MODO DE APARIENCIA"));
  if (g_monoFont) ImGui::PopFont();

  // ---- Carril hundido + los tres botones.
  d->AddRectFilled(barPos, ImVec2(barPos.x + barW, barPos.y + barH), SUB_TRACK, 8.0f);
  d->AddRect(barPos, ImVec2(barPos.x + barW, barPos.y + barH), SUB_TRACK_EDGE, 8.0f, 1.0f, 0);

  const ImWchar fa[3] = { FaCodepoint(ICON_FA_SUN), FaCodepoint(ICON_FA_MOON), (ImWchar)0xf042 };
  const char* names[3] = { T("Claro"), T("Oscuro"), T("Negro") };

  const int curMode = pThemeMode ? *pThemeMode : (*pDarkMode ? 1 : 0);

  for (int i = 0; i < 3; i++) {
    const bool sel = (curMode == i);
    const ImVec2 s0(barPos.x + (float)i * segW, barPos.y);
    const ImVec2 s1(s0.x + segW, barPos.y + barH);

    char bid[72];
    snprintf(bid, sizeof(bid), "##appmode_%s_%d", id, i);
    ImGui::SetCursorScreenPos(s0);
    ImGui::InvisibleButton(bid, ImVec2(segW, barH));
    const bool hov = ImGui::IsItemHovered();
    if (hov) Sound::Hover(bid);
    if (ImGui::IsItemClicked(0) && !sel) {
      if (pThemeMode) *pThemeMode = i;
      if (pDarkMode) *pDarkMode = (i != 0);
      changed = true;
      Sound::Play(Sound::Kind::Toggle);
    }

    char hid[72];
    snprintf(hid, sizeof(hid), "appm_h::%s_%d", id, i);
    float& ht = HoverAnim(hid);
    EaseHover(ht, hov && !sel, dt);
    const float hte = Smooth01(ht);

    if (sel) {
      const ImVec2 p0(s0.x + 2.0f, s0.y + 2.0f), p1(s1.x - 2.0f, s1.y - 2.0f);
      if (g_visualTheme.glow > 0.01f) {
        Visual::OuterGlow(d, p0, p1, 6.0f, WithA(SUB_RED, (int)(72 * g_visualTheme.glow)), 1.0f, 3.5f);
      }
      d->AddRectFilled(p0, p1, SUB_RED, 7.0f);
      // Sobre papel el contorno negro al 55% desaparece: en claro se traza una
      // linea oscura de verdad, como en las barras de accion.
      d->AddRect(p0, p1, Visual::Pick(IM_COL32(0, 0, 0, 140), IM_COL32(26, 30, 36, 190)), 7.0f, 1.0f, 0);
      d->AddLine(ImVec2(p0.x + 4.0f, p0.y + 0.5f), ImVec2(p1.x - 4.0f, p0.y + 0.5f),
                 C32(255, 255, 255, 90), 1.0f);
    } else if (hte > 0.01f) {
      d->AddRectFilled(ImVec2(s0.x + 2.0f, s0.y + 2.0f), ImVec2(s1.x - 2.0f, s1.y - 2.0f),
                       C32(255, 255, 255, (int)(16 * hte)), 7.0f);
    }

    // Glifo del atlas FA + etiqueta, medidos juntos para quedar centrados.
    if (g_bodyFont) ImGui::PushFont(g_bodyFont);
    const ImVec2 ts = ImGui::CalcTextSize(names[i]);
    const float iconPx = 16.0f;
    const float gap = 6.0f;
    const float x0 = s0.x + (segW - (iconPx + gap + ts.x)) * 0.5f;
    const float cy = (s0.y + s1.y) * 0.5f;
    const ImU32 ink = sel ? NAV_INK_REST : (hov ? SUB_LABEL_HOV : SUB_MUTED);
    if (g_iconFont) DrawFontIcon(d, g_iconFont, fa[i], ImVec2(x0 + iconPx * 0.5f, cy), iconPx, ink, 0.0f);
    d->AddText(ImVec2(x0 + iconPx + gap, cy - ts.y * 0.5f), ink, names[i]);
    if (g_bodyFont) ImGui::PopFont();
  }

  SetCursorAfterWidget(ImVec2(curPos.x, curPos.y + cardH + 5.0f));
  return changed;
}

static bool CustomAppearanceGroup(const char* id, bool* pDarkMode) {
  if (!pDarkMode) return false;
  int mode = *pDarkMode ? 1 : 0;
  bool changed = CustomAppearanceGroup(id, &mode, pDarkMode);
  return changed;
}

// ---------------------------------------------------------------------------
// MODO DE GESTION DE MODULOS: BUTTON GROUP de dos segmentos (2026-09-27)
// ---------------------------------------------------------------------------
// Antes era un interruptor y no decia QUE se activa. Aqui se elige entre las
// LISTAS clasicas del ClickGUI y el GESTOR CENTRAL: mismo mueble que el grupo de
// apariencia (tarjeta + carril hundido + segmento activo en rojo de accion).
// Al activar el gestor, el menu se cierra solo (el usuario vuelve al juego con
// el modo ya aplicado) pero NO se descarga el cliente ni se cierra Minecraft.
static bool CustomModuleManagerGroup(const char* id, bool* pUseManager) {
  if (!pUseManager) return false;
  bool changed = false;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 132.0f) availW = 132.0f;
  const ImVec2 curPos = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  const float padX = 9.0f;
  const float cardH = 88.0f;
  const float barH = 40.0f;
  const float barW = (std::max)(96.0f, availW - padX * 2.0f);
  const float segW = barW * 0.5f;
  const ImVec2 barPos(curPos.x + padX, curPos.y + cardH - barH - 9.0f);

  // ---- Tarjeta (mismo lenguaje que el resto de los controles compuestos).
  char cardId[64];
  snprintf(cardId, sizeof(cardId), "mmgrp_h::%s", id);
  float& cht = HoverAnim(cardId);
  const bool cardHov =
      ImGui::IsMouseHoveringRect(curPos, ImVec2(curPos.x + availW, curPos.y + cardH), true);
  EaseHover(cht, cardHov, dt);
  const float chte = Smooth01(cht);
  const ImVec2 card1(curPos.x + availW, curPos.y + cardH);
  d->AddRectFilled(curPos, card1, chte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(curPos, card1, chte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(curPos.x + bc, curPos.y + 0.5f), ImVec2(card1.x - bc, curPos.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * chte)), 1.0f);
  }
  if (g_monoFont) ImGui::PushFont(g_monoFont);
  d->AddText(ImVec2(curPos.x + padX, curPos.y + 9.0f), SUB_SEC_LABEL, T("MODO DE GESTION"));
  if (g_monoFont) ImGui::PopFont();

  // ---- Carril hundido + los dos botones.
  d->AddRectFilled(barPos, ImVec2(barPos.x + barW, barPos.y + barH), SUB_TRACK, 8.0f);
  d->AddRect(barPos, ImVec2(barPos.x + barW, barPos.y + barH), SUB_TRACK_EDGE, 8.0f, 1.0f, 0);

  const ImWchar fa[2] = { FaCodepoint(ICON_FA_LIST), FaCodepoint(ICON_FA_LAYER_GROUP) };
  const char* names[2] = { T("Listas"), "Module Manager" };
  for (int i = 0; i < 2; i++) {
    const bool wantManager = (i == 1);
    const bool sel = (*pUseManager == wantManager);
    const ImVec2 s0(barPos.x + (float)i * segW, barPos.y);
    const ImVec2 s1(s0.x + segW, barPos.y + barH);

    char bid[72];
    snprintf(bid, sizeof(bid), "##mmgm_%s_%d", id, i);
    ImGui::SetCursorScreenPos(s0);
    ImGui::InvisibleButton(bid, ImVec2(segW, barH));
    const bool hov = ImGui::IsItemHovered();
    if (hov) Sound::Hover(bid);
    if (ImGui::IsItemClicked(0) && !sel) {
      *pUseManager = wantManager;
      changed = true;
      Sound::Play(Sound::Kind::Toggle);
    }

    char hid[72];
    snprintf(hid, sizeof(hid), "mmg_h::%s_%d", id, i);
    float& ht = HoverAnim(hid);
    EaseHover(ht, hov && !sel, dt);
    const float hte = Smooth01(ht);

    if (sel) {
      const ImVec2 p0(s0.x + 2.0f, s0.y + 2.0f), p1(s1.x - 2.0f, s1.y - 2.0f);
      if (g_visualTheme.glow > 0.01f) {
        Visual::OuterGlow(d, p0, p1, 6.0f, WithA(SUB_RED, (int)(72 * g_visualTheme.glow)), 1.0f, 3.5f);
      }
      d->AddRectFilled(p0, p1, SUB_RED, 7.0f);
      d->AddRect(p0, p1, Visual::Pick(IM_COL32(0, 0, 0, 140), IM_COL32(26, 30, 36, 190)), 7.0f, 1.0f, 0);
      d->AddLine(ImVec2(p0.x + 4.0f, p0.y + 0.5f), ImVec2(p1.x - 4.0f, p0.y + 0.5f),
                 C32(255, 255, 255, 90), 1.0f);
    } else if (hte > 0.01f) {
      d->AddRectFilled(ImVec2(s0.x + 2.0f, s0.y + 2.0f), ImVec2(s1.x - 2.0f, s1.y - 2.0f),
                       C32(255, 255, 255, (int)(16 * hte)), 7.0f);
    }

    // Glifo del atlas FA + etiqueta, medidos juntos para quedar centrados.
    if (g_bodyFont) ImGui::PushFont(g_bodyFont);
    const ImVec2 ts = ImGui::CalcTextSize(names[i]);
    const float iconPx = 17.0f;
    const float gap = 8.0f;
    const float x0 = s0.x + (segW - (iconPx + gap + ts.x)) * 0.5f;
    const float cy = (s0.y + s1.y) * 0.5f;
    // La tinta del boton activo sale de la familia del color de accion: blanco
    // sobre un relleno oscuro, tinta oscura sobre un relleno claro.
    const ImU32 ink = sel ? NAV_INK_REST : (hov ? SUB_LABEL_HOV : SUB_MUTED);
    if (g_iconFont) DrawFontIcon(d, g_iconFont, fa[i], ImVec2(x0 + iconPx * 0.5f, cy), iconPx, ink, 0.0f);
    d->AddText(ImVec2(x0 + iconPx + gap, cy - ts.y * 0.5f), ink, names[i]);
    if (g_bodyFont) ImGui::PopFont();
  }

  SetCursorAfterWidget(ImVec2(curPos.x, curPos.y + cardH + 5.0f));
  return changed;
}

static bool CustomSubToggle(const char* id, const char* label, bool* pVal) {
  if (!pVal) return false;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float rowH = 40.0f;
  ImDrawList* d = ImGui::GetWindowDrawList();

  char btnId[64];
  snprintf(btnId, sizeof(btnId), "##subtog_%s", id);
  ImGui::InvisibleButton(btnId, ImVec2(availW, rowH));
  bool clicked = ImGui::IsItemClicked(0);
  bool hovered = ImGui::IsItemHovered();
  if (hovered) Sound::Hover(btnId);
  if (clicked) {
    *pVal = !(*pVal);
    Sound::Play(Sound::Kind::Toggle);
  }

  char animId[64];
  snprintf(animId, sizeof(animId), "stog_h::%s", id);
  float& ht = HoverAnim(animId);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  EaseHover(ht, hovered, dt);
  const float hte = Smooth01(ht);

  // ---- Tarjeta oscura con la misma estructura que sliders/inputs.
  const ImVec2 p1(p.x + availW, p.y + rowH);
  d->AddRectFilled(p, p1, hte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(p, p1, hte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(p.x + bc, p.y + 0.5f), ImVec2(p1.x - bc, p.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * hte)), 1.0f);
  }

  // Etiqueta: apagado gris, encendido blanco.
  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(p.x + 9.0f, p.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f),
             *pVal ? SUB_VALUE : (hte > 0.01f ? SUB_LABEL_HOV : SUB_LABEL), label);
  if (g_bodyFont) ImGui::PopFont();

  // Switch en la derecha: off = capa hundida, on = rojo del navbar.
  const float swW = 34.0f;
  const float swH = 19.0f;
  ImVec2 swPos(p1.x - swW - 8.0f, p.y + (rowH - swH) * 0.5f);

  float& k = HoverAnim(std::string("subsw::") + id);
  {
    const float want = *pVal ? 1.0f : 0.0f;
    const float sp = (want > k) ? dt * 14.0f : dt * 10.0f;
    k += (std::max)(-sp, (std::min)(sp, want - k));
    if (k < 0.0f) k = 0.0f;
    if (k > 1.0f) k = 1.0f;
  }
  const float ke = Smooth01(k);

  const float thumbR = 5.6f;
  const float offX = swPos.x + 3.5f + thumbR;
  const float onX = swPos.x + swW - 3.5f - thumbR;
  const float thumbX = offX + (onX - offX) * ke;
  const float thumbY = swPos.y + swH * 0.5f;

  if (ke > 0.001f && g_visualTheme.glow > 0.01f) {
    Visual::OuterGlow(d, swPos, ImVec2(swPos.x + swW, swPos.y + swH), 9.0f,
                      WithA(SUB_RED, (int)(86 * ke * g_visualTheme.glow)), 1.0f, 3.5f);
  }

  d->AddRectFilled(swPos, ImVec2(swPos.x + swW, swPos.y + swH), SUB_TRACK, swH * 0.5f);
  d->AddRect(swPos, ImVec2(swPos.x + swW, swPos.y + swH), SUB_TRACK_EDGE, swH * 0.5f, 1.0f, 0);
  if (ke > 0.001f) {
    d->AddRectFilled(swPos, ImVec2(swPos.x + swW, swPos.y + swH), SUB_RED, swH * 0.5f);
    d->AddRect(swPos, ImVec2(swPos.x + swW, swPos.y + swH), C32(0, 0, 0, (int)(140 * ke)),
               swH * 0.5f, 1.0f, 0);
    d->AddLine(ImVec2(swPos.x + 4.0f, swPos.y + 0.5f), ImVec2(swPos.x + swW - 4.0f, swPos.y + 0.5f),
               C32(255, 255, 255, (int)(110 * ke)), 1.0f);
  }

  // Thumb: disco blanco con sombra proyectada.
  d->AddCircleFilled(ImVec2(thumbX + 0.5f, thumbY + 1.2f), thumbR,
                     C32(0, 0, 0, (int)(90 * ke + 50 * (1.0f - ke))));
  const int thmCol = (int)(178.0f + (255.0f - 178.0f) * ke);
  d->AddCircleFilled(ImVec2(thumbX, thumbY), thumbR, C32(thmCol, thmCol, thmCol, 255));
  d->AddCircleFilled(ImVec2(thumbX - 1.2f, thumbY - 1.2f), 1.5f, C32(255, 255, 255, 180));

  SetCursorAfterWidget(ImVec2(p.x, p.y + rowH + 5.0f));
  return clicked;
}

// ---------------------------------------------------------------------------
// Divisor de SECCION para las subconfiguraciones largas (2026-09-20).
// Los modulos con muchas opciones (LeftClicker, AimAssist, KillAura, BlockHit,
// Velocity...) se leian como una lista plana de tarjetas. Esto mete un rotulo
// de seccion en el MISMO lenguaje del resto de la subconfig, sin competir con
// los controles:
//   [tick de accion 2x10] 8px  ETIQUETA EN MAYUSCULAS 10px  regla que muere
// - Tick de 2x10 con el rojo del navbar (el mismo de los estados activos), sin
//   glow: los divisores separan, no destacan.
// - Etiqueta en mayusculas con tracking 0.6 y el gris `SUB_SEC_LABEL`, que es
//   el escalon MAS BAJO de la jerarquia de texto (los valores son blancos).
// - Regla de 1px que va del fin del texto al borde y se apaga en 55% con
//   `AddRectFilledMultiColor` (alfa 22 -> 10 -> 0): nada de reglas rectas de
//   alfa constante, que se leen como bordes.
// - Aire: 12px arriba (5px si es la primera seccion, pegado al keybind) y 3px
//   abajo, porque cada control ya suma sus 5px. Un divisor nunca lleva tarjeta,
//   ni hover, ni sonido: no es interactivo.
// El texto se pasa en minusculas/mayusculas naturales y se convierte aqui,
// despues de T(), para que el mapa es->en siga siendo la unica fuente.
// El helper de tracking vive mas abajo (junto a los stickers del navbar), pero
// el divisor de seccion lo necesita antes: se declara aqui y se define alli.
static float CalcTrackedWidth(const char* text, float tracking);

static void Utf8UpperCopy(char* dst, size_t cap, const char* src) {
  if (!dst || cap == 0) return;
  size_t o = 0;
  for (const unsigned char* p = (const unsigned char*)src; p && *p && o + 2 < cap; p++) {
    unsigned char c = *p;
    if (c >= 'a' && c <= 'z') {
      dst[o++] = (char)(c - 32);
    } else if (c == 0xC3 && p[1] >= 0xA0 && p[1] <= 0xBE && p[1] != 0xB7) {
      dst[o++] = (char)0xC3;              // vocales acentuadas y enie
      dst[o++] = (char)(p[1] - 0x20);
      p++;
    } else {
      dst[o++] = (char)c;
    }
  }
  dst[o] = 0;
}

static void CustomSectionDivider(const char* id, const char* label, bool first = false) {
  if (!label) return;
  (void)id;  // sin ID de ImGui: el divisor no es interactivo
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 90.0f) availW = 90.0f;

  const float topGap = first ? 5.0f : 12.0f;
  const float rowH = 20.0f;
  ImVec2 p = ImGui::GetCursorScreenPos();
  p.y += topGap;
  ImDrawList* d = ImGui::GetWindowDrawList();

  char up[96];
  Utf8UpperCopy(up, sizeof(up), label);

  ImFont* f = g_boldFont ? g_boldFont : (g_bodyFont ? g_bodyFont : nullptr);
  if (f) ImGui::PushFont(f);
  const float lh = ImGui::GetTextLineHeight();
  const float tw = CalcTrackedWidth(up, 0.6f);
  const float textY = p.y + (rowH - lh) * 0.5f;
  const float textX = p.x + 2.0f + 9.0f;

  // Tick de accion: 2x10 r1, redondeado, sin halo.
  d->AddRectFilled(ImVec2(p.x, p.y + (rowH - 10.0f) * 0.5f),
                   ImVec2(p.x + 2.0f, p.y + (rowH + 10.0f) * 0.5f), SUB_RED, 1.0f);

  // Etiqueta: char por char para conservar el tracking. El tamano del caracter
  // se deduce del byte inicial (2/3/4 bytes) para no romper tildes, comillas
  // tipograficas ni guiones largos si algun rotulo los trae.
  {
    float x = textX;
    for (const char* q = up; *q; ) {
      const unsigned char lb = (unsigned char)*q;
      int cl = 1;
      if ((lb & 0xE0) == 0xC0) cl = 2;
      else if ((lb & 0xF0) == 0xE0) cl = 3;
      else if ((lb & 0xF8) == 0xF0) cl = 4;
      if (cl > 1) {
        cl = 1;
        for (int k = 1; k < 4 && q[k]; k++) {
          if (((unsigned char)q[k] & 0xC0) != 0x80) break;
          cl++;
        }
      }
      char b[4] = { 0, 0, 0, 0 };
      for (int i = 0; i < cl; i++) b[i] = q[i];
      d->AddText(ImVec2(x, textY), SUB_SEC_LABEL, b);
      x += ImGui::CalcTextSize(b).x + 0.6f;
      q += cl;
    }
  }
  if (f) ImGui::PopFont();

  // Regla degradada hasta el borde del control.
  const float ruleX0 = textX + tw + 10.0f;
  const float ruleX1 = p.x + availW;
  if (ruleX1 - ruleX0 > 14.0f) {
    const float y = p.y + rowH * 0.5f;
    const float mid = ruleX0 + (ruleX1 - ruleX0) * 0.55f;
    d->AddRectFilledMultiColor(ImVec2(ruleX0, y), ImVec2(mid, y + 1.0f),
                               SUB_SEC_RULE, SUB_SEC_RULE, SUB_SEC_FADE, SUB_SEC_FADE);
    d->AddRectFilledMultiColor(ImVec2(mid, y), ImVec2(ruleX1, y + 1.0f),
                               SUB_SEC_FADE, SUB_SEC_FADE, 0, 0);
  }

  SetCursorAfterWidget(ImVec2(p.x, p.y + rowH + 3.0f));
}

// Color Picker de subconfiguracion: el mismo picker HSV del Theme Studio
// (cuadrado SV = quad de 4 esquinas + carril de matiz de 6 bandas) adaptado al
// lenguaje de las tarjetas de subconfig: tarjeta SUB_CARD r8 con etiqueta +
// hex arriba y el picker insetado debajo, con el mismo espaciado (5px) y avance
// de cursor que el resto de controles.
//   `id`  -> ids de ImGui/hover unicos dentro del ClickGUI
//   `rgb` -> color editado, 3 floats 0..1 (se escribe en el sitio)
// Devuelve true si el color cambio en este frame.
static bool CustomColorPicker(const char* id, const char* label, float* rgb) {
  if (!id || !rgb) return false;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 curPos = ImGui::GetCursorScreenPos();
  ImDrawList* d = ImGui::GetWindowDrawList();
  bool edited = false;
  auto clamp01 = [](float v) { return (std::max)(0.0f, (std::min)(1.0f, v)); };

  float hh, ss, vv;
  ImGui::ColorConvertRGBtoHSV(clamp01(rgb[0]), clamp01(rgb[1]), clamp01(rgb[2]), hh, ss, vv);

  const float padX = 9.0f;
  const float headH = 26.0f;
  const float railW = 18.0f;
  const float qH = 110.0f;
  const float qW = (std::max)(80.0f, availW - padX * 2.0f - railW - 10.0f);
  const float cardH = headH + qH + 14.0f;
  const ImVec2 c1(curPos.x + availW, curPos.y + cardH);

  // Sin boton propio: la tarjeta es solo visual (igual que Theme Studio) y los
  // unicos items son el cuadrado SV y el carril, asi ningun clic se pierde en
  // una capa intermedia.
  char hovId[96];
  snprintf(hovId, sizeof(hovId), "cpick_%s", id);
  const bool cardHov = ImGui::IsMouseHoveringRect(curPos, c1);
  if (cardHov) Sound::Hover(hovId);

  char animId[64];
  snprintf(animId, sizeof(animId), "cpk_h::%s", id);
  float& ht = HoverAnim(animId);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  EaseHover(ht, cardHov, dt);
  const float hte = Smooth01(ht);

  // Tarjeta: mismo fill + filo + hairline cenital que el resto de controles.
  d->AddRectFilled(curPos, c1, hte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(curPos, c1, hte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(curPos.x + bc, curPos.y + 0.5f), ImVec2(c1.x - bc, curPos.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * hte)), 1.0f);
  }

  // Cabecera: etiqueta a la izquierda, hex + muestra a la derecha.
  char hex[16];
  snprintf(hex, sizeof(hex), "#%02X%02X%02X",
           (int)(clamp01(rgb[0]) * 255.0f + 0.5f),
           (int)(clamp01(rgb[1]) * 255.0f + 0.5f),
           (int)(clamp01(rgb[2]) * 255.0f + 0.5f));
  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(curPos.x + padX, curPos.y + 7.0f),
             hte > 0.01f ? SUB_LABEL_HOV : SUB_LABEL, label);
  if (g_bodyFont) ImGui::PopFont();
  if (g_monoFont) ImGui::PushFont(g_monoFont);
  const ImVec2 hexSz = ImGui::CalcTextSize(hex);
  d->AddText(ImVec2(c1.x - padX - hexSz.x - 20.0f, curPos.y + 7.0f), SUB_VALUE, hex);
  if (g_monoFont) ImGui::PopFont();
  d->AddRectFilled(ImVec2(c1.x - padX - 14.0f, curPos.y + 6.0f),
                   ImVec2(c1.x - padX, curPos.y + 20.0f),
                   C32((int)(clamp01(rgb[0]) * 255.0f + 0.5f),
                       (int)(clamp01(rgb[1]) * 255.0f + 0.5f),
                       (int)(clamp01(rgb[2]) * 255.0f + 0.5f), 255), 3.0f);
  d->AddRect(ImVec2(c1.x - padX - 14.0f, curPos.y + 6.0f),
             ImVec2(c1.x - padX, curPos.y + 20.0f), SUB_EDGE, 3.0f, 1.0f, 0);

  // Picker: cuadrado SV + carril de matiz (igual que Theme Studio).
  const ImVec2 q0(curPos.x + padX, curPos.y + headH + 4.0f);
  const ImVec2 q1(q0.x + qW, q0.y + qH);
  const ImVec2 h0(q1.x + 10.0f, q0.y), h1(h0.x + railW, q1.y);
  float hr, hg, hb;
  ImGui::ColorConvertHSVtoRGB(hh, 1.0f, 1.0f, hr, hg, hb);
  const ImU32 hueCol = C32((int)(hr * 255.0f + 0.5f), (int)(hg * 255.0f + 0.5f),
                           (int)(hb * 255.0f + 0.5f), 255);

  char svId[64], hueId[64];
  snprintf(svId, sizeof(svId), "cpk_sv_%s", id);
  snprintf(hueId, sizeof(hueId), "cpk_hue_%s", id);
  ImGui::SetCursorScreenPos(q0);
  ImGui::PushID(svId);
  ImGui::InvisibleButton("##cpksv", ImVec2(qW, qH));
  if (ImGui::IsItemHovered()) Sound::Hover(svId);
  if (ImGui::IsItemActive() && ImGui::IsMouseDown(0)) {
    const ImVec2 m = ImGui::GetIO().MousePos;
    ss = clamp01((m.x - q0.x) / qW);
    vv = 1.0f - clamp01((m.y - q0.y) / qH);
    ImGui::ColorConvertHSVtoRGB(hh, ss, vv, rgb[0], rgb[1], rgb[2]);
    edited = true;
  }
  ImGui::PopID();
  d->AddRectFilledMultiColor(q0, q1, C32(255, 255, 255, 255), hueCol,
                             C32(0, 0, 0, 255), C32(0, 0, 0, 255));
  d->AddRect(q0, q1, C32(255, 255, 255, 36), 6.0f, 1.0f, 0);
  {
    const ImVec2 mk(q0.x + ss * qW, q0.y + (1.0f - vv) * qH);
    d->AddCircleFilled(mk, 6.0f, C32(0, 0, 0, 90), 22);
    d->AddCircle(mk, 6.0f, C32(255, 255, 255, 240), 22, 2.0f);
  }

  ImGui::SetCursorScreenPos(h0);
  ImGui::PushID(hueId);
  ImGui::InvisibleButton("##cpkhue", ImVec2(railW, qH));
  if (ImGui::IsItemHovered()) Sound::Hover(hueId);
  if (ImGui::IsItemActive() && ImGui::IsMouseDown(0)) {
    const float pct = clamp01((ImGui::GetIO().MousePos.y - h0.y) / (h1.y - h0.y));
    hh = (std::min)(0.999f, pct);
    ImGui::ColorConvertHSVtoRGB(hh, ss, vv, rgb[0], rgb[1], rgb[2]);
    edited = true;
  }
  ImGui::PopID();
  for (int i = 0; i < 6; i++) {
    float a0, a1, a2, b0, b1, b2;
    ImGui::ColorConvertHSVtoRGB((float)i / 6.0f, 1.0f, 1.0f, a0, a1, a2);
    ImGui::ColorConvertHSVtoRGB((float)(i + 1) / 6.0f, 1.0f, 1.0f, b0, b1, b2);
    const ImU32 cA = C32((int)(a0 * 255.0f + 0.5f), (int)(a1 * 255.0f + 0.5f),
                         (int)(a2 * 255.0f + 0.5f), 255);
    const ImU32 cB = C32((int)(b0 * 255.0f + 0.5f), (int)(b1 * 255.0f + 0.5f),
                         (int)(b2 * 255.0f + 0.5f), 255);
    const float y0 = h0.y + (h1.y - h0.y) * (float)i / 6.0f;
    const float y1 = h0.y + (h1.y - h0.y) * (float)(i + 1) / 6.0f;
    d->AddRectFilledMultiColor(ImVec2(h0.x, y0), ImVec2(h1.x, y1), cA, cA, cB, cB);
  }
  d->AddRect(h0, h1, C32(255, 255, 255, 36), 5.0f, 1.0f, 0);
  {
    const float ky = h0.y + hh * (h1.y - h0.y);
    d->AddRectFilled(ImVec2(h0.x - 3.0f, ky - 2.0f), ImVec2(h1.x + 3.0f, ky + 2.0f),
                     C32(255, 255, 255, 235), 2.0f);
    d->AddRect(ImVec2(h0.x - 3.5f, ky - 2.5f), ImVec2(h1.x + 3.5f, ky + 2.5f),
               C32(0, 0, 0, 170), 2.0f, 1.0f, 0);
  }

  SetCursorAfterWidget(ImVec2(curPos.x, curPos.y + cardH + 5.0f));
  return edited;
}

// ---------------------------------------------------------------------------
//  COLOR EN DESPLEGABLE (2026-10-23)
// ---------------------------------------------------------------------------
// Todas las configuraciones de modulo muestran el color como una fila cerrada
// (etiqueta + hex + muestra + chevron). El selector HSV completo solo aparece
// al desplegarla, para que cuatro colores seguidos no ocupen media pagina.
static bool CustomColorDropdown(const char* id, const char* label, float* rgb) {
  if (!id || !rgb) return false;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float rowH = 44.0f;
  ImDrawList* d = ImGui::GetWindowDrawList();

  static std::unordered_map<std::string, bool> s_open;
  bool& open = s_open[id];

  char btnId[160];
  snprintf(btnId, sizeof(btnId), "##coldd_%s", id);
  ImGui::InvisibleButton(btnId, ImVec2(availW, rowH));
  const bool hovered = ImGui::IsItemHovered();
  if (hovered) Sound::Hover(btnId);
  if (ImGui::IsItemClicked(0)) {
    open = !open;
    Sound::Play(Sound::Kind::Click);
  }

  char animId[160];
  snprintf(animId, sizeof(animId), "coldd_h::%s", id);
  float& ht = HoverAnim(animId);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  EaseHover(ht, hovered || open, dt);
  const float hte = Smooth01(ht);

  const ImVec2 p1(p.x + availW, p.y + rowH);
  d->AddRectFilled(p, p1, hte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(p, p1, hte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(p.x + bc, p.y + 0.5f), ImVec2(p1.x - bc, p.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * hte)), 1.0f);
  }

  auto clamp01 = [](float v) { return (std::max)(0.0f, (std::min)(1.0f, v)); };
  const int cr = (int)(clamp01(rgb[0]) * 255.0f + 0.5f);
  const int cg = (int)(clamp01(rgb[1]) * 255.0f + 0.5f);
  const int cb = (int)(clamp01(rgb[2]) * 255.0f + 0.5f);
  char hex[16];
  snprintf(hex, sizeof(hex), "#%02X%02X%02X", cr, cg, cb);

  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(p.x + 10.0f, p.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f),
             hte > 0.01f ? SUB_VALUE : SUB_LABEL, label);
  if (g_bodyFont) ImGui::PopFont();

  const float sw = 20.0f;
  const ImVec2 sq1(p1.x - 30.0f, p.y + (rowH - sw) * 0.5f);
  const ImVec2 sq0(sq1.x - sw, sq1.y);
  d->AddRectFilled(sq0, sq1, C32(cr, cg, cb, 255), 5.0f);
  d->AddRect(sq0, sq1, C32(255, 255, 255, 70), 5.0f, 1.0f, 0);

  if (g_smallFont) ImGui::PushFont(g_smallFont);
  const ImVec2 hs = ImGui::CalcTextSize(hex);
  d->AddText(ImVec2(sq0.x - 8.0f - hs.x, p.y + (rowH - hs.y) * 0.5f),
             C32(190, 198, 208, 255), hex);
  if (g_smallFont) ImGui::PopFont();

  DrawIconChevron(d, ImVec2(p1.x - 14.0f, p.y + rowH * 0.5f), 6.0f,
                  C32(190, 198, 208, 255), open);

  ImGui::SetCursorScreenPos(ImVec2(p.x, p1.y + 5.0f));
  bool edited = false;
  if (open) {
    edited = CustomColorPicker(id, T("Color"), rgb);
  }
  return edited;
}

// Boton de ojo para T("Mostrar en el ArrayList"): activado = ojo con hover
// (brillo + filo de acento), desactivado = ojo apagado sin hover.
static bool CustomEyeButton(const char* id, const char* label, bool* pVal) {
  if (!pVal) return false;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float rowH = 40.0f;
  ImDrawList* d = ImGui::GetWindowDrawList();

  char btnId[64];
  snprintf(btnId, sizeof(btnId), "##eyebtn_%s", id);
  ImGui::InvisibleButton(btnId, ImVec2(availW, rowH));
  bool clicked = ImGui::IsItemClicked(0);
  bool hovered = ImGui::IsItemHovered();
  if (hovered) Sound::Hover(btnId);
  if (clicked) {
    *pVal = !(*pVal);
    Sound::Play(Sound::Kind::Toggle);
  }

  char animId[64];
  snprintf(animId, sizeof(animId), "eye_h::%s", id);
  float& ht = HoverAnim(animId);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  // Sin hover cuando esta apagado: la animacion solo vive encendido.
  EaseHover(ht, hovered && *pVal, dt);
  const float hte = Smooth01(ht);

  // Tarjeta oscura igual que el resto de filas.
  const ImVec2 p1(p.x + availW, p.y + rowH);
  d->AddRectFilled(p, p1, hte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(p, p1, hte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(p.x + bc, p.y + 0.5f), ImVec2(p1.x - bc, p.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * hte)), 1.0f);
  }

  // Etiqueta.
  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  // Con el ojo apagado la fila NO reacciona al hover en absoluto: solo el
  // estado encendido tiene brillo, filo y etiqueta iluminada.
  d->AddText(ImVec2(p.x + 9.0f, p.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f),
             *pVal ? SUB_VALUE : SUB_LABEL, label);
  if (g_bodyFont) ImGui::PopFont();

  // Ojo a la derecha: encendido blanco con halo en hover, apagado gris tenue.
  const ImVec2 eyeC(p1.x - 24.0f, p.y + rowH * 0.5f);
  if (*pVal && hte > 0.001f && g_visualTheme.glow > 0.01f) {
    Visual::OuterGlow(d, ImVec2(eyeC.x - 13.0f, eyeC.y - 13.0f),
                      ImVec2(eyeC.x + 13.0f, eyeC.y + 13.0f), 13.0f,
                      WithA(SUB_RED, (int)(86 * hte * g_visualTheme.glow)), 1.0f, 3.5f);
  }
  if (g_iconFont) {
    const ImU32 eyeCol = *pVal
        ? C32(255, 255, 255, 235)
        : C32(110, 116, 124, 140);
    DrawFontIcon(d, g_iconFont, (ImWchar)0xf06e, eyeC, 17.0f, eyeCol, 0.0f);
  }

  SetCursorAfterWidget(ImVec2(p.x, p.y + rowH + 5.0f));
  return clicked;
}

static void CustomSubKeybind(const char* id, const char* modId, int* pKey, int modIdx) {
  if (!pKey) return;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float rowH = 40.0f;
  ImDrawList* d = ImGui::GetWindowDrawList();

  bool isCapturing = (g_capturingKeyIdx == modIdx);
  std::string kStr = isCapturing ? "..." : (*pKey == 0 ? "None" : KeyToStr(*pKey, modId));
  ImVec2 kbdSz = ImGui::CalcTextSize(kStr.c_str());
  const float kbdW = (std::max)(kbdSz.x + 20.0f, 54.0f);
  const float kbdH = 24.0f;
  ImVec2 kbdPos(p.x + availW - kbdW - 8.0f, p.y + (rowH - kbdH) * 0.5f);
  ImVec2 kbdMax(kbdPos.x + kbdW, kbdPos.y + kbdH);

  char kbdBtnId[64];
  snprintf(kbdBtnId, sizeof(kbdBtnId), "##subkbd_%s_%d", id, modIdx);
  ImGui::SetCursorScreenPos(kbdPos);
  ImGui::InvisibleButton(kbdBtnId, ImVec2(kbdW, kbdH));
  bool kbdHov = ImGui::IsItemHovered();
  if (kbdHov) Sound::Hover(kbdBtnId);
  if (kbdHov && ImGui::IsMouseClicked(0)) {
    g_capturingKeyIdx = isCapturing ? -1 : modIdx;
    Sound::Play(Sound::Kind::Click);
  }

  // ---- Tarjeta oscura: etiqueta a la izquierda + chip de tecla a la derecha.
  const ImVec2 p1(p.x + availW, p.y + rowH);
  char cardAnimId[64];
  snprintf(cardAnimId, sizeof(cardAnimId), "kb_sub_h::%s_%d", id, modIdx);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  float& cht = HoverAnim(cardAnimId);
  EaseHover(cht, kbdHov, dt);
  const float chte = Smooth01(cht);

  d->AddRectFilled(p, p1, chte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(p, p1, chte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(p.x + bc, p.y + 0.5f), ImVec2(p1.x - bc, p.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * chte)), 1.0f);
  }

  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(p.x + 9.0f, p.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f),
             chte > 0.01f ? SUB_LABEL_HOV : SUB_LABEL, "Module bind");
  if (g_bodyFont) ImGui::PopFont();

  // Chip: hundido si no hay tecla, rojo del navbar si hay bind, mint al capturar.
  if (isCapturing) {
    const float pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 6.0f);
    d->AddRectFilled(kbdPos, kbdMax, WithA(SUB_RED, 90), 7.0f);
    d->AddRect(kbdPos, kbdMax, C32(255, 255, 255, (int)(120 + 80 * pulse)), 7.0f, 1.2f, 0);
    d->AddText(ImVec2(kbdPos.x + (kbdW - kbdSz.x) * 0.5f, kbdPos.y + 4.5f),
               Visual::OnNav(IM_COL32(255, 255, 255, 255)), kStr.c_str());
  } else if (*pKey == 0) {
    d->AddRectFilled(kbdPos, kbdMax, SUB_TRACK, 7.0f);
    d->AddRect(kbdPos, kbdMax, kbdHov ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 7.0f, 1.0f, 0);
    d->AddText(ImVec2(kbdPos.x + (kbdW - kbdSz.x) * 0.5f, kbdPos.y + 4.5f),
               kbdHov ? SUB_LABEL_HOV : SUB_MUTED, kStr.c_str());
  } else {
    if (g_visualTheme.glow > 0.01f) {
      Visual::OuterGlow(d, kbdPos, kbdMax, 5.0f,
                        WithA(SUB_RED, (int)(70 * g_visualTheme.glow)), 1.0f, 3.0f);
    }
    d->AddRectFilled(kbdPos, kbdMax, SUB_RED, 7.0f);
    d->AddRect(kbdPos, kbdMax, C32(0, 0, 0, 150), 7.0f, 1.0f, 0);
    d->AddLine(ImVec2(kbdPos.x + 4.0f, kbdPos.y + 0.5f), ImVec2(kbdMax.x - 4.0f, kbdPos.y + 0.5f),
               C32(255, 255, 255, 90), 1.0f);
    d->AddText(ImVec2(kbdPos.x + (kbdW - kbdSz.x) * 0.5f, kbdPos.y + 4.5f),
               Visual::OnNav(IM_COL32(255, 255, 255, 255)), kStr.c_str());
  }

  SetCursorAfterWidget(ImVec2(p.x, p.y + rowH + 5.0f));
}

static float s_actualSubconfigHeights[128] = {};

static float GetModuleSubconfigHeight(const std::string& id, int modIdx = -1) {
  if (modIdx >= 0 && modIdx < 128 && s_actualSubconfigHeights[modIdx] > 20.0f) {
    return s_actualSubconfigHeights[modIdx];
  }
  {
    int n = 0;
    const SlinkyCombat::OptionDef* opts = SlinkyCombat::OptionsFor(id.c_str(), n);
    if (opts && n > 0) {
      float h = 60.0f;
      std::string lastBase;
      for (int i = 0; i < n; ++i) {
        const std::string key = opts[i].key ? opts[i].key : "";
        std::string base = key;
        const size_t dot = base.rfind('.');
        const bool range = dot != std::string::npos;
        if (range) base = base.substr(0, dot);
        if (range && base != lastBase) {
          h += 28.0f;
          lastBase = base;
        }
        h += opts[i].type == SlinkyCombat::OptType::Choice ? 58.0f : 47.0f;
      }
      return h;
    }
  }
  if (SlinkyMovement::FindModule(id.c_str())) {
    int n = 0;
    const SlinkyMovement::OptionDef* opts =
        SlinkyMovement::OptionsFor(id.c_str(), n);
    float h = 60.0f;
    for (int i = 0; opts && i < n; ++i) {
      h += opts[i].type == SlinkyMovement::OptType::Choice ? 58.0f : 47.0f;
    }
    return h;
  }
  if (SlinkyPlayer::FindModule(id.c_str())) {
    int n = 0;
    const SlinkyPlayer::OptionDef* opts =
        SlinkyPlayer::OptionsFor(id.c_str(), n);
    float h = 60.0f;
    for (int i = 0; opts && i < n; ++i) {
      h += opts[i].type == SlinkyPlayer::OptType::Choice ? 58.0f : 47.0f;
    }
    return h;
  }
  if (SlinkyVisual::FindModule(id.c_str())) {
    int n = 0;
    const SlinkyVisual::OptionDef* opts =
        SlinkyVisual::OptionsFor(id.c_str(), n);
    float h = 60.0f;
    for (int i = 0; opts && i < n; ++i) {
      h += opts[i].type == SlinkyVisual::OptType::Choice ? 58.0f : 47.0f;
    }
    return h;
  }
  if (SlinkyWorld::FindModule(id.c_str())) {
    int n = 0;
    const SlinkyWorld::OptionDef* opts =
        SlinkyWorld::OptionsFor(id.c_str(), n);
    float h = 60.0f;
    for (int i = 0; opts && i < n; ++i) {
      h += opts[i].type == SlinkyWorld::OptType::Choice ? 58.0f : 47.0f;
    }
    return h;
  }
  // Estimaciones iniciales seguras para evitar parpadeos (medidas reales con el
  // nuevo layout de tarjetas: 47 slider/dual, 58 segmentado, 40 toggle/keybind;
  // todas incluyen ya el toggle T("Mostrar en el ArrayList") de la cabecera).
  // Desde 2026-09-20 los modulos con secciones suman tambien los divisores
  // (28px el primero, 35px los siguientes: 12px de aire + 20px de rotulo + 3px).
  if (id == "leftclicker") return 1155.0f;   // 20 controles + 4 secciones
  if (id == "velocity") return 550.0f;       // 17 controles + 4 secciones
  if (id == "aimassist") return 1283.0f;     // 26 controles + 4 secciones
  if (id == "killaura") return 630.0f;       // 24 controles + 4 secciones
  if (id == "autoblock") return 460.0f;      // 7 controles + 2 secciones
  if (id == "blockhit") return 1145.0f;      // 36 controles + 4 secciones
  if (id == "hitselect") return 930.0f;      // 15 controles + 4 secciones (motor Vape WTap)
  if (id == "aimbot") return 520.0f;         // 8 controles + 3 secciones
  if (id == "reach") return 508.0f;          // 9 controles + 2 secciones
  if (id == "hitboxes") return 545.0f;       // 8 controles + 2 secciones
  if (id == "backtrack") return 420.0f;      // 6 controles (spec JAR) + 2 secciones
  if (id == "rodaimbot") return 490.0f;      // 8 controles + 2 secciones
  if (id == "sprintreset") return 480.0f;    // 7 controles + 3 secciones
  if (id == "autoburn") return 480.0f;       // 7 controles + 3 secciones
  if (id == "criticals") return 355.0f;      // 5 controles + 2 secciones
  if (id == "kbdelay") return 345.0f;        // 5 controles + 2 secciones
  if (id == "morekb") return 550.0f;         // 8 controles (spec JAR) + 3 secciones
  if (id == "targetstrafe") return 340.0f;   // 5 controles + 2 secciones
  if (id == "keeprange") return 390.0f;      // 5 controles + 2 secciones
  if (id == "stap") return 390.0f;           // 5 controles + 2 secciones
  if (id == "wtap") return 430.0f;           // 8 controles + 2 secciones
  if (id == "rightclicker") return 275.0f;
  if (id == "scaffold") return 780.0f;    // 15 controles + 5 secciones
  if (id == "invmanager") return 470.0f;  // 7 controles + 2 secciones
  if (id == "cheststealer") return 640.0f;// 12 controles + 5 secciones
  if (id == "fastplace") return 420.0f;   // 6 controles + 2 secciones
  if (id == "fastbreak") return 380.0f;   // 5 controles + 2 secciones
  if (id == "legitscaffold") return 700.0f;
  if (id == "safewalk") return 640.0f;
  if (id == "bedbreaker") return 500.0f;
  if (id == "noslow") return 560.0f;
  if (id == "clutch") return 300.0f;
  return 265.0f;
}

// Continuacion de la cadena de subconfigs (MSVC limita los bloques anidados:
// C1061, asi que la cadena va partida en dos funciones).
static void RenderModuleSubconfigTail(const std::string& id, const ModuleInfo& m, Settings& s) {
  if (id == "icespeed") {
    // MOVEMENT (JAR movement.IceSpeed): carta "Friction Parameters".
    CustomSectionDivider("is_s1", T("Friction Parameters"), true);
    CustomSliderCompact(T("Deslizamiento"), &s.iceSpeedSlipperiness, 0.96f, 1.05f, 0.001f, "x");
    CustomSubToggle("is_pi", "Packed ice", &s.iceSpeedPackedIce);
  } else if (id == "snaptap") {
    // MOVEMENT (JAR movement.SnapTap): carta "SOCD Resolution".
    CustomSectionDivider("sn_s1", T("SOCD Resolution"), true);
    { const char* modes[] = { "Both", "Strafe (A/D)", "Forward/Back (W/S)" };
      CustomSegmentedControl("sn_mode", T("Modo"), &s.snapTapMode, modes, 3); }
  } else if (id == "bedbreaker") {
    // Targeting / Timing / Rotations / Render
    CustomSectionDivider("bb_s1", T("Objetivo"), true);
    CustomSliderCompact(T("Rango"), &s.bedBreakerRange, 1.0f, 6.0f, 0.1f, "m");
    CustomSectionDivider("bb_s2", T("Tiempos"));
    CustomSliderCompact(T("Retraso mín"), &s.bedBreakerMinDelay, 1.0f, 10.0f, 1.0f, "ms");
    CustomSliderCompact(T("Retraso máx"), &s.bedBreakerMaxDelay, 1.0f, 20.0f, 1.0f, "ms");
    CustomSectionDivider("bb_s3", T("Rotación"));
    { const char* modes[] = { "Smooth", "Snap", "None" };
      CustomSegmentedControl("bb_rot", T("Rotación"), &s.bedBreakerRotation, modes, 3); }
    CustomSliderCompact(T("Vel. rotación"), &s.bedBreakerRotSpeed, 1.0f, 30.0f, 1.0f, "");
    CustomSliderCompact(T("Ruido"), &s.bedBreakerRotNoise, 0.0f, 2.0f, 0.05f, "");
    CustomSectionDivider("bb_s4", T("Visual"));
    CustomSubToggle("bb_wall", T("A través de paredes"), &s.bedBreakerThroughWalls);
    CustomSubToggle("bb_swing", "Swing", &s.bedBreakerSwing);
  } else if (id == "noslow") {
    // Bypass Engine / Per-Item Motion / Humanization
    CustomSectionDivider("ns_s1", T("Motor de bypass"), true);
    { const char* modes[] = { "Grim", "Grim Food", "Vanilla", "NCP", "Watchdog" };
      CustomSegmentedControl("ns_byp", "Bypass", &s.noSlowBypass, modes, 5); }
    { const char* modes[] = { "All", "Food", "Block", "Bow" };
      CustomSegmentedControl("ns_flt", T("Filtro de item"), &s.noSlowItemFilter, modes, 4); }
    CustomSubToggle("ns_gr", T("Sólo en suelo"), &s.noSlowGroundOnly);
    CustomSectionDivider("ns_s2", T("Movimiento por item"));
    CustomSliderCompact(T("Intensidad"), &s.noSlowIntensity, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Mov. espada"), &s.noSlowSwordMotion, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Mov. comida"), &s.noSlowFoodMotion, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Mov. arco"), &s.noSlowBowMotion, 0.0f, 100.0f, 5.0f, "%");
    CustomSectionDivider("ns_s3", T("Humanización"));
    CustomSubToggle("ns_rnd", T("Aleatorizar"), &s.noSlowRandomize);
  } else if (id == "timer") {
    // MOVEMENT (JAR movement.Timer): carta "Timer Mode" + Max Power.
    CustomSectionDivider("tm_s1", T("Timer Mode"), true);
    { const char* modes[] = { "Normal", T("Legit"), "Blatant" };
      CustomSegmentedControl("tm_mode", T("Modo"), &s.timerMode, modes, 3); }
    CustomSubToggle("tm_max", "Max Power", &s.timerMaxPower);
  } else if (id == "fastladder") {
    // MOVEMENT (JAR movement.FastLadder): carta "Climb Speed".
    CustomSectionDivider("fl_s1", T("Climb Speed"), true);
    CustomSliderCompact(T("Velocidad"), &s.fastLadderSpeed, 0.15f, 0.8f, 0.05f, "x");
  } else if (id == "antipush") {
    // MOVEMENT (JAR movement.AntiPush): carta "Push Resistance Mode".
    CustomSectionDivider("ap_s1", T("Push Resistance Mode"), true);
    { const char* modes[] = { "Normal", T("Legit"), "Blatant" };
      CustomSegmentedControl("ap_mode", T("Modo"), &s.antiPushMode, modes, 3); }
    CustomSubToggle("ap_max", "Max Power", &s.antiPushMaxPower);
  } else if (id == "invwalk") {
    // MOVEMENT (JAR movement.InvMove): "Allowed GUIs", "Movement Controls" y
    // "Camera Controls (OpenMyau)".
    CustomSectionDivider("iv_s1", T("Allowed GUIs"), true);
    CustomSubToggle("iv_ct", T("Container (cofres/hornos)"), &s.invMoveContainer);
    CustomSubToggle("iv_inv", T("Inventory (inventario)"), &s.invMoveInventory);
    CustomSectionDivider("iv_s2", T("Movement Controls"));
    CustomSubToggle("iv_sp", T("Permitir sprint"), &s.invMoveAllowSprint);
    CustomSubToggle("iv_sn", T("Permitir sneak"), &s.invMoveAllowSneak);
    CustomSectionDivider("iv_s3", T("Camera Controls (OpenMyau)"));
    CustomSubToggle("iv_rot", T("Girar en GUI (flechas)"), &s.invMoveRotateInGui);
    CustomSliderCompact(T("Velocidad de giro"), &s.invMoveRotateSpeed, 1.0f, 10.0f, 0.5f, "");
  } else if (id == "invmanager") {
    // Cleaning Rules / Limits & Timing
    CustomSectionDivider("im_s1", T("Reglas de limpieza"), true);
    CustomSubToggle("im_trash", T("Tirar basura"), &s.invManagerDropTrash);
    CustomSubToggle("im_dup", T("Tirar duplicados"), &s.invManagerDropDuplicates);
    CustomSubToggle("im_sort", T("Ordenar hotbar"), &s.invManagerSortHotbar);
    CustomSectionDivider("im_s2", T("Límites y tiempos"));
    CustomSliderCompact(T("Bloques máx"), &s.invManagerMaxBlocks, 64.0f, 512.0f, 64.0f, "");
    CustomSliderCompact(T("Retraso acción"), &s.invManagerActionDelay, 30.0f, 500.0f, 10.0f, "ms");
    CustomSliderCompact(T("Jitter"), &s.invManagerJitter, 0.0f, 80.0f, 5.0f, "ms");
    CustomSubToggle("im_sil", T("Modo silencioso"), &s.invManagerSilent);
  } else if (id == "cheststealer") {
    // Start / Steal / Close / Filter / Silent
    CustomSectionDivider("cs_s1", T("Inicio"), true);
    CustomSliderCompact(T("Inicio mín"), &s.chestStealerMinStart, 0.0f, 500.0f, 10.0f, "ms");
    CustomSliderCompact(T("Inicio máx"), &s.chestStealerMaxStart, 0.0f, 500.0f, 10.0f, "ms");
    CustomSectionDivider("cs_s2", T("Robo"));
    CustomSliderCompact(T("Robo mín"), &s.chestStealerMinSteal, 0.0f, 500.0f, 10.0f, "ms");
    CustomSliderCompact(T("Robo máx"), &s.chestStealerMaxSteal, 0.0f, 500.0f, 10.0f, "ms");
    CustomSubToggle("cs_shuf", T("Aleatorio"), &s.chestStealerShuffle);
    CustomSubToggle("cs_gauss", T("Retraso gaussiano"), &s.chestStealerGaussian);
    CustomSectionDivider("cs_s3", T("Cierre"));
    CustomSubToggle("cs_close", T("Cierre auto"), &s.chestStealerAutoClose);
    CustomSubToggle("cs_full", T("Cerrar si inv lleno"), &s.chestStealerAutoCloseFull);
    CustomSliderCompact(T("Cierre mín"), &s.chestStealerMinClose, 0.0f, 500.0f, 10.0f, "ms");
    CustomSliderCompact(T("Cierre máx"), &s.chestStealerMaxClose, 0.0f, 500.0f, 10.0f, "ms");
    CustomSectionDivider("cs_s4", T("Filtro"));
    CustomSubToggle("cs_trash", T("Ignorar basura"), &s.chestStealerIgnoreTrash);
    CustomSectionDivider("cs_s5", T("Silencio"));
    CustomSubToggle("cs_sil", T("Modo silencioso"), &s.chestStealerSilent);
  } else if (id == "stasis") {
    float stp = (float)s.stasisPulseTicks;
    if (CustomSliderCompact(T("Ticks de pulso físico"), &stp, 5.0f, 50.0f, 5.0f, "t")) {
      s.stasisPulseTicks = (int)stp;
    }
    CustomSubToggle("st_kb", T("Pausar por knockback"), &s.stasisPauseForKb);
  } else if (id == "antiafk") {
    CustomSliderCompact(T("Retraso"), &s.antiAfkDelay, 20.0f, 500.0f, 10.0f, "t");
  } else if (id == "antisuffocate") {
    CustomSubToggle("as_sw", "Swing", &s.antiSuffocateSwing);
  } else if (id == "antivoid") {
    CustomSectionDivider("av_s1", T("Modo AntiVoid"), true);
    { const char* modes[] = { "Collision", "Bounce", "Teleport" };
      CustomSegmentedControl("av_mode", T("Modo"), &s.antiVoidMode, modes, 3); }
    CustomSliderCompact(T("Caída mínima"), &s.antiVoidFallDistance, 2.0f, 15.0f, 1.0f, "m");
    CustomSliderCompact(T("Activar en Y"), &s.antiVoidTriggerY, -30.0f, 20.0f, 1.0f, "");
    CustomSubToggle("av_msg", T("Avisar en chat"), &s.antiVoidMessage);
  } else if (id == "autobuff") {
    CustomSectionDivider("ab_s1", T("Ajustes"), true);
    { const char* modes[] = { "Normal", T("Legit"), "Blatant" };
      CustomSegmentedControl("ab_mode", T("Modo"), &s.autoBuffMode, modes, 3); }
    CustomSubToggle("ab_gap", "Gapple fallback", &s.autoBuffGapple);
    CustomSectionDivider("ab_s2", T("Máxima potencia"));
    CustomSubToggle("ab_max", T("Máxima potencia"), &s.autoBuffMaxPower);
  } else if (id == "autohead") {
    CustomSectionDivider("ah_s1", T("Disparo"), true);
    CustomSliderCompact(T("Umbral de vida"), &s.autoHeadThreshold, 2.0f, 20.0f, 1.0f, "hp");
    CustomSubToggle("ah_cb", T("Sólo en combate"), &s.autoHeadOnlyCombat);
    CustomSectionDivider("ah_s2", T("Retraso"));
    CustomSubToggle("ah_cd", "Cooldown", &s.autoHeadCooldown);
    CustomSliderCompact(T("Retraso mín"), &s.autoHeadMinDelay, 5.0f, 300.0f, 5.0f, "s");
    CustomSliderCompact(T("Retraso máx"), &s.autoHeadMaxDelay, 5.0f, 300.0f, 5.0f, "s");
  } else if (id == "autojump") {
    CustomSectionDivider("aj_s1", T("Modo"), true);
    { const char* modes[] = { "Always", "On Wall" };
      CustomSegmentedControl("aj_mode", T("Modo"), &s.autoJumpMode, modes, 2); }
    CustomSectionDivider("aj_s2", T("Tiempos"));
    CustomSliderCompact(T("Prob. salto"), &s.autoJumpChance, 50.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Retraso mín"), &s.autoJumpMinDelay, 0.0f, 10.0f, 1.0f, "t");
    CustomSliderCompact(T("Retraso máx"), &s.autoJumpMaxDelay, 0.0f, 20.0f, 1.0f, "t");
    CustomSectionDivider("aj_s3", T("Movimiento"));
    CustomSubToggle("aj_sp", T("Sprint auto"), &s.autoJumpSprint);
  } else if (id == "autopotion") {
    CustomSectionDivider("ap_s1", T("Modo"), true);
    { const char* modes[] = { "Normal", T("Legit"), "Blatant" };
      CustomSegmentedControl("ap_mode", T("Modo"), &s.autoPotionMode, modes, 3); }
    CustomSubToggle("ap_gap", T("Manzana dorada"), &s.autoPotionGapple);
    CustomSliderCompact(T("Enfriamiento"), &s.autoPotionCooldown, 20.0f, 200.0f, 5.0f, "t");
    CustomSectionDivider("ap_s2", T("Máxima potencia"));
    CustomSubToggle("ap_max", T("Máxima potencia"), &s.autoPotionMaxPower);
  } else if (id == "autoplace") {
    CustomSectionDivider("apl_s1", T("Tiempos"), true);
    CustomSliderCompact(T("Retraso mín"), &s.autoPlaceMinDelay, 1.0f, 10.0f, 1.0f, "ms");
    CustomSliderCompact(T("Retraso máx"), &s.autoPlaceMaxDelay, 1.0f, 20.0f, 1.0f, "ms");
    CustomSectionDivider("apl_s2", T("Condiciones"));
    CustomSubToggle("apl_req", T("Requerir bloque"), &s.autoPlaceRequireBlock);
    CustomSubToggle("apl_sn", T("Sólo agachado"), &s.autoPlaceOnlySneak);
    CustomSectionDivider("apl_s3", T("Visual"));
    CustomSubToggle("apl_sw", "Swing", &s.autoPlaceSwing);
  } else if (id == "fastuse") {
    CustomSliderCompact(T("Velocidad"), &s.fastUseSpeed, 1.0f, 24.0f, 1.0f, "");
  } else if (id == "autorespawn") {
    CustomSliderCompact(T("Retraso"), &s.autoRespawnDelay, 0.0f, 100.0f, 5.0f, "ms");
  } else if (id == "nojumpdelay") {
    CustomSubToggle("nj_sc", T("No con Scaffold"), &s.noJumpDelayNotScaffold);
    CustomSubToggle("nj_cb", T("Sólo en combate"), &s.noJumpDelayCombatOnly);
  } else if (id == "norotate") {
    { const char* modes[] = { "Silent", "Cancel" };
      CustomSegmentedControl("nr_mode", T("Modo"), &s.noRotateMode, modes, 2); }
  } else if (id == "potions") {
    CustomSectionDivider("pt_s1", T("Eliminar deb."), true);
    CustomSubToggle("pt_bl", T("Anti ceguera"), &s.potionsAntiBlind);
    CustomSubToggle("pt_na", T("Anti náusea"), &s.potionsAntiNausea);
    CustomSubToggle("pt_fa", T("Anti fatiga"), &s.potionsAntiFatigue);
    CustomSubToggle("pt_sl", T("Anti lentitud"), &s.potionsAntiSlowness);
    CustomSubToggle("pt_ac", T("Limpiar deb. auto"), &s.potionsAutoClear);
    CustomSectionDivider("pt_s2", T("Limpieza visual"));
    CustomSubToggle("pt_hp", T("Ocultar partículas"), &s.potionsHideParticles);
  } else if (id == "mouserawinput") {
    CustomSliderCompact(T("Sensibilidad"), &s.mouseRawSensitivity, 0.1f, 2.5f, 0.05f, "x");
    CustomSubToggle("mr_bp", T("Sin aceleración Win"), &s.mouseRawBypass);
  } else if (id == "namehider") {
    CustomSubToggle("nh_self", T("Ocultar propio"), &s.nameHiderSelf);
    CustomSubToggle("nh_chat", T("Ocultar en chat"), &s.nameHiderChat);
    CustomSubToggle("nh_tag", T("Ocultar placas"), &s.nameHiderTags);
  } else if (id == "inventorysync") {
    // Sin ajustes: sincroniza IDs de transacción solo.
  } else if (id == "bridgeassist") {
    CustomSectionDivider("ba_s1", T("Asistencia"), true);
    CustomSubToggle("ba_sn", T("Sneak auto (Eagle)"), &s.bridgeAssistAutoSneak);
    CustomSubToggle("ba_pl", T("Auto colocar"), &s.bridgeAssistAutoPlace);
    CustomSubToggle("ba_pk", T("Bloqueo pitch"), &s.bridgeAssistPitchLock);
    CustomSubToggle("ba_yw", T("Snap yaw 45°/90°"), &s.bridgeAssistYawSnap);
    CustomSectionDivider("ba_s2", T("Ángulo"));
    CustomSliderCompact(T("Ángulo pitch"), &s.bridgeAssistPitchAngle, 60.0f, 88.0f, 0.5f, "°");
    CustomSectionDivider("ba_s3", T("Condiciones"));
    CustomSubToggle("ba_bl", T("Sólo bloques"), &s.bridgeAssistBlocksOnly);
    CustomSubToggle("ba_bw", T("Sólo hacia atrás"), &s.bridgeAssistOnlyBackwards);
    CustomSubToggle("ba_cc", T("Contador bloques"), &s.bridgeAssistShowCounter);
  } else if (id == "nofall") {
    CustomSectionDivider("nf_s1", T("Prevención"), true);
    { const char* modes[] = { "Packet", "Edit", "NoGround", "Vulcan", "Cancel" };
      CustomSegmentedControl("nf_mode", T("Modo"), &s.noFallMode, modes, 5); }
    CustomSliderCompact(T("Distancia caída"), &s.noFallDistance, 0.5f, 15.0f, 0.1f, "m");
    CustomSubToggle("nf_vd", T("Ignorar vacío"), &s.noFallIgnoreVoid);
  } else if (id == "speed") {
    CustomSliderCompact(T("Velocidad"), &s.speedValue, 0.0f, 100.0f, 1.0f, "%");
  } else if (id == "visualtargetesp") {
    // VISUAL (spec JAR visual.TargetESP)
    { const char* pt[] = { T("Cabeza"), T("Cuerpo"), T("Pies") };
      CustomSegmentedControl("te_pt", T("Punto"), &s.targetEspPoint, pt, 3); }
    { const char* cl[] = { T("Verde"), T("Rojo"), T("Azul"), T("Amarillo"), T("Blanco"), "Aqua", T("Morado") };
      CustomSegmentedControl("te_cl", T("Color"), &s.targetEspColor, cl, 7); }
    CustomSliderCompact(T("Ancho"), &s.targetEspWidth, 0.5f, 5.0f, 0.5f, "px");
    CustomSliderCompact(T("Alcance"), &s.targetEspRange, 8.0f, 256.0f, 8.0f, "m");
    CustomSubToggle("te_wall", T("Atraviesa paredes"), &s.targetEspThroughWalls);
    CustomSubToggle("te_vis", T("Solo visibles"), &s.targetEspOnlyVisible);
  } else if (id == "tracers") {
    // VISUAL (spec JAR visual.Tracers)
    { const char* pt[] = { T("Cabeza"), T("Cuerpo"), T("Pies") };
      CustomSegmentedControl("tr_pt", T("Punto"), &s.tracersPoint, pt, 3); }
    { const char* cl[] = { T("Verde"), T("Rojo"), T("Azul"), T("Amarillo"), T("Blanco"), "Aqua", T("Morado") };
      CustomSegmentedControl("tr_cl", T("Color"), &s.tracersColor, cl, 7); }
    CustomSliderCompact(T("Ancho"), &s.tracersWidth, 0.5f, 5.0f, 0.5f, "px");
    CustomSliderCompact(T("Alcance"), &s.tracersRange, 8.0f, 256.0f, 8.0f, "m");
    CustomSubToggle("tr_wall", T("Atraviesa paredes"), &s.tracersThroughWalls);
    CustomSubToggle("tr_vis", T("Solo visibles"), &s.tracersOnlyVisible);
  } else if (id == "mobesp") {
    // VISUAL (spec JAR visual.MobESP)
    CustomSubToggle("me_hos", T("Hostile"), &s.mobEspHostile);
    CustomSubToggle("me_pas", T("Passive"), &s.mobEspPassive);
    CustomSubToggle("me_ply", T("Players"), &s.mobEspPlayers);
    CustomSubToggle("me_rb", "Rainbow", &s.mobEspRainbow);
    CustomSliderCompact("Red", &s.mobEspR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.mobEspG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.mobEspB, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact(T("Rango"), &s.mobEspRange, 5.0f, 100.0f, 5.0f, "m");
  } else if (id == "itemesp") {
    // VISUAL (spec JAR visual.ItemESP)
    CustomSubToggle("ie_fill", T("Filled"), &s.itemEspFilled);
    CustomSubToggle("ie_rb", "Rainbow", &s.itemEspRainbow);
    CustomSliderCompact("Red", &s.itemEspR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.itemEspG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.itemEspB, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact(T("Rango"), &s.itemEspRange, 5.0f, 100.0f, 5.0f, "m");
  } else if (id == "chestesp") {
    // VISUAL (spec JAR visual.ChestESP)
    { const char* cm[] = { "Normal", T("Legit"), "Blatant" };
      CustomSegmentedControl("ce_mode", T("Modo"), &s.chestEspMode, cm, 3); }
    CustomSubToggle("ce_mp", T("Max Power"), &s.chestEspMaxPower);
    CustomSubToggle("ce_rb", "Rainbow", &s.chestEspRainbow);
    CustomSliderCompact("Chest Red", &s.chestEspR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Chest Green", &s.chestEspG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Chest Blue", &s.chestEspB, 0.0f, 255.0f, 1.0f, "");
  } else if (id == "bedesp") {
    // VISUAL (spec JAR visual.BedESP)
    CustomSliderCompact(T("Rango"), &s.bedEspRange, 2.0f, 30.0f, 1.0f, "m");
    CustomSliderCompact(T("Rate (escaneo)"), &s.bedEspRate, 0.1f, 3.0f, 0.1f, "s");
    CustomSubToggle("be_first", T("Solo la primera cama"), &s.bedEspFirstOnly);
    CustomSubToggle("be_rb", "Rainbow", &s.bedEspRainbow);
    CustomSliderCompact("Red", &s.bedEspR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.bedEspG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.bedEspB, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Alpha", &s.bedEspAlpha, 0.0f, 255.0f, 1.0f, "");
  } else if (id == "signesp") {
    // VISUAL (spec JAR visual.SignESP)
    CustomSubToggle("se_rb", "Rainbow", &s.signEspRainbow);
    CustomSliderCompact("Red", &s.signEspR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.signEspG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.signEspB, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact(T("Rango"), &s.signEspRange, 5.0f, 100.0f, 5.0f, "m");
  } else if (id == "tnttimer") {
    // VISUAL (spec JAR visual.TNTTimer)
    CustomSliderCompact(T("Rango"), &s.tntTimerRange, 10.0f, 100.0f, 5.0f, "m");
    CustomSubToggle("tt_bg", "Background", &s.tntTimerBackground);
    CustomSubToggle("tt_time", T("Color by time"), &s.tntTimerColorByTime);
    CustomSliderCompact(T("Altura del texto"), &s.tntTimerHeight, 0.0f, 3.0f, 0.1f, "");
    CustomSliderCompact("Red", &s.tntTimerR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.tntTimerG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.tntTimerB, 0.0f, 255.0f, 1.0f, "");
  } else if (id == "breadcrumbs") {
    // VISUAL (spec JAR visual.BreadCrumbs)
    CustomSliderCompact(T("Trail Duration"), &s.breadCrumbsDuration, 1.0f, 10.0f, 0.5f, "s");
    CustomSliderCompact(T("Line Width"), &s.breadCrumbsLineWidth, 1.0f, 6.0f, 0.5f, "px");
    CustomSubToggle("bc_sm", T("Smooth Splines"), &s.breadCrumbsSmooth);
    CustomSubToggle("bc_rb", "Rainbow", &s.breadCrumbsRainbow);
    CustomSliderCompact("Red", &s.breadCrumbsR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.breadCrumbsG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.breadCrumbsB, 0.0f, 255.0f, 1.0f, "");
  } else if (id == "playertrail") {
    // VISUAL (spec JAR visual.PlayerTrail)
    CustomSubToggle("pt_fade", "Fade", &s.playerTrailFade);
    CustomSubToggle("pt_rb", "Rainbow", &s.playerTrailRainbow);
    CustomSliderCompact("Red", &s.playerTrailR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.playerTrailG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.playerTrailB, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact(T("Line width"), &s.playerTrailLineWidth, 0.5f, 8.0f, 0.5f, "px");
    CustomSliderCompact(T("Max points"), &s.playerTrailMaxPoints, 10.0f, 500.0f, 10.0f, "");
  } else if (id == "jumpcircles") {
    // VISUAL (spec JAR visual.JumpCircles)
    CustomSliderCompact(T("Max Radius"), &s.jumpCirclesMaxRadius, 1.0f, 5.0f, 0.2f, "m");
    CustomSliderCompact(T("Ring Width"), &s.jumpCirclesRingWidth, 0.1f, 1.0f, 0.05f, "m");
    CustomSliderCompact(T("Fade Speed"), &s.jumpCirclesFadeSpeed, 1.0f, 10.0f, 0.5f, "");
    CustomSubToggle("jc_rb", "Rainbow", &s.jumpCirclesRainbow);
    CustomSliderCompact("Red", &s.jumpCirclesR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.jumpCirclesG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.jumpCirclesB, 0.0f, 255.0f, 1.0f, "");
  } else if (id == "trajectories") {
    // VISUAL (spec JAR visual.Trajectories)
    CustomSubToggle("tj_line", "Line", &s.trajLine);
    CustomSubToggle("tj_points", "Points", &s.trajPoints);
    CustomSliderCompact("Step size", &s.trajStepSize, 0.01f, 0.2f, 0.01f, "");
    CustomSliderCompact("Red", &s.trajR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.trajG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.trajB, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Alpha", &s.trajA, 0.0f, 255.0f, 1.0f, "");
  } else if (id == "explosions") {
    // VISUAL (spec JAR visual.Explosions)
    CustomSubToggle("ex_bl", T("Blast ring (inner)"), &s.explosionsBlastRing);
    CustomSubToggle("ex_dm", T("Damage ring (outer)"), &s.explosionsDamageRing);
    CustomSubToggle("ex_2d", T("2D Mode"), &s.explosions2D);
    CustomSubToggle("ex_rb", "Rainbow", &s.explosionsRainbow);
    CustomSliderCompact("Red", &s.explosionsR, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Green", &s.explosionsG, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Blue", &s.explosionsB, 0.0f, 255.0f, 1.0f, "");
    CustomSliderCompact("Alpha", &s.explosionsA, 0.0f, 255.0f, 1.0f, "");
  } else if (id == "itemphysics") {
    // VISUAL (spec JAR visual.ItemPhysics)
    CustomSliderCompact(T("Spin Speed"), &s.itemPhysicsSpinSpeed, 0.1f, 3.0f, 0.1f, "");
  } else if (id == "visualnohurtcam") {
    // VISUAL (spec JAR visual.NoHurtCam)
    CustomSubToggle("nhc_flash", T("Remove flash"), &s.visualNoHurtCamRemoveFlash);
  } else if (id == "bedplates") {
    // VISUAL (spec JAR visual.BedPlates)
    CustomSliderCompact("Distance", &s.bedPlatesDistance, 10.0f, 96.0f, 2.0f, "m");
    CustomSliderCompact("Scale", &s.bedPlatesScale, 0.5f, 2.5f, 0.1f, "");
    CustomSubToggle("bp_pl", T("Show Plates"), &s.bedPlatesShowPlates);
    CustomSubToggle("bp_df", T("Show Defense"), &s.bedPlatesShowDefense);
    CustomSubToggle("bp_tl", T("Show Best Tool"), &s.bedPlatesShowTool);
    CustomSubToggle("bp_ds", T("Show Distance"), &s.bedPlatesShowDistance);
    CustomSubToggle("bp_bx", T("Show 3D Bed Box"), &s.bedPlatesShowBox);
    { const char* bc[] = { T("Team Color"), T("Client Theme"), "Rainbow" };
      CustomSegmentedControl("bp_bc", T("Box Color"), &s.bedPlatesBoxColor, bc, 3); }
  } else if (id == "nametags") {
    // VISUAL Nametags Cloud Client: placa navbar + HeadFont + barra notificaciones
    // + franja superior de armadura/mano con iconos Webisso importados.
    CustomSectionDivider("nt_s1", "Label", true);
    CustomSliderCompact("Scale", &s.nametagScale, 0.5f, 2.0f, 0.1f, "x");
    CustomSliderCompact("Range", &s.nametagRange, 8.0f, 128.0f, 2.0f, "m");
    { const char* cm[] = { "Theme", "Custom" };
      CustomSegmentedControl("nt_cm", "Color", &s.nametagColorMode, cm, 2); }
    CustomSubToggle("nt_glow", "Glow", &s.nametagGlow);
    if (s.nametagColorMode == 1) {
      // Picker HSV propio (el de Theme Studio) adaptado a tarjeta de subconfig.
      float col[3] = { s.nametagR / 255.0f, s.nametagG / 255.0f, s.nametagB / 255.0f };
      if (CustomColorDropdown("nt_col", "Custom color", col)) {
        s.nametagR = (std::max)(0.0f, (std::min)(1.0f, col[0])) * 255.0f;
        s.nametagG = (std::max)(0.0f, (std::min)(1.0f, col[1])) * 255.0f;
        s.nametagB = (std::max)(0.0f, (std::min)(1.0f, col[2])) * 255.0f;
      }
    }
    CustomSectionDivider("nt_s2", "Health");
    CustomSubToggle("nt_hb", "Health bar", &s.nametagShowHealthBar);
    CustomSubToggle("nt_hn", "Health numbers", &s.nametagShowHealthNumber);
    CustomSectionDivider("nt_s3", "Equipment");
    CustomSubToggle("nt_ar", "Show armor", &s.nametagShowArmor);
    CustomSubToggle("nt_hd", "Held item", &s.nametagShowHeld);
    CustomSectionDivider("nt_s4", "Display & filters");
    CustomSubToggle("nt_bg", "Background", &s.nametagBackground);
    CustomSubToggle("nt_vn", "Hide vanilla", &s.nametagHideVanilla);
    CustomSubToggle("nt_vis", "Only visible", &s.nametagOnlyVisible);
    CustomSubToggle("nt_ds", "Show distance", &s.nametagShowDistance);
  } else if (id == "visualcoords") {
    // VISUAL (spec JAR visual.CoordsHUD)
    CustomSubToggle("vc_coords", T("Coords"), &s.visualCoordsShowCoords);
    CustomSubToggle("vc_dir", T("Direction"), &s.visualCoordsShowDirection);
    CustomSubToggle("vc_biome", T("Biome"), &s.visualCoordsShowBiome);
    CustomSubToggle("vc_fps", "FPS", &s.visualCoordsShowFps);
    CustomSubToggle("vc_cps", "CPS", &s.visualCoordsShowCps);
    CustomSubToggle("vc_speed", T("Speed"), &s.visualCoordsShowSpeed);
    CustomSliderCompact("X", &s.visualCoordsX, 0.0f, 100.0f, 1.0f, "px");
    CustomSliderCompact("Y", &s.visualCoordsY, 0.0f, 100.0f, 1.0f, "px");
    CustomSubToggle("vc_bg", T("Background"), &s.visualCoordsBackground);
  } else if (id == "visualwatermark") {
    // VISUAL (spec JAR visual.Watermark)
    { const char* st[] = { "Rise 6.9.5", "Rise Classic", "Simple" };
      CustomSegmentedControl("vw_style", T("Estilo"), &s.visualWmStyle, st, 3); }
    { const char* co[] = { "Rise Cyan", "Rise Purple", "Astolfo", "Rainbow", "Chroma" };
      CustomSegmentedControl("vw_color", T("Color"), &s.visualWmColor, co, 5); }
    CustomSubToggle("vw_fps", T("Show FPS"), &s.visualWmShowFps);
    CustomSubToggle("vw_bps", T("Show BPS"), &s.visualWmShowBps);
    CustomSliderCompact("X", &s.visualWmX, 0.0f, 100.0f, 0.5f, "px");
    CustomSliderCompact("Y", &s.visualWmY, 0.0f, 100.0f, 0.5f, "px");
    CustomSliderCompact(T("Escala"), &s.visualWmScale, 0.5f, 2.0f, 0.05f, "x");
  } else if (id == "fullbright") {
    // VISUAL (spec JAR visual.FullBright): Gamma (gammaSetting) o Potion (NV).
    { const char* m[] = { "Gamma", "Potion" };
      CustomSegmentedControl("fb_mode", T("Modo"), &s.visualBrightMode, m, 2); }
    CustomSliderCompact("Level", &s.visualBrightLevel, 1.0f, 50.0f, 0.5f, "");
    CustomSubToggle("fb_pot", T("Potion Visible"), &s.visualBrightPotionVisible);
  } else if (id == "visualhurtcam") {
    // VISUAL (spec JAR visual.HurtCam)
    CustomSubToggle("vhc_death", T("No Death Cam"), &s.visualHurtCamNoDeathCam);
  } else if (id == "visualambience") {
    // VISUAL (spec JAR visual.Ambience)
    CustomSliderCompact(T("Hora"), &s.visualAmbienceTime, 0.0f, 24000.0f, 250.0f, "");
    { const char* w[] = { T("Claro"), T("Lluvia"), T("Tormenta") };
      CustomSegmentedControl("va_w", T("Clima"), &s.visualAmbienceWeather, w, 3); }
  } else if (id == "visualfov") {
    // VISUAL (spec JAR visual.CustomFOV)
    CustomSliderCompact("FOV", &s.visualFov, 30.0f, 130.0f, 1.0f, "deg");
    CustomSubToggle("vfov_dyn", T("Dynamic sprint FOV"), &s.visualFovDynamic);
    CustomSliderCompact(T("Sprint boost"), &s.visualFovSprintBoost, 0.0f, 30.0f, 1.0f, "deg");
  } else if (id == "visualzoom") {
    // VISUAL (spec JAR visual.Zoom)
    CustomSliderCompact(T("Start FOV"), &s.visualZoomStartFov, 30.0f, 110.0f, 1.0f, "deg");
    CustomSliderCompact(T("Min FOV"), &s.visualZoomMinFov, 10.0f, 60.0f, 1.0f, "deg");
    CustomSliderCompact(T("Scroll step"), &s.visualZoomStep, 1.0f, 15.0f, 1.0f, "");
  } else if (id == "players") {
    // PLAYERS (antes ESP): 3 modos independientes y combinables.
    CustomSectionDivider("pl_s0", "General", true);
    CustomSliderCompact("Opacity", &s.playersOpacity, 0.0f, 100.0f, 1.0f, "%");
    CustomSliderCompact("Range", &s.playersRange, 8.0f, 128.0f, 2.0f, "m");
    CustomSectionDivider("pl_s1", "ESP");
    CustomSubToggle("pl_box", "Player ESP", &s.playersEspBox);
    CustomSubToggle("pl_hp", "Health bar", &s.playersEspHealth);
    if (s.playersEspHealth) {
      CustomSliderCompact("Health width", &s.playersEspHealthWidth, 3.0f, 10.0f, 0.5f, "px");
    }
    CustomSubToggle("pl_cn", "Corners", &s.playersEspCorners);
    CustomSubToggle("pl_c3", "Corners 3D", &s.playersEspCorners3D);
    if (s.playersEspCorners || s.playersEspCorners3D) {
      CustomSliderCompact("Corners width", &s.playersEspCornersWidth, 1.0f, 5.0f, 0.5f, "px");
    }
    CustomSubToggle("pl_rg", "Ring", &s.playersEspRing);
    CustomSubToggle("pl_hb", "Hitbox", &s.playersEspHitbox);
    CustomSubToggle("pl_h3", "Hitbox 3D", &s.playersEspHitbox3D);
    CustomSubToggle("pl_iv", "Show invisibles", &s.playersEspInvis);
    CustomSectionDivider("pl_s2", "Chams");
    CustomSubToggle("pl_ch", "Chams", &s.playersChamsEnabled);
    { const char* cm[] = { "Solid", "Glow", "Clouds", "Aurora" };
      CustomSegmentedControl("pl_chm", "Mode", &s.playersChamsMode, cm, 4); }
    CustomSectionDivider("pl_s3", "Soul Particles");
    CustomSubToggle("pl_so", "Soul Particles (soon)", &s.playersSoulEnabled);
  } else if (id == "autoeat") {
    CustomSliderCompact(T("Umbral de salud"), &s.autoEatThreshold, 1.0f, 20.0f, 1.0f, "hp");
  } else {
    if (m.hasSlider && m.pSliderVal) {
      CustomSliderCompact(m.sliderLabel, m.pSliderVal, m.sliderMin, m.sliderMax, m.sliderStep, m.sliderUnit);
    }
}
}

static std::string HumanizeOptionKey(const std::string& key) {
  std::string out;
  bool upper = true;
  for (char c : key) {
    if (c == '_' || c == '.') { out.push_back(' '); upper = true; continue; }
    out.push_back(upper ? (char)toupper((unsigned char)c) : c);
    upper = false;
  }
  return out;
}

// Seccion visual de una opcion de Slinky. No pretende reproducir el orden
// exacto del GUI original: agrupa por intencion para que TODO modulo tenga al
// menos una cabecera y los bloques largos se lean por familias.
static std::string SlinkyOptionSection(const std::string& key, bool isColor) {
  if (isColor || key.find("color") != std::string::npos ||
      key.find("colour") != std::string::npos) return "Colors";
  auto starts = [&](const char* p) { return key.rfind(p, 0) == 0; };
  auto has = [&](const char* p) { return key.find(p) != std::string::npos; };
  if (starts("require_") || starts("allow_") || starts("while_") ||
      starts("stop_") || starts("only_") || starts("ignore_") ||
      starts("filter_") || starts("target_") || starts("hide_") ||
      starts("disable_") || starts("no_") || starts("on_")) return "Conditions";
  if (has("delay") || has("duration") || has("interval") || has("cooldown") ||
      has("ticks") || has("tick") || has("time") || has("rate") ||
      has("cps") || has("period")) return "Timing";
  if (has("chance") || has("random") || has("jitter")) return "Randomization";
  if (has("range") || has("distance") || has("reach") || has("radius")) return "Range";
  if (has("speed") || has("motion") || has("multiplier") || has("factor") ||
      has("scale") || has("strength") || has("expand")) return "Movement";
  if (starts("mode") || has("style") || has("pattern")) return "Mode";
  return "General";
}

// Slinky hides options depending on module state (mode switches, enabling a
// sub-feature). Mirror those rules so the visible option set matches the real
// client instead of always showing every registered setting.
static bool SlinkyCombatOptionVisible(const std::string& m, const std::string& key) {
  if (m == "aimassist") {
    const int mode = SlinkyCombat::GetChoice("aimassist", "mode");
    const int tmode = SlinkyCombat::GetChoice("aimassist", "mode_target");
    if (key == "lock_on_vertical") return mode == 2;
    if (key == "silent_move_correct" || key == "silent_ignore_manual_aim") return mode == 3;
    if (key == "require_sprint") return mode != 3;
    if (key == "allow_exceed_fov") return tmode == 0;
    if (key == "sort_by") return tmode == 1;
  } else if (m == "autoblock") {
    if (key == "fake_block_animation_require_target")
      return SlinkyCombat::GetBool("autoblock", "fake_block_animation");
  } else if (m == "autoclicker") {
    if (key == "inventory_randomize")
      return SlinkyCombat::GetBool("autoclicker", "allow_inventory");
  } else if (m == "criticals") {
    const bool packet = SlinkyCombat::GetChoice("criticals", "mode") == 0;
    if (key == "max_delay") return packet;
    if (key == "timer_speed" || key == "boost") return !packet;
  } else if (m == "hitselect") {
    const int mode = SlinkyCombat::GetChoice("hitselect", "mode");
    if (key == "wait_for_damage_dur" || key == "trades_delay") return mode == 0;
    if (key == "crits_allow_reduce" || key == "require_damage") return mode == 1;
  } else if (m == "timerrange") {
    const int mode = SlinkyCombat::GetChoice("timerrange", "mode");
    if (key == "duration") return mode == 0;
    if (key == "duration_legit") return mode == 1;
    if (key == "block_while_frozen") return mode == 0;
  } else if (m == "velocity") {
    const int mode = SlinkyCombat::GetChoice("velocity", "mode");
    if (key == "reduce_chance" || key == "fov" || key == "reduce_amount" || key == "reduce_delay") return mode == 0;
    if (key == "jump_chance") return mode == 1;
    if (key == "reduce_multiple_per_tick") return mode == 2;
    if (key == "ignore_vertical" || key == "ignore_chance") return mode == 3;
    if (key == "require_target" || key == "require_mouse") return mode != 2;
    if (key == "require_sprinting_jump") return mode == 1;
  } else if (m == "backtrack") {
    if (key == "indicator_line_width" || key == "indicator_color" ||
        key == "indicator_filled" || key == "indicator_rotate")
      return SlinkyCombat::GetBool("backtrack", "render_remote_pos");
  } else if (m == "lagrange") {
    if (key == "indicator_line_width" || key == "indicator_color" ||
        key == "indicator_filled")
      return SlinkyCombat::GetBool("lagrange", "render_remote_pos");
  } else if (m == "knockbackdisplace") {
    if (key == "use_last_strafe") {
      const int dir = SlinkyCombat::GetChoice("knockbackdisplace", "direction");
      return dir == 3 || dir == 4;
    }
  }
  return true;
}

static bool IsSlinkyCombatModule(const std::string& id) {
  int count = 0;
  const SlinkyCombat::ModuleDef* mods = SlinkyCombat::Modules(count);
  for (int i = 0; i < count; ++i) {
    if (id == mods[i].id) return true;
  }
  return false;
}

static void RenderSlinkyCombatSettings(const std::string& id, Settings& s) {
  int optionCount = 0;
  const SlinkyCombat::OptionDef* opts =
      SlinkyCombat::OptionsFor(id.c_str(), optionCount);
  if (!opts || optionCount <= 0) {
    char divId[160];
    snprintf(divId, sizeof(divId), "skdiv_%s_general", id.c_str());
    CustomSectionDivider(divId, T("General"), true);
    return;
  }

  bool changed = false;
  std::string lastSection;
  for (int i = 0; i < optionCount; ++i) {
    const SlinkyCombat::OptionDef& o = opts[i];
    const std::string key = o.key ? o.key : "";
    std::string base = key;
    const size_t dot = base.rfind('.');
    const bool isRangePart = dot != std::string::npos &&
        (base.substr(dot + 1) == "min" || base.substr(dot + 1) == "max");
    if (isRangePart) base = base.substr(0, dot);
    if (!SlinkyCombatOptionVisible(id, base)) continue;

    std::string label = isRangePart
        ? HumanizeOptionKey(base) + (key.size() >= 3 && key.substr(key.size() - 3) == "min" ? " Min" : " Max")
        : std::string(o.label ? o.label : key);
    if (label.find('_') != std::string::npos) label = HumanizeOptionKey(label);

    char widgetId[160];
    snprintf(widgetId, sizeof(widgetId), "sk_%s_%s", id.c_str(), key.c_str());

    const std::string section = isRangePart
        ? HumanizeOptionKey(base)
        : SlinkyOptionSection(key, o.type == SlinkyCombat::OptType::Color);
    if (section != lastSection) {
      char divId[192];
      snprintf(divId, sizeof(divId), "skdiv_%s_%s", id.c_str(), isRangePart ? base.c_str() : key.c_str());
      CustomSectionDivider(divId, section.c_str(), lastSection.empty());
      lastSection = section;
    }

    if (o.type == SlinkyCombat::OptType::Bool) {
      bool value = SlinkyCombat::GetBool(o);
      if (CustomSubToggle(widgetId, label.c_str(), &value)) {
        SlinkyCombat::Set(o, value ? 1.0f : 0.0f);
        changed = true;
      }
    } else if (o.type == SlinkyCombat::OptType::Choice) {
      int value = SlinkyCombat::GetChoice(o);
      int itemCount = 0;
      const char* const* items = SlinkyCombat::Choices(o, itemCount);
      if (items && itemCount > 0 &&
          CustomSegmentedControl(widgetId, label.c_str(), &value, items, itemCount)) {
        SlinkyCombat::Set(o, (float)value);
        changed = true;
      }
    } else if (o.type == SlinkyCombat::OptType::Color) {
      float col[3];
      SlinkyCombat::GetColor(o, col);
      if (CustomColorDropdown(widgetId, label.c_str(), col)) {
        SlinkyCombat::SetColor(o, col);
        changed = true;
      }
    } else {
      float value = SlinkyCombat::Get(o);
      const char* unit = nullptr;
      if (o.maxV <= 1.0f && o.minV >= 0.0f) unit = "";
      if (CustomSliderCompact(label.c_str(), &value, o.minV, o.maxV, o.step, unit)) {
        SlinkyCombat::Set(o, value);
        changed = true;
      }
    }
  }
  if (changed) s.slinkyCombatCfg = SlinkyCombat::Serialize();
}

static bool SlinkyMovementOptionVisible(const std::string& m, const std::string& key) {
  if (m == "invwalk") {
    const int mode = SlinkyMovement::GetChoice("invwalk", "mode");
    if (key == "stop_on_click" || key == "stop_non_inv") return mode != 0;
    if (key == "stop_duration")
      return mode != 0 && SlinkyMovement::GetChoice("invwalk", "stop_on_click") != 2;
  }
  return true;
}

static bool IsSlinkyMovementModule(const std::string& id) {
  return SlinkyMovement::FindModule(id.c_str()) != nullptr;
}

static void RenderSlinkyMovementSettings(const std::string& id, Settings& s) {
  int optionCount = 0;
  const SlinkyMovement::OptionDef* opts =
      SlinkyMovement::OptionsFor(id.c_str(), optionCount);
  if (!opts || optionCount <= 0) {
    char divId[160];
    snprintf(divId, sizeof(divId), "skmdiv_%s_general", id.c_str());
    CustomSectionDivider(divId, T("General"), true);
    return;
  }

  bool changed = false;
  std::string lastSection;
  for (int i = 0; i < optionCount; ++i) {
    const SlinkyMovement::OptionDef& o = opts[i];
    const std::string key = o.key ? o.key : "";
    if (!SlinkyMovementOptionVisible(id, key)) continue;
    std::string label = o.label ? o.label : HumanizeOptionKey(key);
    if (label.find('_') != std::string::npos) label = HumanizeOptionKey(label);

    char widgetId[160];
    snprintf(widgetId, sizeof(widgetId), "skm_%s_%s", id.c_str(), key.c_str());

    const std::string section = SlinkyOptionSection(key, false);
    if (section != lastSection) {
      char divId[192];
      snprintf(divId, sizeof(divId), "skmdiv_%s_%s", id.c_str(), key.c_str());
      CustomSectionDivider(divId, section.c_str(), lastSection.empty());
      lastSection = section;
    }

    if (o.type == SlinkyMovement::OptType::Bool) {
      bool value = SlinkyMovement::GetBool(o);
      if (CustomSubToggle(widgetId, label.c_str(), &value)) {
        SlinkyMovement::Set(o, value ? 1.0f : 0.0f);
        changed = true;
      }
    } else if (o.type == SlinkyMovement::OptType::Choice) {
      int value = SlinkyMovement::GetChoice(o);
      int itemCount = 0;
      const char* const* items = SlinkyMovement::Choices(o, itemCount);
      if (items && itemCount > 0 &&
          CustomSegmentedControl(widgetId, label.c_str(), &value, items, itemCount)) {
        SlinkyMovement::Set(o, (float)value);
        changed = true;
      }
    } else {
      float value = SlinkyMovement::Get(o);
      const char* unit = (o.minV >= 0.0f && o.maxV <= 1.0f) ? "" : nullptr;
      if (CustomSliderCompact(label.c_str(), &value, o.minV, o.maxV, o.step, unit)) {
        SlinkyMovement::Set(o, value);
        changed = true;
      }
    }
  }
  if (changed) s.slinkyMovementCfg = SlinkyMovement::Serialize();
}

static bool SlinkyPlayerOptionVisible(const std::string& m, const std::string& key) {
  if (m == "invmanager") {
    if (key == "sort_hotbar_fallback" || (key.size() == 1 && key[0] >= '1' && key[0] <= '9'))
      return SlinkyPlayer::GetBool("invmanager", "sort_hotbar");
  } else if (m == "refill") {
    if (key == "refill_potion_non_health")
      return SlinkyPlayer::GetBool("refill", "refill_potion");
  }
  return true;
}

static bool IsSlinkyPlayerModule(const std::string& id) {
  return SlinkyPlayer::FindModule(id.c_str()) != nullptr;
}

static void RenderSlinkyPlayerSettings(const std::string& id, Settings& s) {
  int optionCount = 0;
  const SlinkyPlayer::OptionDef* opts =
      SlinkyPlayer::OptionsFor(id.c_str(), optionCount);
  if (!opts || optionCount <= 0) {
    char divId[160];
    snprintf(divId, sizeof(divId), "skpdiv_%s_general", id.c_str());
    CustomSectionDivider(divId, T("General"), true);
    return;
  }

  bool changed = false;
  std::string lastSection;
  for (int i = 0; i < optionCount; ++i) {
    const SlinkyPlayer::OptionDef& o = opts[i];
    const std::string key = o.key ? o.key : "";
    if (!SlinkyPlayerOptionVisible(id, key)) continue;
    std::string label = o.label ? o.label : HumanizeOptionKey(key);
    if (label.find('_') != std::string::npos) label = HumanizeOptionKey(label);

    char widgetId[160];
    snprintf(widgetId, sizeof(widgetId), "skp_%s_%s", id.c_str(), key.c_str());

    const std::string section = SlinkyOptionSection(key, false);
    if (section != lastSection) {
      char divId[192];
      snprintf(divId, sizeof(divId), "skpdiv_%s_%s", id.c_str(), key.c_str());
      CustomSectionDivider(divId, section.c_str(), lastSection.empty());
      lastSection = section;
    }

    if (o.type == SlinkyPlayer::OptType::Bool) {
      bool value = SlinkyPlayer::GetBool(o);
      if (CustomSubToggle(widgetId, label.c_str(), &value)) {
        SlinkyPlayer::Set(o, value ? 1.0f : 0.0f);
        changed = true;
      }
    } else if (o.type == SlinkyPlayer::OptType::Choice) {
      int value = SlinkyPlayer::GetChoice(o);
      int itemCount = 0;
      const char* const* items = SlinkyPlayer::Choices(o, itemCount);
      if (items && itemCount > 0 &&
          CustomSegmentedControl(widgetId, label.c_str(), &value, items, itemCount)) {
        SlinkyPlayer::Set(o, (float)value);
        changed = true;
      }
    } else {
      float value = SlinkyPlayer::Get(o);
      const char* unit = (o.minV >= 0.0f && o.maxV <= 1.0f) ? "" : nullptr;
      if (CustomSliderCompact(label.c_str(), &value, o.minV, o.maxV, o.step, unit)) {
        SlinkyPlayer::Set(o, value);
        changed = true;
      }
    }
  }
  if (changed) s.slinkyPlayerCfg = SlinkyPlayer::Serialize();
}

static bool SlinkyVisualOptionVisible(const std::string& m, const std::string& key) {
  if (m == "player_esp") {
    const int cmode = SlinkyVisual::GetChoice("player_esp", "color_mode");
    if (key == "color_enemies") return cmode == 1;
    if (key == "color_friendlies")
      return cmode == 1 && !SlinkyVisual::GetBool("player_esp", "hide_friendlies");
    if (key == "color_target")
      return SlinkyVisual::GetBool("player_esp", "override_target_color");
    if (key == "filled" || key == "hurt_effect")
      return SlinkyVisual::GetBool("player_esp", "show_2d_box");
  } else if (m == "name_tags") {
    if (key == "health_fmt") return SlinkyVisual::GetBool("name_tags", "show_health");
    if (key == "show_enchants") return SlinkyVisual::GetBool("name_tags", "show_equipment");
  } else if (m == "block_esp") {
    if (key == "block_render_limit")
      return SlinkyVisual::GetBool("block_esp", "should_limit_block_render");
  } else if (m == "trajectories") {
    if (key == "render_uncharged_bow")
      return SlinkyVisual::GetBool("trajectories", "render_bow");
  }
  return true;
}

static bool IsSlinkyVisualModule(const std::string& id) {
  return SlinkyVisual::FindModule(id.c_str()) != nullptr;
}

static void RenderSlinkyVisualSettings(const std::string& id, Settings& s) {
  int optionCount = 0;
  const SlinkyVisual::OptionDef* opts =
      SlinkyVisual::OptionsFor(id.c_str(), optionCount);
  if (!opts || optionCount <= 0) {
    char divId[160];
    snprintf(divId, sizeof(divId), "skvdiv_%s_general", id.c_str());
    CustomSectionDivider(divId, T("General"), true);
    return;
  }

  bool changed = false;
  std::string lastSection;
  for (int i = 0; i < optionCount; ++i) {
    const SlinkyVisual::OptionDef& o = opts[i];
    const std::string key = o.key ? o.key : "";
    if (!SlinkyVisualOptionVisible(id, key)) continue;
    std::string label = o.label ? o.label : HumanizeOptionKey(key);
    if (label.find('_') != std::string::npos) label = HumanizeOptionKey(label);

    char widgetId[160];
    snprintf(widgetId, sizeof(widgetId), "skv_%s_%s", id.c_str(), key.c_str());

    const std::string section = SlinkyOptionSection(key, o.type == SlinkyVisual::OptType::Color);
    if (section != lastSection) {
      char divId[192];
      snprintf(divId, sizeof(divId), "skvdiv_%s_%s", id.c_str(), key.c_str());
      CustomSectionDivider(divId, section.c_str(), lastSection.empty());
      lastSection = section;
    }

    if (o.type == SlinkyVisual::OptType::Bool) {
      bool value = SlinkyVisual::GetBool(o);
      if (CustomSubToggle(widgetId, label.c_str(), &value)) {
        SlinkyVisual::Set(o, value ? 1.0f : 0.0f);
        changed = true;
      }
    } else if (o.type == SlinkyVisual::OptType::Choice) {
      int value = SlinkyVisual::GetChoice(o);
      int itemCount = 0;
      const char* const* items = SlinkyVisual::Choices(o, itemCount);
      if (items && itemCount > 0 &&
          CustomSegmentedControl(widgetId, label.c_str(), &value, items, itemCount)) {
        SlinkyVisual::Set(o, (float)value);
        changed = true;
      }
    } else if (o.type == SlinkyVisual::OptType::Color) {
      float col[3];
      SlinkyVisual::GetColor(o, col);
      if (CustomColorDropdown(widgetId, label.c_str(), col)) {
        SlinkyVisual::SetColor(o, col);
        changed = true;
      }
    } else {
      float value = SlinkyVisual::Get(o);
      const char* unit = (o.minV >= 0.0f && o.maxV <= 1.0f) ? "" : nullptr;
      if (CustomSliderCompact(label.c_str(), &value, o.minV, o.maxV, o.step, unit)) {
        SlinkyVisual::Set(o, value);
        changed = true;
      }
    }
  }
  if (changed) s.slinkyVisualCfg = SlinkyVisual::Serialize();
}

static bool IsSlinkyWorldModule(const std::string& id) {
  return SlinkyWorld::FindModule(id.c_str()) != nullptr;
}

static void RenderSlinkyWorldSettings(const std::string& id, Settings& s) {
  int optionCount = 0;
  const SlinkyWorld::OptionDef* opts =
      SlinkyWorld::OptionsFor(id.c_str(), optionCount);
  if (!opts || optionCount <= 0) {
    char divId[160];
    snprintf(divId, sizeof(divId), "skwdiv_%s_general", id.c_str());
    CustomSectionDivider(divId, T("General"), true);
    return;
  }

  bool changed = false;
  std::string lastSection;
  for (int i = 0; i < optionCount; ++i) {
    const SlinkyWorld::OptionDef& o = opts[i];
    const std::string key = o.key ? o.key : "";
    std::string label = o.label ? o.label : HumanizeOptionKey(key);
    if (label.find('_') != std::string::npos) label = HumanizeOptionKey(label);

    char widgetId[160];
    snprintf(widgetId, sizeof(widgetId), "skw_%s_%s", id.c_str(), key.c_str());

    const std::string section = SlinkyOptionSection(key, false);
    if (section != lastSection) {
      char divId[192];
      snprintf(divId, sizeof(divId), "skwdiv_%s_%s", id.c_str(), key.c_str());
      CustomSectionDivider(divId, section.c_str(), lastSection.empty());
      lastSection = section;
    }

    if (o.type == SlinkyWorld::OptType::Bool) {
      bool value = SlinkyWorld::GetBool(o);
      if (CustomSubToggle(widgetId, label.c_str(), &value)) {
        SlinkyWorld::Set(o, value ? 1.0f : 0.0f);
        changed = true;
      }
    } else if (o.type == SlinkyWorld::OptType::Choice) {
      int value = SlinkyWorld::GetChoice(o);
      int itemCount = 0;
      const char* const* items = SlinkyWorld::Choices(o, itemCount);
      if (items && itemCount > 0 &&
          CustomSegmentedControl(widgetId, label.c_str(), &value, items, itemCount)) {
        SlinkyWorld::Set(o, (float)value);
        changed = true;
      }
    } else {
      float value = SlinkyWorld::Get(o);
      const char* unit = (o.minV >= 0.0f && o.maxV <= 1.0f) ? "" : nullptr;
      if (CustomSliderCompact(label.c_str(), &value, o.minV, o.maxV, o.step, unit)) {
        SlinkyWorld::Set(o, value);
        changed = true;
      }
    }
  }
  if (changed) s.slinkyWorldCfg = SlinkyWorld::Serialize();
}

static void RenderModuleSubconfig(const ModuleInfo& m, Settings& s, int modIdx) {
  float startY = ImGui::GetCursorScreenPos().y;

  // IDs unicos por modulo: dos subconfigs abiertas a la vez pueden compartir
  // etiquetas de widget ("FOV", T("Velocidad")...) sin colisionar.
  ImGui::PushID(modIdx);

  // Keybind directa inline al inicio de la subconfiguración del módulo
  if (m.pKey) {
    CustomSubKeybind(m.id.c_str(), m.id.c_str(), m.pKey, modIdx);
  }

  // Mostrar/ocultar este modulo en el arraylist del HUD. El estado vive en
  // Settings::alHiddenModules (lista de ids ocultos): por defecto TODOS los
  // modulos aparecen, y aqui se decide caso por caso. Con el modulo apagado no
  // se dibuja igualmente, pero la preferencia se conserva para cuando se
  // vuelva a activar.
  {
    bool alShow = !ModList::IsHiddenInArrayList(s, m.id.c_str());
    char alId[64];
    snprintf(alId, sizeof(alId), "al_show_%d", modIdx);
    if (CustomEyeButton(alId, T("Mostrar en el ArrayList"), &alShow)) {
      ModList::SetHiddenInArrayList(s, m.id.c_str(), !alShow);
    }
  }

  const std::string& id = m.id;
  if (IsSlinkyCombatModule(id)) {
    RenderSlinkyCombatSettings(id, s);
  } else if (IsSlinkyMovementModule(id)) {
    RenderSlinkyMovementSettings(id, s);
  } else if (IsSlinkyPlayerModule(id)) {
    RenderSlinkyPlayerSettings(id, s);
  } else if (IsSlinkyVisualModule(id)) {
    RenderSlinkyVisualSettings(id, s);
  } else if (IsSlinkyWorldModule(id)) {
    RenderSlinkyWorldSettings(id, s);
  } else if (id == "leftclicker") {
    // --- AutoClicker del JAR: Clicking Rate / Hit Select / Safety / Style ---
    // Cuatro secciones con rotulo porque son 20 controles seguidos: cadencia,
    // hit select, filtros de seguridad y los extras de bajo uso.
    CustomSectionDivider("lc_s1", T("Ajustes de clic"), true);
    CustomDualSlider("lc_cps", T("CPS (Mín - Máx)"), &s.minCps, &s.maxCps, 1.0f, 60.0f, 1.0f, "cps");
    CustomSubToggle("lc_adapt", T("CPS adaptativo"), &s.leftClickerAdaptive);
    { float lcJit = (float)s.jitter;
      if (CustomSliderCompact(T("Jitter de mira"), &lcJit, 0.0f, 5.0f, 1.0f, ""))
        s.jitter = (int)lcJit; }
    { const char* styles[] = { "Raven", "Butterfly", "SKid", "Drag" };
      CustomSegmentedControl("lc_style", T("Estilo de clic"), &s.leftClickerStyle, styles, 4); }
    { const char* ev[] = { "Tick", T("Render") };
      CustomSegmentedControl("lc_ev", T("Evento de clic"), &s.leftClickerClickEvent, ev, 2); }
    CustomSectionDivider("lc_s2", T("Hit select"));
    CustomSubToggle("lc_hs", "Hit Select", &s.leftClickerHitSelect);
    CustomSliderCompact("HitSelect HurtTick", &s.leftClickerHurtTick, 1.0f, 10.0f, 1.0f, "t");
    CustomSliderCompact("Damage Cancel", &s.leftClickerDamageCancel, 0.0f, 100.0f, 5.0f, "%");
    CustomSubToggle("lc_wait", T("Esperar primer golpe"), &s.leftClickerWaitFirst);
    CustomSliderCompact(T("Retraso primer golpe"), &s.leftClickerFirstDelay, 50.0f, 2000.0f, 50.0f, "ms");
    CustomSubToggle("lc_later", T("Golpear tarde en trades"), &s.leftClickerHitLater);
    CustomSliderCompact(T("Retraso golpe tardío"), &s.leftClickerHitLaterDelay, 20.0f, 500.0f, 10.0f, "ms");
    CustomSectionDivider("lc_s3", T("Seguridad"));
    CustomSubToggle("lc_rise", T("No clickear subiendo"), &s.leftClickerNoRising);
    CustomSubToggle("lc_noblk", T("No click bloqueando"), &s.leftClickerNoBlocking);
    CustomSubToggle("lc_swing", "Swing siempre", &s.leftClickerAlwaysSwing);
    CustomSubToggle("lc_weap", T("Sólo con armas"), &s.leftClickerOnlyWeapons);
    CustomSubToggle("lc_mine", T("No interrumpir minería"), &s.breakBlocks);
    CustomSubToggle("lc_fill", T("Rellenar inventario"), &s.leftClickerInventoryFill);
    CustomSectionDivider("lc_s4", T("Avanzado"));
    CustomSubToggle("lc_delay", T("Quitar delay de clic"), &s.leftClickerResetDelay);
    CustomSubToggle("lc_dbg", T("Diagnóstico (HUD)"), &s.leftClickerDebug);
  } else if (id == "autoclickerv2") {
    // --- AutoClickerV2 (Spec Vape V4.21) ---
    CustomSectionDivider("ac2_s1", "Clicking Rate", true);
    CustomDualSlider("ac2_cps", "CPS (Min - Max)", &s.autoClickerV2MinCPS, &s.autoClickerV2MaxCPS, 1.0f, 20.0f, 0.5f, "cps");
    { const char* rmodes[] = { "Normal", "Extra", "Extra+" };
      CustomSegmentedControl("ac2_rnd", "Randomization", &s.autoClickerV2Randomization, rmodes, 3); }
    CustomSubToggle("ac2_hold", "Hold to Click", &s.autoClickerV2HoldToClick);
    CustomSliderCompact(T("Jitter"), &s.autoClickerV2Jitter, 0.0f, 5.0f, 0.1f, "");
    CustomSectionDivider("ac2_s2", "Filters & Timing");
    CustomSubToggle("ac2_trig", "Trigger mode (Only Hovering)", &s.autoClickerV2TriggerMode);
    CustomSubToggle("ac2_hs", "Hit select (Combo Engine)", &s.autoClickerV2HitSelect);
    CustomSubToggle("ac2_limit", "Limit Items (Weapon Only)", &s.autoClickerV2LimitItems);
    CustomSubToggle("ac2_inv", "Inventory fill (Shift)", &s.autoClickerV2InventoryFill);
    CustomSectionDivider("ac2_s3", "Block Breaking");
    CustomSubToggle("ac2_brk", "Break blocks", &s.autoClickerV2BreakBlocks);
    CustomSliderCompact("Break blocks delay", &s.autoClickerV2BreakBlocksDelay, 50.0f, 500.0f, 10.0f, "ms");
    CustomSubToggle("ac2_wl", "Break blocks whitelist (Tools)", &s.autoClickerV2BreakBlocksWhitelist);
  } else if (id == "triggerbot") {
    // --- Triggerbot (Vape 4.21) ---
    CustomSectionDivider("tb_s1", "Timing & Rates", true);
    CustomSliderCompact("CPS", &s.triggerbotCps, 1.0f, 20.0f, 0.5f, "cps");
    CustomSliderCompact("Mouse Over Delay", &s.triggerbotDelay, 0.0f, 200.0f, 5.0f, "ms");
    CustomSliderCompact("Extra Delay", &s.triggerbotExtraDelay, -20.0f, 20.0f, 1.0f, "t");
    // Early hit chance (Vape 4.21): % de los turnos que atacan 2-3 ticks antes
    // de que se abra la ventana de dano del rival.
    CustomSliderCompact("Early Hit Chance", &s.triggerbotEarlyHitChance, 0.0f, 100.0f, 5.0f, "%");
    CustomSectionDivider("tb_s2", "Filters & Conditions");
    CustomSubToggle("tb_air", "Air Crits (Jump Crits Only)", &s.triggerbotAirCrits);
    CustomSubToggle("tb_weap", "Limit to Weapons", &s.triggerbotWeaponsOnly);
    CustomSubToggle("tb_lmb", "Require Mouse Down", &s.triggerbotRequireMouseDown);
    CustomSubToggle("tb_shield", "Shield Check (Blocking)", &s.triggerbotShieldCheck);
    CustomSubToggle("tb_first", "Select First Hit (Wait to be hit)", &s.triggerbotSelectFirstHit);
    CustomSectionDivider("tb_s3", "Chance & Aim");
    CustomSliderCompact("Miss Chance", &s.triggerbotMissChance, 0.0f, 100.0f, 1.0f, "%");
  } else if (id == "velocity") {
    // Cinco secciones (empuje / filtros / retencion / explosiones / kite mode).
    CustomSectionDivider("vel_s1", T("Empuje"), true);
    CustomSliderCompact("Horizontal", &s.velocityH, 0.0f, 100.0f, 1.0f, "%");
    CustomSliderCompact("Vertical", &s.velocityV, 0.0f, 100.0f, 1.0f, "%");
    CustomSliderCompact("Probabilidad", &s.velocityChance, 0.0f, 100.0f, 1.0f, "%");
    CustomSliderCompact("Jump Chance", &s.velocityJumpChance, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact("Min KB", &s.velocityMinKb, 0.0f, 2.0f, 0.05f, "b/t");
    CustomSectionDivider("vel_s2", T("Filtros"));
    CustomSubToggle("vel_hurt", T("Sólo al recibir daño"), &s.velocityOnlyHurt);
    CustomSubToggle("vel_weap", T("Sólo armas"), &s.velocityWeaponsOnly);
    CustomSliderCompact("FOV direccional", &s.velocityFov, 10.0f, 360.0f, 5.0f, "°");
    CustomSubToggle("vel_tgt", T("Solo si te apuntan"), &s.velocityOnlyTargeted);
    CustomSubToggle("vel_water", "Water Check", &s.velocityWaterCheck);
    CustomSectionDivider("vel_s3", T("Retención"));
    CustomSliderCompact(T("Retraso KB"), &s.velocityDelayMs, 0.0f, 500.0f, 10.0f, "ms");
    CustomSubToggle("vel_air", T("Retraso solo en aire"), &s.velocityAirOnly);
    { const char* vmodes[] = { "Normal", "Grim Reduce", "Polar Jump" };
      CustomSegmentedControl("vel_mode", T("Modo"), &s.velocityMode, vmodes, 3); }
    { float vgT = (float)s.velocityGrimTicks;
      if (CustomSliderCompact("Ticks Grim Reduce", &vgT, 1.0f, 5.0f, 1.0f, "t"))
        s.velocityGrimTicks = (int)vgT; }
    { float vTicks = (float)s.velocityTicks;
      if (CustomSliderCompact("Multi-tick", &vTicks, 1.0f, 5.0f, 1.0f, "t"))
        s.velocityTicks = (int)vTicks; }
    CustomSectionDivider("vel_s4", T("Explosiones"));
    CustomSubToggle("vel_expl", T("Reducir explosiones"), &s.velocityExplosions);
    CustomSliderCompact(T("Explosión H"), &s.velocityExplosionH, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Explosión V"), &s.velocityExplosionV, 0.0f, 100.0f, 5.0f, "%");
    CustomSubToggle("vel_max", "Max power", &s.velocityMaxPower);
    CustomSectionDivider("vel_s5", "Kite Mode (Vape 4.21)");
    CustomSubToggle("vel_kite", "Kite Mode", &s.velocityKiteMode);
    if (s.velocityKiteMode) {
      CustomSliderCompact("Kite Horizontal", &s.velocityKiteH, 50.0f, 200.0f, 5.0f, "%");
      CustomSliderCompact("Kite Vertical", &s.velocityKiteV, 50.0f, 200.0f, 5.0f, "%");
      CustomSubToggle("vel_akite", "Always Kite", &s.velocityAlwaysKite);
    }
  } else if (id == "reach") {
    // Dos secciones: el alcance en si (con sus dos motores) y las condiciones
    // que lo activan. Extrapolación y Atravesar bloques suben a Alcance: son
    // parte del calculo, no condiciones de uso.
    CustomSectionDivider("rch_s1", T("Alcance"), true);
    CustomDualSlider("rch_val", T("Alcance (Mín - Máx)"), &s.reachMin, &s.reachMax, 3.0f, 3.6f, 0.05f, "m");
    CustomSubToggle("rch_extra", T("Extrapolación"), &s.reachExtrapolate);
    CustomSubToggle("rch_blocks", T("Atravesar bloques"), &s.reachHitThroughBlocks);
    CustomSliderCompact("Misplace", &s.reachMisplace, 0.0f, 0.25f, 0.05f, "m");
    if (s.reachMisplace > 0.0f)
      CustomSubToggle("rch_disadv", "Disadvantage", &s.reachDisadvantage);
    CustomSectionDivider("rch_s2", T("Condiciones"));
    CustomSubToggle("rch_weap", T("Sólo armas"), &s.reachWeaponOnly);
    CustomSubToggle("rch_move", T("Solo en movimiento"), &s.reachMovingOnly);
    CustomSubToggle("rch_spr", T("Solo en sprint"), &s.reachSprintOnly);
    CustomSubToggle("rch_trade", T("Solo en trade"), &s.reachTradeOnly);
    CustomSubToggle("rch_combo", "Combo Lock", &s.reachComboLock);
    { const char* cm[] = { "Normal", "Advanced" };
      CustomSegmentedControl("rch_cmode", "Chance Mode", &s.reachChanceMode, cm, 2); }
  } else if (id == "hitboxes") {
    // Dos secciones: la caja que se agranda y como se pinta.
    CustomSectionDivider("hb_s1", T("Caja"), true);
    CustomSliderCompact(T("Expansión"), &s.hitboxesExpand, 0.05f, 1.50f, 0.05f, "m");
    const char* modes[] = { T("Enemigos"), "Propia" };
    CustomSegmentedControl("hb_mode", T("Modo de caja"), &s.hitboxesMode, modes, 2);
    CustomSliderCompact("Horizontal", &s.hitboxesHorizontal, 0.0f, 1.0f, 0.05f, "m");
    CustomSliderCompact("Vertical", &s.hitboxesVertical, 0.0f, 1.0f, 0.05f, "m");
    CustomSubToggle("hb_mobs", T("Incluir criaturas"), &s.hitboxesIncludeMobs);
    CustomSectionDivider("hb_s2", T("Visual"));
    CustomSubToggle("hb_show", T("Mostrar caja"), &s.hitboxesShowBox);
    { const char* m[] = { "Verde", "Rojo", "Azul", "Amarillo", "Blanco" };
      CustomSegmentedControl("hb_col", T("Color caja"), &s.hitboxesBoxColor, m, 5); }
    CustomSubToggle("hb_fill", "Relleno", &s.hitboxesFilled);
  } else if (id == "aimassist") {
    // Cuatro secciones: que es objetivo valido, como se comporta la rotacion,
    // las curvas concretas del motor Tejas y la capa de humanizacion.
    CustomSectionDivider("aim_s1", T("Objetivo"), true);
    { const char* modes[] = { "Normal", T("Tejas"), "Rise Adaptive" };
      CustomSegmentedControl("aim_mode", T("Modo"), &s.aimAssistMode, modes, 3); }
    { const char* ev[] = { "Tick", T("Render") };
      CustomSegmentedControl("aim_ev", "Evento", &s.aimEventMode, ev, 2); }
    CustomSubToggle("aim_clk", "Click aim", &s.aimOnlyClicking);
    { const char* tm[] = { "Distance", "Yaw", "Health", "Armor", "Threat" };
      CustomSegmentedControl("aim_tmode", "Target Mode", &s.aimTargetMode, tm, 5); }
    CustomSubToggle("aim_lock", "Target lock (Require mouse down)", &s.aimLockOnClick);
    CustomSliderCompact("Max angle", &s.aimFov, 1.0f, 360.0f, 5.0f, "deg");
    CustomSliderCompact("Distance", &s.aimRange, 1.0f, 8.0f, 0.1f, "m");
    CustomSubToggle("aim_weap", "Weapon only", &s.aimWeaponsOnly);
    CustomSubToggle("aim_team", T("Ignorar equipo"), &s.aimIgnoreTeammates);
    CustomSubToggle("aim_ont", T("Apuntar sobre objetivo"), &s.aimWhileOnTarget);
    CustomSubToggle("aim_tb", T("A través de bloques"), &s.aimThroughBlock);
    CustomSubToggle("aim_strafe", "Strafe increase", &s.aimStrafeIncrease);
    CustomSectionDivider("aim_s2", T("Rotación"));
    CustomSubToggle("aim_gcd", "GCD patch", &s.aimGcdPatch);
    CustomSubToggle("aim_brk", T("Parar al picar"), &s.aimBreakStop);
    CustomSubToggle("aim_vert", "Aim vertically", &s.aimVertical);
    CustomSliderCompact("Vertical speed", &s.aimVertSpeed, 1.0f, 20.0f, 0.1f, "deg");
    CustomSliderCompact("Horizontal speed", &s.aimSpeed, 1.0f, 20.0f, 0.1f, "deg");
    CustomSubToggle("aim_blat", "Blatant (snap)", &s.aimBlatant);
    CustomSubToggle("aim_pitch", T("Aim pitch (Tejas)"), &s.aimPitch);
    CustomSectionDivider("aim_s3", T("Curvas (Tejas)"));
    CustomSliderCompact("Speed 1 yaw", &s.aimSpeed1Yaw, 5.0f, 100.0f, 1.0f, "");
    CustomSliderCompact("Speed 2 yaw", &s.aimSpeed2Yaw, 2.0f, 97.0f, 1.0f, "");
    CustomSliderCompact("Speed 1 pitch", &s.aimSpeed1Pitch, 5.0f, 100.0f, 1.0f, "");
    CustomSliderCompact("Speed 2 pitch", &s.aimSpeed2Pitch, 2.0f, 97.0f, 1.0f, "");
    CustomSliderCompact("Pitch offset", &s.aimPitchOffset, -2.0f, 2.0f, 0.05f, "");
    CustomSectionDivider("aim_s4", T("Humanización"));
    CustomSliderCompact("Vel. max", &s.aimHumanMaxSpeed, 5.0f, 180.0f, 5.0f, "deg/t");
    CustomSliderCompact(T("Ruido"), &s.aimHumanNoise, 0.0f, 5.0f, 0.1f, "deg");
    CustomSliderCompact("Reaccion", &s.aimHumanReactionMs, 0.0f, 500.0f, 10.0f, "ms");
  } else if (id == "killaura") {
    // Cuatro secciones: a quien apunta, como ataca, como gira y los ajustes de
    // compatibilidad con anticheat.
    CustomSectionDivider("ka_s1", T("Objetivo"), true);
    CustomSliderCompact(T("Rango"), &s.killAuraRange, 1.0f, 6.0f, 0.1f, "m");
    { const char* m[] = { T("Cercano"), "Aim", T("Vida") };
      CustomSegmentedControl("ka_tmode", T("Objetivo"), &s.killAuraTargetMode, m, 3); }
    CustomSubToggle("ka_players", T("Solo jugadores"), &s.killAuraOnlyPlayers);
    CustomSubToggle("ka_invis", T("Ignorar invisibles"), &s.killAuraIgnoreInvis);
    CustomSliderCompact("FOV", &s.killAuraFov, 10.0f, 360.0f, 5.0f, "°");
    CustomSectionDivider("ka_s2", T("Ataque"));
    CustomSliderCompact("CPS", &s.killAuraCps, 1.0f, 20.0f, 1.0f, "cps");
    CustomSubToggle("ka_rand", T("Aleatorizar CPS"), &s.killAuraRandomize);
    CustomSliderCompact(T("Prob. golpe"), &s.killAuraHitChance, 1.0f, 100.0f, 5.0f, "%");
    CustomSubToggle("ka_swing", T("Animar swing"), &s.killAuraSwing);
    CustomSubToggle("ka_sword", T("Solo espada"), &s.killAuraOnlySword);
    CustomSubToggle("ka_click", T("Requerir clic"), &s.killAuraRequireClick);
    CustomSectionDivider("ka_s3", T("Giro de mira"));
    { const char* m[] = { T("Suave"), T("Directa"), "No" };
      CustomSegmentedControl("ka_rot", T("Rotación"), &s.killAuraRotation, m, 3); }
    CustomSliderCompact(T("Vel. rotación"), &s.killAuraRotSpeed, 1.0f, 30.0f, 1.0f, "°");
    CustomSliderCompact(T("Ruido rotación"), &s.killAuraRotNoise, 0.0f, 2.0f, 0.05f, "°");
    CustomSliderCompact(T("Predicción"), &s.killAuraPrediction, 0.0f, 3.0f, 1.0f, "t");
    CustomSubToggle("ka_over", "Overshoot", &s.killAuraOvershoot);
    CustomSliderCompact("Prob. overshoot", &s.killAuraOverChance, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact("Escala overshoot", &s.killAuraOverScale, 0.0f, 0.6f, 0.01f, "");
    CustomSliderCompact(T("Overshoot máx."), &s.killAuraOverMax, 2.0f, 20.0f, 0.5f, "°");
    CustomSliderCompact(T("Precisión"), &s.killAuraAccuracy, 40.0f, 100.0f, 5.0f, "%");
    CustomSubToggle("ka_strafe", "Strict strafe", &s.killAuraStrictStrafe);
    { const char* kb[] = { T("Cercano"), T("Cabeza"), T("Pecho") };
      CustomSegmentedControl("ka_bone", T("Hueso objetivo"), &s.killAuraTargetBone, kb, 3); }
    CustomSectionDivider("ka_s4", T("Compatibilidad"));
    CustomSubToggle("ka_gcd", "GCD patch", &s.killAuraGcdPatch);
    CustomSubToggle("ka_valid", T("Validar servidor"), &s.killAuraServerValidate);
  } else if (id == "autoblock") {
    // Dos secciones: la tecnica de bloqueo (rango/tiempo/tecnica) y el
    // comportamiento (cuando responde). Solo subconfiguracion: la logica del
    // modulo no se toca.
    CustomSectionDivider("abl_s1", T("Bloqueo"), true);
    CustomSliderCompact(T("Rango de activación"), &s.autoBlockRange, 2.0f, 6.0f, 0.1f, "m");
    CustomSliderCompact(T("Tiempo de bloqueo"), &s.autoBlockTimeMs, 20.0f, 250.0f, 10.0f, "ms");
    const char* modes[] = { "Vanilla", "Swap", "Perfect" };
    CustomSegmentedControl("ab_mode", T("Técnica de bloqueo"), &s.autoBlockMode, modes, 3);
    CustomSectionDivider("abl_s2", T("Comportamiento"));
    { const char* actModes[] = { T("Rango"), T("Pulsado") };
      CustomSegmentedControl("ab_act", T("Activación"), &s.autoBlockActivate, actModes, 2); }
    CustomSubToggle("ab_jumps", T("Cancelar saltos"), &s.autoBlockCancelJumps);
    CustomSubToggle("ab_opt", T("Optimizar ataques"), &s.autoBlockOptimizeAttacks);
    { float abPause = (float)s.autoBlockPauseTicks;
      if (CustomSliderCompact(T("Pausa tras golpe"), &abPause, 0.0f, 20.0f, 1.0f, "t"))
        s.autoBlockPauseTicks = (int)abPause; }
  } else if (id == "keepsprint") {
    // MOVEMENT (JAR movement.KeepSprint): cartas "Sprint Engine",
    // "Direct Boost Parameters" y "Conditions & Safety".
    CustomSectionDivider("ks_s1", T("Sprint Engine"), true);
    { const char* modes[] = { "Grim (Packet)", "Legit (W-Tap)", "Smooth Adaptive", "Motion Boost" };
      CustomSegmentedControl("ks_mode", T("Modo"), &s.keepSprintMode, modes, 4); }
    CustomSliderCompact("Probabilidad", &s.keepSprintChance, 1.0f, 100.0f, 1.0f, "%");
    CustomSectionDivider("ks_s2", T("Direct Boost Parameters"));
    CustomSliderCompact(T("Momento retenido"), &s.keepSprintMomentum, 40.0f, 100.0f, 1.0f, "%");
    CustomSliderCompact(T("Frenado extra"), &s.keepSprintSlowPct, 0.0f, 60.0f, 1.0f, "%");
    CustomSectionDivider("ks_s3", T("Conditions & Safety"));
    CustomSubToggle("ks_gnd", T("Sólo en suelo"), &s.keepSprintGroundOnly);
    CustomSubToggle("ks_reach", T("Sólo golpes lejanos (>2.8m)"), &s.keepSprintOnlyReduceReach);
    CustomSubToggle("ks_sync", "Smart SprintSync", &s.keepSprintSmartSync);
    CustomSubToggle("ks_weap", T("Sólo armas"), &s.keepSprintWeaponsOnly);
  } else if (id == "antifireball") {
    // Spec JAR player.AntiFireball: rango+FOV / condiciones
    CustomSectionDivider("af_s1", T("Alcance y FOV"), true);
    CustomSliderCompact(T("Rango"), &s.antiFireballRange, 3.0f, 15.0f, 0.5f, "m");
    CustomSliderCompact("FOV", &s.antiFireballFov, 30.0f, 360.0f, 4.0f, "°");
    CustomSectionDivider("af_s2", T("Condiciones"));
    CustomSubToggle("af_fly", T("Pausar volando"), &s.antiFireballDisableFlying);
    CustomSubToggle("af_scf", T("Pausar puenteando"), &s.antiFireballDisableScaffold);
    CustomSubToggle("af_blk", T("Rotar con bloques"), &s.antiFireballRotateBlocks);
    CustomSubToggle("af_prj", T("Rotar con proyectiles"), &s.antiFireballRotateProjectiles);
    CustomSubToggle("af_sil", T("Swing silencioso"), &s.antiFireballSilentSwing);
  } else if (id == "backtrack") {
    // --- BackTrack del JAR (BackTrack.java): BackTrack Engine / Timing & Limits.
    // Seis ajustes EXACTOS del JAR: Mode (Normal/Legit/Blatant/Packet Blink),
    // Hit assist, Render Real Box, Trail ghosts, Max range (4..16, def 8) y
    // Ping Window (50..1000 ms paso 10, def 220). Los que el cliente tenia
    // antes (Cooldown, Duración, Probabilidad, Sólo armas, Desactivar con KB) NO
    // existen en el JAR: salen de la UI y su estado queda como legado.
    CustomSectionDivider("bt_s1", "BackTrack Engine", true);
    { const char* btMod[] = { "Normal", T("Legit"), "Blatant", "Packet Blink" };
      CustomSegmentedControl("bt_mode", "Mode", &s.backtrackTargetMode, btMod, 4); }
    CustomSubToggle("bt_hit", "Hit assist", &s.backtrackHitAssist);
    CustomSubToggle("bt_box", "Render Real Box", &s.backtrackRenderRealBox);
    CustomSubToggle("bt_trail", "Trail ghosts", &s.backtrackTrail);
    CustomSectionDivider("bt_s2", "Timing & Limits");
    CustomSliderCompact("Max range", &s.backtrackRange, 4.0f, 16.0f, 1.0f, "Blocks");
    CustomSliderCompact("Ping Window", &s.backtrackDelay, 50.0f, 1000.0f, 10.0f, "ms");
  } else if (id == "hitselect") {
    // --- HitSelect > motor del Vape 4.21 (WTapSprintResetMode) ---
    // Preference + Chance son los dos valores del modulo del JAR; el resto son
    // los gates que el original saca de `RotationUtil`, del raycast extendido y
    // del tracker de timing de ataques.
    CustomSectionDivider("hs_s0", "Hit engine (Vape WTap)", true);
    { const char* pref[] = { "KB reduction", "Critical hits" };
      CustomSegmentedControl("hs_pref", "Preference", &s.hitSelectPreference, pref, 2); }
    CustomSliderCompact("Chance", &s.hitSelectChance, 0.0f, 100.0f, 5.0f, "%");
    { float hsV = (float)s.hitSelectVelocityTicks;
      if (CustomSliderCompact("Ticks after knockback", &hsV, 0.0f, 20.0f, 1.0f, "t"))
        s.hitSelectVelocityTicks = (int)hsV; }
    CustomSubToggle("hs_win", "Only in vulnerable window", &s.hitSelectSmartWindow);
    CustomSubToggle("hs_tow", "Only moving toward target", &s.hitSelectMoveToward);
    // Tres secciones: que se cancela, cuando se espera y como se comporta el
    // clic mientras no toca atacar.
    CustomSectionDivider("hs_s1", T("Cancelación"));
    CustomSliderCompact(T("Cancelar por daño"), &s.hitSelectDamageCancel, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Cancelar fallos"), &s.hitSelectMissedCancel, 0.0f, 100.0f, 5.0f, "%");
    CustomSectionDivider("hs_s2", T("Espera"));
    CustomSubToggle("hs_wait", T("Esperar primer golpe"), &s.hitSelectWaitFirst);
    CustomSliderCompact(T("Retraso primer golpe"), &s.hitSelectFirstDelay, 100.0f, 3000.0f, 50.0f, "ms");
    CustomSubToggle("hs_later", T("Golpear tarde en trades"), &s.hitSelectHitLater);
    CustomSliderCompact(T("Retraso golpe tardío"), &s.hitSelectHitLaterDelay, 20.0f, 500.0f, 10.0f, "ms");
    CustomSectionDivider("hs_s3", T("Comportamiento"));
    CustomSubToggle("hs_rise", T("No clickear subiendo"), &s.hitSelectNoRising);
    CustomSubToggle("hs_block", T("No click bloqueando"), &s.hitSelectNoBlocking);
    CustomSubToggle("hs_swing", "Swing siempre", &s.hitSelectAlwaysSwing);
    CustomSubToggle("hs_max", T("Máxima potencia"), &s.hitSelectMaxPower);
  } else if (id == "piercing") {
    const char* modes[] = { "HurtTime", "Health" };
    CustomSegmentedControl("prc_mode", "Prioridad", &s.piercingMode, modes, 2);
    CustomSubToggle("prc_friends", T("Ignorar amigos"), &s.piercingIgnoreFriends);
    CustomSubToggle("prc_bots", T("Ignorar bots"), &s.piercingIgnoreBots);
    CustomSubToggle("prc_weap", T("Sólo armas"), &s.piercingWeaponsOnly);
  } else if (id == "ghosthand") {
    const char* reqs[] = { "Any", "Tools", "Blocks" };
    CustomSegmentedControl("gh_req", T("Requerir en mano"), &s.ghostHandRequire, reqs, 3);
    CustomSubToggle("gh_skip", T("Omitir entidad siempre"), &s.ghostHandAlwaysSkip);
  } else if (id == "displace") {
    CustomSliderCompact(T("Ángulo de desvío"), &s.displaceAngle, 10.0f, 60.0f, 1.0f, "°");
    const char* dirs[] = { T("Izquierda"), T("Derecha"), T("Dinámico") };
    CustomSegmentedControl("dsp_dir", T("Dirección"), &s.displaceDirection, dirs, 3);
    CustomSubToggle("dsp_weap", T("Sólo con armas"), &s.displaceWeaponsOnly);
  } else if (id == "attributeswap") {
    CustomSliderCompact(T("Cooldown entre swaps"), &s.attributeSwapCooldown, 50.0f, 500.0f, 25.0f, "ms");
    CustomSubToggle("as_weap", T("Sólo con armas"), &s.attributeSwapWeaponsOnly);
  } else if (id == "sprintreset") {
    // Tres secciones cortas: el metodo, los tiempos que aplica y las
    // condiciones que exige.
    CustomSectionDivider("sr_s1", T("Método"), true);
    const char* modes[] = { T("Legit"), "Blatant", "Packet", "S-Tap", "Sneak" };
    CustomSegmentedControl("sr_mode", T("Método de reset"), &s.sprintResetMode, modes, 5);
    CustomSliderCompact("Probabilidad", &s.sprintResetChance, 10.0f, 100.0f, 5.0f, "%");
    { float srC = (float)s.sprintResetCooldown;
      if (CustomSliderCompact("Cooldown", &srC, 1.0f, 20.0f, 1.0f, "t"))
        s.sprintResetCooldown = (int)srC; }
    CustomSectionDivider("sr_s2", T("Tiempos"));
    CustomSliderCompact(T("Retraso post-golpe"), &s.sprintResetDelay, 0.0f, 100.0f, 5.0f, "ms");
    CustomSliderCompact(T("Intervalo mínimo"), &s.sprintResetMinDelay, 100.0f, 2000.0f, 50.0f, "ms");
    CustomSectionDivider("sr_s3", T("Condiciones"));
    CustomSubToggle("sr_players", T("Solo jugadores"), &s.sprintResetPlayersOnly);
    CustomSubToggle("sr_hit", T("Requerir golpe"), &s.sprintResetRequireHit);
  } else if (id == "autoburn") {
    // Tres secciones: que se coloca, como se apunta y los tiempos de disparo.
    CustomSectionDivider("abu_s1", T("Colocación"), true);
    CustomSliderCompact(T("Rango de colocación"), &s.autoBurnRange, 2.0f, 5.0f, 0.1f, "m");
    const char* methods[] = { "Lava", T("Fuego"), T("Ambos") };
    CustomSegmentedControl("aburn_mth", "Elemento", &s.autoBurnMethod, methods, 3);
    CustomSubToggle("aburn_sw", T("Cambio automático"), &s.autoBurnAutoSwitch);
    CustomSectionDivider("abu_s2", T("Apuntado"));
    CustomSliderCompact(T("FOV de actuación"), &s.autoBurnFov, 10.0f, 180.0f, 5.0f, "°");
    CustomSubToggle("aburn_aim", T("Apuntado automático"), &s.autoBurnAutoAim);
    CustomSectionDivider("abu_s3", T("Tiempos"));
    CustomSliderCompact(T("Retraso inicio"), &s.autoBurnStartDelay, 0.0f, 10.0f, 1.0f, "t");
    CustomSliderCompact("Gracia", &s.autoBurnGraceMs, 0.0f, 10000.0f, 100.0f, "ms");
  } else if (id == "aimbot") {
    // Tres secciones: como se activa, a quien apunta y como dispara.
    CustomSectionDivider("abt_s1", T("Activación"), true);
    const char* actModes[] = { "Toggle", "Hold", "Always" };
    CustomDropdown("aimbot_act", "Activation mode", &s.aimBotMode, actModes, 3);
    { const char* tiers[] = { "Normal", T("Legit"), "Blatant" };
      CustomSegmentedControl("aimbot_tier", T("Modo"), &s.aimBotTier, tiers, 3); }
    CustomSubToggle("aimbot_max", T("Máxima potencia"), &s.aimBotMaxPower);
    CustomSectionDivider("abt_s2", T("Objetivo"));
    CustomSliderCompact("Range", &s.aimBotRange, 1.0f, 32.0f, 1.0f, " blocks");
    CustomSliderCompact("FOV", &s.aimBotFov, 20.0f, 180.0f, 5.0f, "");
    CustomSliderCompact("Ping", &s.aimBotPing, 0.0f, 300.0f, 10.0f, "ms");
    CustomSectionDivider("abt_s3", T("Disparo"));
    CustomSubToggle("aimbot_shoot", "Auto Shoot", &s.aimBotAutoShoot);
    CustomSliderCompact("Smoothness", &s.aimBotSpeed, 10.0f, 100.0f, 1.0f, "");
  } else if (id == "antibots") {
    CustomSliderCompact(T("Rango"), &s.antiBotsRange, 5.0f, 100.0f, 5.0f, "m");
  } else if (id == "autoarmor") {
    CustomSliderCompact(T("Retraso"), &s.autoArmorDelay, 40.0f, 800.0f, 20.0f, "ms");
    CustomSubToggle("aa_better", T("Solo mejor pieza"), &s.autoArmorOnlyBetter);
  } else if (id == "autogap") {
    CustomSliderCompact(T("Vida %"), &s.autoGapHealth, 1.0f, 50.0f, 1.0f, "%");
    CustomSliderCompact(T("Retraso"), &s.autoGapDelay, 100.0f, 5000.0f, 100.0f, "ms");
    CustomSubToggle("ag_combat", T("Solo en combate"), &s.autoGapOnlyCombat);
  } else if (id == "autorod") {
    CustomSliderCompact(T("Rango"), &s.autoRodRange, 3.0f, 12.0f, 0.5f, "m");
    CustomSliderCompact(T("Retraso clic"), &s.autoRodDelay, 50.0f, 1000.0f, 50.0f, "ms");
    CustomSubToggle("ar_team", T("Ignorar equipo"), &s.autoRodIgnoreTeammates);
    CustomSubToggle("ar_ka", T("Solo con KillAura"), &s.autoRodOnlyKillAura);
  } else if (id == "autoweapon") {
    CustomSliderCompact(T("Retraso hover"), &s.autoWeaponHoverDelay, 0.0f, 20.0f, 1.0f, "t");
    CustomSubToggle("aw_team", T("Ignorar equipo"), &s.autoWeaponIgnoreTeam);
    CustomSubToggle("aw_lmb", T("Solo con clic"), &s.autoWeaponOnlyLMB);
  } else if (id == "blockhit") {
    // --- BlockHit del JAR: Behavior / Filters / Perfect Timing / Timing ---
    // 36 controles en cuatro secciones: cuando bloquea, que objetivos descarta,
    // el motor de timing perfecto y los parametros finos de accion.
    CustomSectionDivider("bh_s1", T("Comportamiento"), true);
    { const char* m[] = { "PRE", "POST", "Rise" };
      CustomSegmentedControl("bh_mode", T("Ventana"), &s.blockHitMode, m, 3); }
    CustomSubToggle("bh_combo", T("Solo en combo"), &s.blockHitOnlyCombo);
    CustomSubToggle("bh_rmb", T("Con click derecho"), &s.blockHitRMB);
    CustomSubToggle("bh_weap", "Requerir espada/hacha", &s.blockHitRequireWeapon);
    CustomSubToggle("bh_trade", T("Solo en trade"), &s.blockHitTradeOnly);
    CustomSubToggle("bh_respr", T("Re-sprint al soltar"), &s.blockHitResprint);
    CustomSectionDivider("bh_s2", T("Filtros"));
    CustomSubToggle("bh_chase", T("No huyendo"), &s.blockHitNoChase);
    CustomSubToggle("bh_far", "Limitar lejos", &s.blockHitFar);
    CustomSliderCompact(T("Distancia lejos"), &s.blockHitFarDist, 1.0f, 6.0f, 0.05f, "m");
    CustomSubToggle("bh_nospr", T("No esprintando"), &s.blockHitNoSprint);
    CustomSubToggle("bh_tblk", T("No contra bloqueadores"), &s.blockHitNoTargetBlocking);
    CustomSubToggle("bh_lowhp", T("No con poca vida"), &s.blockHitLowHP);
    CustomSliderCompact(T("Umbral vida"), &s.blockHitLowHPValue, 5.0f, 95.0f, 5.0f, "%");
    CustomSubToggle("bh_air", T("No en aire"), &s.blockHitAirborne);
    CustomSubToggle("bh_unblk", T("Soltar al golpear"), &s.blockHitAutoUnblock);
    CustomSectionDivider("bh_s3", T("Precisión"));
    CustomSubToggle("bh_perf", "Timing perfecto", &s.blockHitPerfect);
    CustomSliderCompact("Swing disparo", &s.blockHitSwingAt, 1.0f, 6.0f, 1.0f, "/10");
    CustomSliderCompact(T("Hold máximo"), &s.blockHitMaxHold, 60.0f, 400.0f, 10.0f, "ms");
    CustomSliderCompact("Rebloqueo", &s.blockHitReblockDelay, 40.0f, 400.0f, 10.0f, "ms");
    CustomSubToggle("bh_face", T("Requerir que te mire"), &s.blockHitRequireFacing);
    CustomSliderCompact(T("Ángulo de cara"), &s.blockHitFacingAngle, 15.0f, 90.0f, 5.0f, "deg");
    CustomSubToggle("bh_adapt", T("Hold adaptativo"), &s.blockHitAdaptiveHold);
    CustomSectionDivider("bh_s4", T("Timing"));
    CustomDualSlider("bh_act", T("Acción (Mín - Máx)"), &s.blockHitActionMin, &s.blockHitActionMax, 1.0f, 500.0f, 5.0f, "ms");
    { float bhOnceMin = (float)s.blockHitOnceMin;
      if (CustomSliderCompact(T("Una vez cada (mín)"), &bhOnceMin, 1.0f, 20.0f, 1.0f, "hits"))
        s.blockHitOnceMin = (int)bhOnceMin; }
    { float bhOnceMax = (float)s.blockHitOnceMax;
      if (CustomSliderCompact(T("Una vez cada (máx)"), &bhOnceMax, 1.0f, 20.0f, 1.0f, "hits"))
        s.blockHitOnceMax = (int)bhOnceMax; }
    CustomSliderCompact(T("Post mín."), &s.blockHitPostMin, 0.0f, 500.0f, 5.0f, "ms");
    CustomSliderCompact(T("Post máx."), &s.blockHitPostMax, 0.0f, 500.0f, 5.0f, "ms");
    CustomSliderCompact("Probabilidad", &s.blockHitChance, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Rango"), &s.blockHitRange, 1.0f, 6.0f, 0.05f, "m");
    CustomSubToggle("bh_swap", T("Unblock por slot"), &s.blockHitSlotSwap);
  } else if (id == "blockhitv2") {
    { const char* m[] = { "Manual", "Predict", "Auto", "Lag", "Fake" };
      CustomSegmentedControl("bh2_mode", T("Modo"), &s.blockHitV2Mode, m, 5); }
    { const char* f[] = { T("Cada hit"), T("1 de 2"), T("1 de 3"), "Trade" };
      CustomSegmentedControl("bh2_freq", "Frecuencia", &s.blockHitV2Freq, f, 4); }
    CustomDualSlider("bh2_hold", T("Hold (Mín - Máx)"), &s.blockHitV2MinHold, &s.blockHitV2MaxHold, 20.0f, 150.0f, 5.0f, "ms");
  } else if (id == "blockhitv3") {
    // --- BlockHitV3 (Spec Vape V4.21) ---
    CustomSectionDivider("bh3_s1", "BlockHit Engine", true);
    { const char* bmodes[] = { "Manual", "Auto", "Predict", "Lag" };
      CustomSegmentedControl("bh3_mode", "Mode", &s.blockHitV3Mode, bmodes, 4); }
    CustomSubToggle("bh3_lmb", "Require mouse down", &s.blockHitV3RequireMouseDown);
    CustomSubToggle("bh3_rmb", "Require block to be pressed", &s.blockHitV3RequireBlockDown);
    CustomSectionDivider("bh3_s_items", "Allowed Items (Vape 4.21)");
    CustomSubToggle("bh3_sword", "Swords", &s.blockHitV3OnlySword);
    CustomSubToggle("bh3_food", "Food", &s.blockHitV3AllowFood);
    CustomSubToggle("bh3_pot", "Potions", &s.blockHitV3AllowPotions);
    CustomSectionDivider("bh3_s2", "Target & Timing");
    CustomSliderCompact("Target distance", &s.blockHitV3TargetDistance, 1.0f, 6.0f, 0.1f, "m");
    CustomSliderCompact("Target angle", &s.blockHitV3TargetAngle, 10.0f, 180.0f, 5.0f, "°");
    CustomSliderCompact("Block duration", &s.blockHitV3Duration, 20.0f, 150.0f, 5.0f, "ms");
    CustomSliderCompact("Delay between blocks", &s.blockHitV3Delay, 50.0f, 500.0f, 10.0f, "ms");
    CustomDualSlider("bh3_lag", "Lag delay (Mín - Máx)", &s.blockHitV3LagMin, &s.blockHitV3LagMax, 0.0f, 300.0f, 5.0f, "ms");
    CustomSubToggle("bh3_ignore", "Ignore manual block", &s.blockHitV3IgnoreManualBlock);
    // Server-side block: el C08 a mano (sin RMB) no mete al cliente en "using
    // item", asi que el juego NO te frena al 20 % mientras bloqueas. Es lo que
    // permite seguir acercandose al rival con el bloqueo automatico puesto.
    //
    // AVISO (por eso el default es OFF): el C08 es evidencia server-side y el
    // servidor predice el movimiento frenado -> si no frenas, es un flag de
    // NoSlow/Simulation. El paquete no se puede bypassear: activalo solo en
    // servidores que no midan NoSlow, y con `Block duration` <= 50 ms.
    CustomSubToggle("bh3_srv", "Server-side block (C08: NoSlow flag)", &s.blockHitV3ServerSide);
  } else if (id == "jumpresetv2") {
    // --- JumpResetV2 (Spec Vape V4.21 VelocityPacketReceiveMode) ---
    CustomSectionDivider("jr2_s1", "Jump Engine", true);
    CustomSliderCompact("Chance", &s.jumpResetV2Chance, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact("Accuracy", &s.jumpResetV2Accuracy, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact("Movement factor", &s.jumpResetV2MovementFactor, 0.5f, 1.5f, 0.05f, "x");  // 1.0 = no toca la fisica
    CustomSliderCompact("Min KB", &s.jumpResetV2MinKb, 0.0f, 1.5f, 0.05f, "b/t");
    // KB reduction: el corazon del VelocityPacketReceiveMode del Vape. 100 % =
    // cancelar el empuje (lo que hace el JAR al poner el motion a 0); 0 % = no
    // tocar la fisica (solo salta, como antes con Movement factor = 1).
    //
    // AVISO (por eso el default es 0 %): >0 % es un ANTI-KNOCKBACK y el servidor
    // simula tu movimiento, asi que no hay paquete que lo tape (fue el flag real
    // "failed Simulation / AntiKB" del 2026-09-23). La reduccion limpia es el
    // TIMING del salto, que el modulo ya hace en el mismo tick del S12.
    CustomSliderCompact("KB reduction (anti-KB if >0)", &s.jumpResetV2KbReduction, 0.0f, 100.0f, 5.0f, "%");
    CustomSectionDivider("jr2_s3", "Conditions (Vape)");
    CustomSubToggle("jr2_jb", "Jump boost check", &s.jumpResetV2JumpBoostCheck);
    CustomSectionDivider("jr2_s2", "Conditions");
    CustomSubToggle("jr2_water", "Water check", &s.jumpResetV2WaterCheck);
    CustomSubToggle("jr2_gnd", "Ground only", &s.jumpResetV2GroundOnly);
    CustomSubToggle("jr2_tgt", "Only when targeting", &s.jumpResetV2OnlyWhenTargeting);
    CustomSliderCompact("Target distance", &s.jumpResetV2TargetDistance, 1.0f, 6.0f, 0.1f, "m");
  } else if (id == "clickassist") {
    { float caE = (float)s.clickAssistExtra;
      if (CustomSliderCompact(T("Clics extra"), &caE, 0.0f, 3.0f, 1.0f, ""))
        s.clickAssistExtra = (int)caE; }
    CustomSliderCompact("Probabilidad", &s.clickAssistChance, 10.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Retraso"), &s.clickAssistDelay, 10.0f, 80.0f, 5.0f, "ms");
  } else if (id == "combomode") {
    CustomSliderCompact("Tap", &s.comboModeTapMs, 30.0f, 250.0f, 10.0f, "ms");
    CustomSliderCompact("Cooldown", &s.comboModeCooldownMs, 100.0f, 2000.0f, 50.0f, "ms");
    CustomSubToggle("cm_sword", T("Solo espada"), &s.comboModeOnlySword);
  } else if (id == "combostrafe") {
    { const char* m[] = { T("Legit"), "Normal", "Blatant" };
      CustomSegmentedControl("cs_mode", T("Modo"), &s.comboStrafeMode, m, 3); }
    CustomSubToggle("cs_max", T("Máxima potencia"), &s.comboStrafeMaxPower);
  } else if (id == "criticals") {
    // Dos secciones: como se ejecuta el critico y cuando se permite.
    CustomSectionDivider("cr_s1", T("Ejecución"), true);
    { const char* m[] = { "Packet", "MinHop", "Jump", "Offset", T("Visual") };
      CustomSegmentedControl("cr_mode", T("Modo"), &s.criticalsModMode, m, 5); }
    CustomSliderCompact("Probabilidad", &s.criticalsModChance, 1.0f, 100.0f, 5.0f, "%");
    { float crD = (float)s.criticalsModDelay;
      if (CustomSliderCompact(T("Retraso"), &crD, 0.0f, 10.0f, 1.0f, "t"))
        s.criticalsModDelay = (int)crD; }
    CustomSectionDivider("cr_s2", T("Condiciones"));
    CustomSubToggle("cr_ground", T("Solo en suelo"), &s.criticalsModOnlyGrounded);
    CustomSubToggle("cr_combat", T("Solo en combate"), &s.criticalsModOnlyCombat);
  } else if (id == "delayremover") {
    CustomSubToggle("dr_hit", T("Quitar delay golpe"), &s.delayRemoverHitDelay);
    CustomSubToggle("dr_smart", "Inteligente", &s.delayRemoverSmart);
    CustomSubToggle("dr_brk", T("Quitar delay rotura"), &s.delayRemoverBreakDelay);
    CustomSubToggle("dr_swing", T("Quitar anim. swing"), &s.delayRemoverSwingAnim);
  } else if (id == "fastbow") {
    CustomSliderCompact(T("Carga mín."), &s.fastBowMinCharge, 5.0f, 20.0f, 1.0f, "t");
    CustomSubToggle("fb_aim", T("Solo apuntando"), &s.fastBowOnlyAiming);
    CustomSubToggle("fb_ka", T("Solo con KillAura"), &s.fastBowOnlyKillAura);
  } else if (id == "hitflick") {
    CustomSliderCompact(T("Ángulo"), &s.hitflickAngle, 15.0f, 180.0f, 5.0f, "°");
    { float hfE = (float)s.hitflickOnceEvery;
      if (CustomSliderCompact(T("Cada N"), &hfE, 1.0f, 10.0f, 1.0f, ""))
        s.hitflickOnceEvery = (int)hfE; }
    { const char* m[] = { T("Izq"), T("Der"), T("Atrás"), "Random" };
      CustomSegmentedControl("hf_dir", T("Dirección"), &s.hitflickDirection, m, 4); }
  } else if (id == "kbboost") {
    { const char* m[] = { "Normal", T("Legit"), "Blatant" };
      CustomSegmentedControl("kb_mode", T("Modo"), &s.kbBoostMode, m, 3); }
    CustomSubToggle("kb_max", T("Máxima potencia"), &s.kbBoostMaxPower);
  } else if (id == "keeprange") {
    // Dos secciones: las dos distancias y como se comporta al llegar al borde.
    CustomSectionDivider("kr_s1", T("Distancias"), true);
    CustomSliderCompact(T("Rango"), &s.keepRangeRange, 0.0f, 6.0f, 0.1f, "m");
    CustomSliderCompact(T("Rango borde"), &s.keepRangeEdge, 0.0f, 6.0f, 1.0f, "m");
    CustomSectionDivider("kr_s2", T("Comportamiento"));
    { const char* m[] = { "Stop", T("Atrás") };
      CustomSegmentedControl("kr_mode", T("Modo"), &s.keepRangeMode, m, 2); }
    CustomSliderCompact("Combo inicio", &s.keepRangeCombo, 0.0f, 6.0f, 1.0f, "");
    CustomSubToggle("kr_edge", T("Respetar borde"), &s.keepRangeDisableEdge);
  } else if (id == "kbdelay") {
    // Dos secciones: los dos retrasos y las condiciones que los exigen.
    CustomSectionDivider("kd_s1", T("Retrasos"), true);
    CustomSliderCompact(T("Retraso aire"), &s.kbDelayAir, 0.0f, 500.0f, 10.0f, "ms");
    CustomSliderCompact(T("Retraso suelo"), &s.kbDelayGround, 0.0f, 500.0f, 10.0f, "ms");
    CustomSectionDivider("kd_s2", T("Condiciones"));
    CustomSliderCompact("Probabilidad", &s.kbDelayChance, 0.0f, 100.0f, 5.0f, "%");
    CustomSubToggle("kd_sword", T("Solo espadas"), &s.kbDelayOnlySwords);
    CustomSubToggle("kd_target", T("Requerir objetivo"), &s.kbDelayRequireTarget);
  } else if (id == "morekb") {
    // --- MoreKB del JAR: Sprint Reset Mode / Re-Press Timing / Safety Filters.
    // 8 modos (el JAR añade LegitBlock y LegitInv entre Packet y STap) y sus
    // rangos exactos: Re-press 1..10 ticks (def 2/4), Delay Between 2..13 (def
    // 10/10), Chance 10..100% (def 100).
    CustomSectionDivider("mk_s1", "Sprint Reset Mode", true);
    { const char* mkMod[] = { T("Legit"), "LegitSneak", "LegitFast", "Fast",
                              "Packet", "LegitBlock", "LegitInv", "STap" };
      CustomSegmentedControl("mk_mode", "Mode", &s.moreKbMode, mkMod, 8); }
    CustomSectionDivider("mk_s2", "Re-Press Timing");
    { float mkA = s.moreKbMinRePress;
      if (CustomSliderCompact("Min Re-press Delay", &mkA, 1.0f, 10.0f, 1.0f, "Ticks"))
        s.moreKbMinRePress = mkA; }
    { float mkB = s.moreKbMaxRePress;
      if (CustomSliderCompact("Max Re-press Delay", &mkB, 1.0f, 10.0f, 1.0f, "Ticks"))
        s.moreKbMaxRePress = mkB; }
    { float mkC = s.moreKbMinBetween;
      if (CustomSliderCompact("Min Delay Between", &mkC, 2.0f, 13.0f, 1.0f, "Ticks"))
        s.moreKbMinBetween = mkC; }
    { float mkD = s.moreKbMaxBetween;
      if (CustomSliderCompact("Max Delay Between", &mkD, 2.0f, 13.0f, 1.0f, "Ticks"))
        s.moreKbMaxBetween = mkD; }
    CustomSliderCompact("Chance %", &s.moreKbChance, 10.0f, 100.0f, 5.0f, "%");
    CustomSectionDivider("mk_s3", "Safety Filters");
    CustomSubToggle("mk_players", "Players Only", &s.moreKbPlayersOnly);
    CustomSubToggle("mk_runner", "Not While Runner", &s.moreKbNotWhileRunner);
    CustomSubToggle("mk_keys", "Save Move Keys", &s.moreKbSaveMoveKeys);
  } else if (id == "nohitdelay") {
    CustomSubToggle("nhd_mine", T("Respetar minería"), &s.noHitDelayDontMine);
  } else if (id == "regen") {
    CustomSliderCompact(T("Vida bajo"), &s.regenHealthBelow, 1.0f, 20.0f, 1.0f, "hp");
    CustomSliderCompact(T("Paquetes"), &s.regenPackets, 5.0f, 100.0f, 5.0f, "");
    CustomSubToggle("rg_ground", T("Solo en suelo"), &s.regenOnlyGrounded);
  } else if (id == "rodaimbot") {
    // Dos secciones: el apuntado (con la rotacion, que es parte del motor) y las
    // condiciones de objetivo. Rotación sube junto a Velocidad/Aleatoriedad.
    CustomSectionDivider("ra_s1", T("Apuntado"), true);
    CustomSliderCompact(T("Rango"), &s.rodAimbotRange, 1.0f, 10.0f, 0.1f, "m");
    CustomSliderCompact("FOV", &s.rodAimbotFov, 10.0f, 180.0f, 5.0f, "°");
    CustomSliderCompact(T("Velocidad"), &s.rodAimbotSpeed, 1.0f, 30.0f, 1.0f, "");
    CustomSliderCompact("Aleatoriedad", &s.rodAimbotRandomness, 0.0f, 1.5f, 0.05f, "");
    { const char* m[] = { T("Suave"), T("Directa") };
      CustomSegmentedControl("ra_rot", T("Rotación"), &s.rodAimbotRotation, m, 2); }
    CustomSectionDivider("ra_s2", T("Condiciones"));
    CustomSubToggle("ra_drop", T("Predecir caída"), &s.rodAimbotPredictDrop);
    CustomSubToggle("ra_players", T("Solo jugadores"), &s.rodAimbotOnlyPlayers);
    CustomSubToggle("ra_cast", T("Solo lanzando"), &s.rodAimbotCastingOnly);
  } else if (id == "shifttap") {
    { float stT = (float)s.shiftTapTicks;
      if (CustomSliderCompact("Ticks", &stT, 1.0f, 5.0f, 1.0f, "t"))
        s.shiftTapTicks = (int)stT; }
    CustomSliderCompact("Probabilidad", &s.shiftTapChance, 10.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Rango"), &s.shiftTapRange, 2.0f, 4.5f, 0.1f, "m");
  } else if (id == "stap") {
    // Dos secciones: el timing del tap (con su ventana, que es parte del motor)
    // y las condiciones que lo permiten. Ventana sube junto a Acción/Post.
    CustomSectionDivider("stp_s1", T("Timing"), true);
    CustomDualSlider("st_act", T("Acción (Mín - Máx)"), &s.sTapActionMin, &s.sTapActionMax, 1.0f, 500.0f, 5.0f, "ms");
    CustomDualSlider("st_post", T("Post (Mín - Máx)"), &s.sTapPostMin, &s.sTapPostMax, 0.0f, 500.0f, 5.0f, "ms");
    { const char* m[] = { "PRE", "POST" };
      CustomSegmentedControl("st_mode", T("Ventana"), &s.sTapMode, m, 2); }
    CustomSectionDivider("stp_s2", T("Condiciones"));
    CustomSliderCompact("Probabilidad", &s.sTapChance, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Rango"), &s.sTapRange, 1.0f, 6.0f, 0.05f, "m");
  } else if (id == "superkb") {
    CustomSliderCompact("Fuerza", &s.superKbStrength, 0.1f, 2.0f, 0.05f, "");
    CustomSubToggle("sk_sword", T("Solo espada"), &s.superKbOnlySword);
    CustomSubToggle("sk_vert", "Vertical", &s.superKbVertical);
  } else if (id == "targetstrafe") {
    // Dos secciones: el alcance/velocidad del strafeo y las condiciones.
    CustomSectionDivider("ts_s1", T("Alcance"), true);
    CustomSliderCompact(T("Rango máx."), &s.targetStrafeRange, 1.0f, 10.0f, 0.5f, "m");
    CustomSliderCompact(T("Velocidad"), &s.targetStrafeSpeed, 0.05f, 1.0f, 0.01f, "");
    CustomSectionDivider("ts_s2", T("Condiciones"));
    CustomSubToggle("ts_atk", T("Solo atacando"), &s.targetStrafeOnlyAttacking);
    CustomSubToggle("ts_move", T("Solo en movimiento"), &s.targetStrafeOnlyMoving);
    CustomSubToggle("ts_space", T("Solo con espacio"), &s.targetStrafeSpaceOnly);
  } else if (id == "throwaura") {
    CustomDualSlider("ta_rng", T("Rango (Mín - Máx)"), &s.throwAuraMinRange, &s.throwAuraMaxRange, 2.0f, 32.0f, 0.5f, "m");
    CustomSliderCompact("Cooldown", &s.throwAuraCooldown, 100.0f, 2000.0f, 25.0f, "ms");
    CustomSubToggle("ta_back", T("Volver al slot"), &s.throwAuraSwitchBack);
    CustomSubToggle("ta_players", T("Solo jugadores"), &s.throwAuraOnlyPlayers);
  } else if (id == "tickbase") {
    CustomSliderCompact("Ticks extra", &s.tickBaseExtraTicks, 1.0f, 5.0f, 1.0f, "t");
    CustomSliderCompact(T("Rango"), &s.tickBaseRange, 3.0f, 6.0f, 0.1f, "m");
    CustomSliderCompact("Cooldown", &s.tickBaseCooldown, 4.0f, 20.0f, 1.0f, "t");
  } else if (id == "wtap") {
    // Dos secciones, igual que S-Tap: timing del tap y condiciones.
    CustomSectionDivider("wtp_s1", T("Timing"), true);
    CustomDualSlider("wt_act", T("Acción (Mín - Máx)"), &s.wTapActionMin, &s.wTapActionMax, 1.0f, 500.0f, 5.0f, "ms");
    CustomDualSlider("wt_post", T("Post (Mín - Máx)"), &s.wTapPostMin, &s.wTapPostMax, 0.0f, 500.0f, 5.0f, "ms");
    { const char* m[] = { "PRE", "POST", "Silent" };
      CustomSegmentedControl("wt_mode", T("Ventana"), &s.wTapMode, m, 3); }
    // Release delay / Re-press delay (Vape 4.21 `WTap`): separa los dos bordes
    // del tap. 0/0 = tap de un tick (comportamiento clasico).
    CustomSliderCompact("Release Delay", &s.wTapReleaseDelay, 0.0f, 500.0f, 50.0f, "ms");
    CustomSliderCompact("Re-press Delay", &s.wTapRepressDelay, 0.0f, 500.0f, 50.0f, "ms");
    CustomSectionDivider("wtp_s2", T("Condiciones"));
    CustomSliderCompact("Probabilidad", &s.wTapChance, 0.0f, 100.0f, 5.0f, "%");
    CustomSliderCompact(T("Rango"), &s.wTapRange, 1.0f, 6.0f, 0.05f, "m");
    CustomSubToggle("wt_sel", "Select Hits", &s.wTapSelectHits);
  }
  // --- PLAYER MODULES (spec JAR net.enterprise.client.module.player) ---
  else if (id == "fastplace") {
    // Placement Rate / Smart Filters
    CustomSectionDivider("fp_s1", T("Ritmo de colocación"), true);
    float fpDel = (float)s.fastPlaceDelay;
    if (CustomSliderCompact(T("Retraso"), &fpDel, 0.0f, 4.0f, 1.0f, "t")) {
      s.fastPlaceDelay = (int)fpDel;
    }
    CustomSubToggle("fp_blks", T("Sólo con bloques"), &s.fastPlaceOnlyBlocks);
    CustomSectionDivider("fp_s2", T("Filtros inteligentes"));
    CustomSubToggle("fp_obs", T("Omitir obsidiana"), &s.fastPlaceSkipObsidian);
    CustomSubToggle("fp_int", T("Omitir interactuables"), &s.fastPlaceSkipInteractable);
    CustomSubToggle("fp_val", T("Validar colocación"), &s.fastPlacePlaceValidation);
    CustomSubToggle("fp_rod", T("Omitir caña"), &s.fastPlaceSkipRod);
  } else if (id == "fastbreak") {
    // Engine Mode / Breaking Parameters + Delay Controls
    CustomSectionDivider("fb_s1", T("Motor"), true);
    { const char* modes[] = { "Packet", "Damage", "Vulcan", "Hypixel" };
      CustomSegmentedControl("fb_mode", T("Modo"), &s.fastBreakMode, modes, 4); }
    CustomSectionDivider("fb_s2", T("Parámetros de rotura"));
    CustomSliderCompact(T("Multiplicador"), &s.fastBreakSpeedMultiplier, 1.0f, 3.0f, 0.05f, "x");
    CustomSliderCompact(T("Umbral de rotura"), &s.fastBreakThreshold, 0.5f, 0.95f, 0.05f, "");
    CustomSectionDivider("fb_s3", T("Retardos"));
    CustomSubToggle("fb_nhd", T("Sin retardo de golpe"), &s.fastBreakNoHitDelay);
    float fbDel = (float)s.fastBreakDelay;
    if (CustomSliderCompact(T("Retraso post-rotura"), &fbDel, 0.0f, 4.0f, 1.0f, "t")) {
      s.fastBreakDelay = (int)fbDel;
    }
  } else if (id == "autotool") {
    // Conditions / Advanced
    CustomSectionDivider("at_s1", T("Condiciones"), true);
    CustomSubToggle("at_sneak", T("Sólo agachado (sneak)"), &s.autoToolOnlySneaking);
    CustomSectionDivider("at_s2", T("Avanzado"));
    CustomSubToggle("at_back", T("Restaurar slot anterior"), &s.autoToolSwitchBack);
    CustomSliderCompact(T("Durabilidad mínima"), &s.autoToolMinDurability, 0.0f, 100.0f, 5.0f, "%");
  } else if (id == "rightclicker") {
    CustomDualSlider("rc_cps", T("CPS (Mín - Máx)"), &s.rightMinCps, &s.rightMaxCps, 5.0f, 25.0f, 1.0f, "cps");
    const char* modes[] = { T("Jitter"), "Butterfly", "Custom" };
    CustomSegmentedControl("rc_mode", T("Patrón de clic"), &s.rightClickerMode, modes, 3);
    CustomSubToggle("rc_blks", T("Sólo bloques"), &s.rightClickerOnlyBlocks);
  } else if (id == "blink") {
    // MOVEMENT (JAR movement.Blink): carta "Blink Mode" (Teleport on disable)
    // + nuestras opciones de retencion/direccion.
    CustomSectionDivider("blk_s1", T("Blink Mode"), true);
    CustomSubToggle("blk_tp", "Teleport on disable", &s.blinkTeleportOnDisable);
    CustomSliderCompact(T("Retención máxima"), &s.blinkMaxHoldMs, 100.0f, 2000.0f, 50.0f, "ms");
    const char* modes[] = { "Outbound", "Inbound", "Both" };
    CustomSegmentedControl("blk_mode", T("Dirección paquetes"), &s.blinkMode, modes, 3);
    CustomSubToggle("blk_fall", T("Desactivar al caer"), &s.blinkDisableOnFall);
  } else if (id == "terrainspeed") {
    // MOVEMENT (JAR movement.TerrainSpeed): carta "Mode".
    CustomSectionDivider("ts_s1", T("Mode"), true);
    { const char* modes[] = { "Watchdog", T("Legit") };
      CustomSegmentedControl("ts_mode", T("Modo"), &s.terrainSpeedMode, modes, 2); }
  } else if (id == "autojumpreset") {
    // MOVEMENT (JAR movement.JumpReset): cartas "Mode/Engine", "Combat
    // Conditions", "Low health", "Smart/Legit" y "Advanced".
    CustomSectionDivider("jr_s1", T("Mode"), true);
    { const char* modes[] = { "Smart", "Normal", T("Legit") };
      CustomSegmentedControl("jr_mode", T("Modo"), &s.autoJumpResetMode, modes, 3); }
    CustomSliderCompact(T("Probabilidad"), &s.autoJumpResetChance, 0.0f, 100.0f, 5.0f, "%");
    CustomSubToggle("jr_gnd", T("Sólo en suelo"), &s.autoJumpResetGroundOnly);
    CustomSubToggle("jr_cbt", T("Sólo en combate"), &s.autoJumpResetOnlyCombat);
    CustomSliderCompact(T("Cooldown"), &s.autoJumpResetCooldown, 0.0f, 20.0f, 1.0f, "t");
    CustomSubToggle("jr_save", T("Guardar teclas"), &s.autoJumpResetSaveMoveKeys);
    CustomSectionDivider("jr_s2", T("Combat Conditions"));
    CustomSubToggle("jr_pl", T("Atacante jugador"), &s.autoJumpResetReqPlayer);
    CustomSubToggle("jr_wp", T("Atacante con arma"), &s.autoJumpResetReqWeapon);
    CustomSubToggle("jr_sp", T("Atacante esprintando"), &s.autoJumpResetSprintingAttacker);
    CustomSubToggle("jr_blk", T("No si el rival bloquea"), &s.autoJumpResetDisableBlocking);
    CustomSubToggle("jr_low", T("No con vida baja"), &s.autoJumpResetDisableLowHp);
    CustomSliderCompact(T("Vida mínima"), &s.autoJumpResetLowHpPct, 5.0f, 95.0f, 5.0f, "%");
    CustomSectionDivider("jr_s3", T("Smart / Legit"));
    CustomSliderCompact(T("KB mínimo"), &s.autoJumpResetMinKb, 0.0f, 0.5f, 0.01f, "");
    CustomSliderCompact(T("Reacción mín"), &s.autoJumpResetReactionMin, 40.0f, 400.0f, 10.0f, "ms");
    CustomSliderCompact(T("Reacción máx"), &s.autoJumpResetReactionMax, 40.0f, 400.0f, 10.0f, "ms");
    CustomSectionDivider("jr_s4", T("Advanced"));
    CustomSubToggle("jr_ckb", T("Cancelar KB"), &s.autoJumpResetCancelKb);
    CustomSliderCompact(T("Reducción KB"), &s.autoJumpResetKbReduction, 0.0f, 100.0f, 5.0f, "%");
    CustomSubToggle("jr_srp", T("Restaurar sprint"), &s.autoJumpResetSprintRestore);
    CustomSubToggle("jr_max", "Max Power", &s.autoJumpResetMaxPower);
  } else if (id == "lagrange") {
    CustomSliderCompact(T("Distancia de activación"), &s.lagRangeDistance, 2.0f, 6.0f, 0.1f, "m");
    CustomSliderCompact(T("Retención máxima"), &s.lagRangeMaxHoldMs, 100.0f, 800.0f, 25.0f, "ms");
    CustomSubToggle("lr_weap", T("Sólo armas"), &s.lagRangeOnlyWeapons);
  } else if (id == "blinkfall") {
    CustomSliderCompact(T("Caída mínima"), &s.blinkFallMinDist, 2.0f, 10.0f, 0.5f, "m");
    CustomSliderCompact(T("Retención máxima"), &s.blinkFallMaxHoldMs, 200.0f, 1500.0f, 50.0f, "ms");
  } else if (id == "legitscaffold") {
    // Legit / Conditions
    CustomSectionDivider("ls_s1", T("Legit"), true);
    CustomSubToggle("ls_sh", T("Sneak en borde"), &s.legitScaffoldShift);
    CustomSubToggle("ls_hold", T("Sólo al mantener shift"), &s.legitScaffoldOnShiftHold);
    CustomSubToggle("ls_spr", "Sprint", &s.legitScaffoldSprint);
    CustomSliderCompact(T("Shift mín"), &s.legitScaffoldMinShiftMs, 0.0f, 2000.0f, 25.0f, "ms");
    CustomSliderCompact(T("Shift máx"), &s.legitScaffoldMaxShiftMs, 0.0f, 2000.0f, 25.0f, "ms");
    CustomSliderCompact(T("Borde mín"), &s.legitScaffoldMinEdge, 0.01f, 1.3f, 0.01f, "m");
    CustomSliderCompact(T("Borde máx"), &s.legitScaffoldMaxEdge, 0.01f, 1.3f, 0.01f, "m");
    CustomSectionDivider("ls_s2", T("Condiciones"));
    CustomSubToggle("ls_pc", T("Condición pitch"), &s.legitScaffoldPitchCond);
    CustomSliderCompact(T("Pitch mín"), &s.legitScaffoldMinPitch, -90.0f, 90.0f, 1.0f, "°");
    CustomSliderCompact(T("Pitch máx"), &s.legitScaffoldMaxPitch, -90.0f, 90.0f, 1.0f, "°");
    CustomSubToggle("ls_gr", T("Sólo en suelo"), &s.legitScaffoldOnlyGround);
    CustomSubToggle("ls_bl", T("Sólo con bloques"), &s.legitScaffoldOnlyBlocks);
    CustomSubToggle("ls_sb", T("Sólo tecla S"), &s.legitScaffoldOnlyS);
  } else if (id == "scaffold") {
    // Placement / Block Handling / Timing & Reach / Movement / Conditions
    CustomSectionDivider("sc_s1", T("Colocación"), true);
    { const char* modes[] = { "Normal", "Godbridge", "Telly", "Eagle" };
      CustomSegmentedControl("sc_mode", T("Modo"), &s.scaffoldMode, modes, 4); }
    { const char* modes[] = { "Vanilla", "NCP", "Watchdog" };
      CustomSegmentedControl("sc_tower", T("Torre"), &s.scaffoldTower, modes, 3); }
    { const char* modes[] = { T("Legit"), "Disabled", "Bypass" };
      CustomSegmentedControl("sc_sprint", "Sprint", &s.scaffoldSprint, modes, 3); }
    CustomSectionDivider("sc_s2", T("Bloques"));
    CustomSubToggle("sc_sw", T("Auto Switch a bloques"), &s.scaffoldAutoSwitch);
    CustomSubToggle("sc_sil", T("Cambio silencioso"), &s.scaffoldSilentSwitch);
    CustomSectionDivider("sc_s3", T("Tiempos y alcance"));
    CustomSliderCompact(T("Retraso"), &s.scaffoldDelay, 0.0f, 5.0f, 1.0f, "t");
    { const char* modes[] = { "Vanilla", "Grim" };
      CustomSegmentedControl("sc_ac", "Anticheat", &s.scaffoldAnticheat, modes, 2); }
    CustomSliderCompact(T("Enfriamiento Grim"), &s.scaffoldGrimCooldown, 0.0f, 5.0f, 1.0f, "t");
    CustomSubToggle("sc_ray", T("Chequeo raytrace"), &s.scaffoldRaytrace);
    CustomSliderCompact(T("Vel. rotación"), &s.scaffoldRotationSpeed, 10.0f, 180.0f, 5.0f, "°");
    CustomSliderCompact(T("Expansión"), &s.scaffoldExpand, -1.0f, 1.0f, 0.1f, "");
    CustomSectionDivider("sc_s4", T("Movimiento"));
    CustomSubToggle("sc_mf", T("Corrección movimiento"), &s.scaffoldMoveFix);
    CustomSubToggle("sc_sw2", T("Caminata segura"), &s.scaffoldSafeWalk);
    CustomSectionDivider("sc_s5", T("Condiciones"));
    CustomSubToggle("sc_bl", T("Sólo con bloques"), &s.scaffoldOnlyBlocks);
    CustomSubToggle("sc_sb", T("Sólo tecla S"), &s.scaffoldOnlyS);
  } else if (id == "clutch") {
    CustomSectionDivider("cl_s1", T("Rescate"), true);
    CustomSliderCompact(T("Caída mínima"), &s.clutchMinFall, 1.0f, 15.0f, 0.5f, "m");
    CustomSubToggle("cl_sn", T("Requerir sneak"), &s.clutchRequireSneak);
    CustomSubToggle("cl_rot", T("Rotar al colocar"), &s.clutchRotate);
  } else if (id == "safewalk") {
    // Protection / Display / Conditions + Speed
    CustomSectionDivider("sw_s1", T("Protección"), true);
    CustomSubToggle("sw_sh", T("Sneak en borde"), &s.safewalkShift);
    CustomSubToggle("sw_hold", T("Al mantener shift"), &s.safewalkOnHold);
    CustomSubToggle("sw_jump", T("Sneak al saltar"), &s.safewalkShiftOnJump);
    CustomSliderCompact(T("Shift mín"), &s.safewalkMinShiftMs, 0.0f, 280.0f, 5.0f, "ms");
    CustomSliderCompact(T("Shift máx"), &s.safewalkMaxShiftMs, 0.0f, 280.0f, 5.0f, "ms");
    CustomSubToggle("sw_bl", T("Sólo bloques"), &s.safewalkBlocksOnly);
    CustomSectionDivider("sw_s2", T("Pantalla"));
    CustomSubToggle("sw_cnt", T("Mostrar conteo"), &s.safewalkShowAmount);
    CustomSliderCompact(T("Info (1=Total,2=Slot)"), &s.safewalkDisplayInfo, 1.0f, 2.0f, 1.0f, "");
    CustomSectionDivider("sw_s3", T("Condiciones"));
    CustomSubToggle("sw_dn", T("Sólo mirando abajo"), &s.safewalkLookDown);
    CustomSliderCompact(T("Pitch mín"), &s.safewalkMinPitch, 0.0f, 90.0f, 1.0f, "°");
    CustomSliderCompact(T("Pitch máx"), &s.safewalkMaxPitch, 0.0f, 90.0f, 1.0f, "°");
    CustomSectionDivider("sw_s4", T("Velocidad"));
    CustomSubToggle("sw_fast", T("Modo rápido"), &s.safewalkFastMode);
    // Diagnóstico temporal: estado vivo del módulo para ver qué puerta
    // bloquea (solo lectura, sin efectos).
    {
      const auto dbg = Modules::Player::Safewalk::GetDebug(s);
      char st[256];
      snprintf(st, sizeof(st), "estado: %s jni=%d borde=%s(%d) tecla=%s",
               dbg.enabled ? (dbg.holding ? "AGACHADO" : T("activo")) : "APAGADO",
               (int)dbg.jni, dbg.edgeHow, (int)dbg.edge, dbg.sneakHow);
      ImGui::TextDisabled("%s", st);
      char st2[256];
      snprintf(st2, sizeof(st2), "puertas: gui=%d bloques=%d fisico=%d pitch=%.0f suelo=%d",
               (int)dbg.gui, (int)dbg.blocks, dbg.phys,
               (double)dbg.pitch, (int)dbg.ground);
      ImGui::TextDisabled("%s", st2);
      char st3[256];
      snprintf(st3, sizeof(st3), "pantalla: %s %s", dbg.screenHow, dbg.screenCls);
      ImGui::TextDisabled("%s", st3);
      // pulsada  = el modulo cree que esta agachado (estado interno)
      // efectiva = `pressed` leido del KeyBinding (lo que ve movementInput)
      // agachado = Entity.isSneaking() (lo que ve el juego)
      // Si pulsada=1 y efectiva=0, algo externo apago la tecla (evento de
      // teclado/Lunar); si efectiva=1 y agachado=0, el juego ignora la tecla.
      char st4[256];
      snprintf(st4, sizeof(st4), "tecla: pulsada=%d efectiva=%d agachado=%d",
               (int)dbg.holding, (int)dbg.press, (int)dbg.flag);
      ImGui::TextDisabled("%s", st4);
    }
  } else if (id == "sprint") {
    // MOVEMENT (JAR movement.Sprint): carta "Sprint Mode".
    CustomSectionDivider("sp_s1", T("Sprint Mode"), true);
    CustomSubToggle("sp_omni", "Omni Sprint", &s.sprintOmniSprint);
  } else if (id == "faststop") {
    // MOVEMENT (JAR movement.FastStop): carta "Braking Behavior".
    CustomSectionDivider("fs_s1", T("Braking Behavior"), true);
    CustomSubToggle("fs_gnd", T("Sólo en suelo"), &s.fastStopGroundOnly);
  } else if (id == "step") {
    // MOVEMENT (JAR movement.Step): carta "Step Mode".
    CustomSectionDivider("st_s1", T("Step Mode"), true);
    { const char* modes[] = { "Normal", T("Legit"), "Blatant" };
      CustomSegmentedControl("st_mode", T("Modo"), &s.stepMode, modes, 3); }
    CustomSubToggle("st_max", "Max Power", &s.stepMaxPower);
  } else {
    RenderModuleSubconfigTail(id, m, s);
  }

  float endY = ImGui::GetCursorScreenPos().y;
  ImGui::PopID();
  if (modIdx >= 0 && modIdx < 128) {
    float measuredH = endY - startY + 14.0f;
    s_actualSubconfigHeights[modIdx] = (std::max)(s_actualSubconfigHeights[modIdx], measuredH);
  }
}

// ---------------------------------------------------------------------------
// Fondo: blur real por mipmap + scrim oscuro uniforme.
// - Hooks.cpp genera mipmaps y fija LOD_BIAS=3: la textura ya viene
//   profundamente desenfocada desde GPU (trilineal, sin bloques).
// - Aqui se dibuja en UNA sola pasada: cero copias desplazadas = cero
//   ghosting, cero bordes pixelados y cero artefactos.
// - Sin circulos ni formas decorativas: solo capa oscura uniforme.
// ---------------------------------------------------------------------------
static void AddFullscreenBlur(ImDrawList* bg, ImTextureID tid, const ImVec2& disp, float alpha = 1.0f) {
  // Una sola pasada fullscreen. El tinte oscuro apaga el gameplay para que
  // quede apenas reconocible detras del menu. alpha permite fundirlo al cerrar.
  // El tinte es el MISMO en los dos modos: esto es una captura del juego, no
  // una superficie del tema. En claro NO se pasa a velo blanco: lavar el
  // gameplay de blanco dejaba una pantalla empafiada en vez de un fondo; el
  // telon se queda como en el diseno y los paneles claros viven encima.
  const float a = alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha);
  bg->AddImage(tid, ImVec2(0, 0), disp, ImVec2(0, 1), ImVec2(1, 0),
               IM_COL32(210, 214, 222, (int)(255 * a)));
}

// Grano tileado anti-banding (ImGui-Blur hash / OverShifted noise): se dibuja
// tras el tinte con alfa ~10; el wrap Repeat de la textura repite el patron.
static void DrawGrain(ImDrawList* d, const ImVec2& p0, const ImVec2& p1, float rounding) {
  void* ntex = NoiseTexId();
  if (!ntex) return;
  const float tile = 64.0f;
  d->AddImageRounded((ImTextureID)ntex, p0, p1,
                     ImVec2(0, 0), ImVec2((p1.x - p0.x) / tile, (p1.y - p0.y) / tile),
                     IM_COL32(255, 255, 255, 10), rounding, ImDrawFlags_RoundCornersAll);
}

// Vidrio de panel: recorta el backdrop ya desenfocado dentro del rect de la
// ventana. Una sola pasada (sin taps desplazados) para no reintroducir
// ghosting a traves de la lista. No cambia posiciones.
static void DrawPanelGlass(ImDrawList* d, const ImVec2& p0, const ImVec2& p1, float rounding,
                           bool isLegit, void* btex, const ImVec2& disp, const ImVec2& bs, float radius) {
  (void)radius;
  if (btex && bs.x > 8.0f && bs.y > 8.0f) {
    // UV del rect (textura copiada fullscreen, origen abajo-izquierda).
    float u0 = p0.x / disp.x, u1 = p1.x / disp.x;
    float vTop = 1.0f - p0.y / disp.y, vBot = 1.0f - p1.y / disp.y;
    u0 = (std::max)(0.0f, (std::min)(1.0f, u0));
    u1 = (std::max)(0.0f, (std::min)(1.0f, u1));
    vTop = (std::max)(0.0f, (std::min)(1.0f, vTop));
    vBot = (std::max)(0.0f, (std::min)(1.0f, vBot));
    ImTextureID tid = (ImTextureID)btex;
    ImVec2 uv0(u0, vTop), uv1(u1, vBot);

    // Textura recortada con el redondeo del panel (evita esquinas cuadradas).
    // Apple Liquid Glass: paso de luminancia nítida a través del acrílico.
    // Alpha alto para que el blur real se lea (antes el tinte lo aplastaba).
    d->AddImageRounded(tid, p0, p1, uv0, uv1, IM_COL32(255, 255, 255, 208),
                       rounding, ImDrawFlags_RoundCornersAll);

    // Separación cromática sutil (1px, estilo liquidDX11 sin shaders): el canal
    // R se desplaza +X y el B −X. Con alfa bajo solo el filo muestra prisma.
    {
      const float du = 1.0f / disp.x;
      d->AddImageRounded(tid, p0, p1, ImVec2(uv0.x + du, uv0.y), ImVec2(uv1.x + du, uv1.y),
                         IM_COL32(255, 110, 110, 56), rounding, ImDrawFlags_RoundCornersAll);
      d->AddImageRounded(tid, p0, p1, ImVec2(uv0.x - du, uv0.y), ImVec2(uv1.x - du, uv1.y),
                         IM_COL32(110, 160, 255, 56), rounding, ImDrawFlags_RoundCornersAll);
    }

    // Refracción de borde en 2 escalones (SDF OverShifted, sin shaders):
    // 6px k=0.98 + 3px k=0.96, alfas decrecientes hacia el centro.
    {
      const float uc = (uv0.x + uv1.x) * 0.5f, vc = (uv0.y + uv1.y) * 0.5f;
      const ImVec2 q0(p0.x + 6.0f, p0.y + 6.0f), q1(p1.x - 6.0f, p1.y - 6.0f);
      if (q1.x - q0.x > 8.0f && q1.y - q0.y > 8.0f) {
        const float k = 0.98f;
        d->AddImageRounded(tid, q0, q1,
                           ImVec2(uc + (uv0.x - uc) * k, vc + (uv0.y - vc) * k),
                           ImVec2(uc + (uv1.x - uc) * k, vc + (uv1.y - vc) * k),
                           IM_COL32(255, 255, 255, 64),
                           (std::max)(0.0f, rounding - 6.0f), ImDrawFlags_RoundCornersAll);
      }
      const ImVec2 r0(p0.x + 3.0f, p0.y + 3.0f), r1(p1.x - 3.0f, p1.y - 3.0f);
      if (r1.x - r0.x > 8.0f && r1.y - r0.y > 8.0f) {
        const float k = 0.96f;
        d->AddImageRounded(tid, r0, r1,
                           ImVec2(uc + (uv0.x - uc) * k, vc + (uv0.y - vc) * k),
                           ImVec2(uc + (uv1.x - uc) * k, vc + (uv1.y - vc) * k),
                           IM_COL32(255, 255, 255, 40),
                           (std::max)(0.0f, rounding - 3.0f), ImDrawFlags_RoundCornersAll);
      }
    }
  }

  // 1. Tinte base neutro. Con el blur de fondo activo deja pasar el frame
  // desenfocado; sin blur (por defecto) la superficie es oscura y solida: el
  // telon solo oscurece y el juego nitido no debe leerse a traves del panel.
  const ImU32 tint = btex ? (isLegit ? C32(20, 24, 30, 156) : C32(18, 23, 29, 148))
                          : (isLegit ? C32(18, 20, 24, 214) : C32(16, 18, 22, 206));
  d->AddRectFilled(p0, p1, tint, rounding);

  // 1b. Grano anti-banding sobre el tinte (orden OverShifted: tras el blur).
  DrawGrain(d, p0, p1, rounding);

  // 2. Curvatura de reflexión líquida (Fresnel Sheen): degradado cenital de luz
  // ambiental que sigue el arco de las esquinas (sin esquinas cuadradas fuera
  // del contorno redondeado del panel).
  Visual::VerticalSheen(d, p0, p1, rounding, (std::min)(48.0f, (p1.y - p0.y) * 0.50f),
                        C32(255, 255, 255, 30), C32(255, 255, 255, 0));

  // 3. Borde dual: corte oscuro exterior + filo de luz interior (sin anillo lechoso)
  d->AddRect(p0, p1, C32(0, 0, 0, 110), rounding, 1.0f, 0);
  d->AddRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f),
             C32(255, 255, 255, 40), (std::max)(0.0f, rounding - 1.0f), 1.0f, 0);

  // 4. Bisel Especular Cenital Apple curvo (centro brillante, caida en esquinas)
  const float cut = Visual::BevelCut(rounding);
  if (p1.x - p0.x > cut * 2.0f) {
    const float cx0 = p0.x + cut, cx1 = p1.x - cut;
    const float q = (cx1 - cx0) * 0.22f;
    d->AddLine(ImVec2(cx0, p0.y + 0.5f), ImVec2(cx0 + q, p0.y + 0.5f),
               C32(255, 255, 255, 40), 1.0f);
    d->AddLine(ImVec2(cx0 + q, p0.y + 0.5f), ImVec2(cx1 - q, p0.y + 0.5f),
               C32(255, 255, 255, 115), 1.0f);
    d->AddLine(ImVec2(cx1 - q, p0.y + 0.5f), ImVec2(cx1, p0.y + 0.5f),
               C32(255, 255, 255, 40), 1.0f);
    // Sombra interior superior (profundidad del cristal)
    d->AddLine(ImVec2(cx0 + 1.0f, p0.y + 1.5f), ImVec2(cx1 - 1.0f, p0.y + 1.5f),
               C32(0, 0, 0, 26), 1.0f);
    // Difusión suave subyacente
    d->AddLine(ImVec2(p0.x + cut + 3.0f, p0.y + 2.5f), ImVec2(p1.x - cut - 3.0f, p0.y + 2.5f),
               C32(255, 255, 255, 22), 1.0f);
    // Micro-rebote inferior
    d->AddLine(ImVec2(p0.x + cut, p1.y - 0.5f), ImVec2(p1.x - cut, p1.y - 0.5f),
               C32(255, 255, 255, 15), 1.0f);
  }
}



// ---------------------------------------------------------------------------
// Vidrio premium para los dropdowns de categoria y modales (Apple Liquid Glass).
// Se dibuja en DOS FASES:
//   Fase 1 (Fill): backdrop blur + tinte translucido + degradado volumetrico.
//   Fase 2 (Edge): borde de precision + bisel cenital especular Fresnel de 1px.
// ---------------------------------------------------------------------------
static void DrawDropdownGlassFill(ImDrawList* d, const ImVec2& p0, const ImVec2& p1, float rounding,
                                  void* btex, const ImVec2& disp, const ImVec2& bs) {
  if (btex && bs.x > 8.0f && bs.y > 8.0f) {
    float u0 = p0.x / disp.x, u1 = p1.x / disp.x;
    float vTop = 1.0f - p0.y / disp.y, vBot = 1.0f - p1.y / disp.y;
    u0 = (std::max)(0.0f, (std::min)(1.0f, u0));
    u1 = (std::max)(0.0f, (std::min)(1.0f, u1));
    vTop = (std::max)(0.0f, (std::min)(1.0f, vTop));
    vBot = (std::max)(0.0f, (std::min)(1.0f, vBot));
    // La textura de fondo se recorta con el MISMO redondeo del panel, sin desbordar ni un pixel
    d->AddImageRounded((ImTextureID)btex, p0, p1, ImVec2(u0, vTop), ImVec2(u1, vBot),
                       IM_COL32(255, 255, 255, 198), rounding, ImDrawFlags_RoundCornersAll);

    // Chroma sutil 1px + refracción 6px (igual que DrawPanelGlass, versión modal).
    {
      const float du = 1.0f / disp.x;
      d->AddImageRounded((ImTextureID)btex, p0, p1, ImVec2(u0 + du, vTop), ImVec2(u1 + du, vBot),
                         IM_COL32(255, 110, 110, 52), rounding, ImDrawFlags_RoundCornersAll);
      d->AddImageRounded((ImTextureID)btex, p0, p1, ImVec2(u0 - du, vTop), ImVec2(u1 - du, vBot),
                         IM_COL32(110, 160, 255, 52), rounding, ImDrawFlags_RoundCornersAll);
      const float uc = (u0 + u1) * 0.5f, vc = (vTop + vBot) * 0.5f;
      const ImVec2 q0(p0.x + 6.0f, p0.y + 6.0f), q1(p1.x - 6.0f, p1.y - 6.0f);
      if (q1.x - q0.x > 8.0f && q1.y - q0.y > 8.0f) {
        const float k = 0.98f;
        d->AddImageRounded((ImTextureID)btex, q0, q1,
                           ImVec2(uc + (u0 - uc) * k, vc + (vTop - vc) * k),
                           ImVec2(uc + (u1 - uc) * k, vc + (vBot - vc) * k),
                           IM_COL32(255, 255, 255, 60),
                           (std::max)(0.0f, rounding - 6.0f), ImDrawFlags_RoundCornersAll);
      }
      const ImVec2 r0(p0.x + 3.0f, p0.y + 3.0f), r1(p1.x - 3.0f, p1.y - 3.0f);
      if (r1.x - r0.x > 8.0f && r1.y - r0.y > 8.0f) {
        const float k = 0.96f;
        d->AddImageRounded((ImTextureID)btex, r0, r1,
                           ImVec2(uc + (u0 - uc) * k, vc + (vTop - vc) * k),
                           ImVec2(uc + (u1 - uc) * k, vc + (vBot - vc) * k),
                           IM_COL32(255, 255, 255, 36),
                           (std::max)(0.0f, rounding - 3.0f), ImDrawFlags_RoundCornersAll);
      }
    }
  }

  // 1. Tinte de vidrio: translucido exactamente dentro del contorno redondeado
  d->AddRectFilled(p0, p1, C32(18, 24, 32, 150), rounding);

  // 1b. Grano anti-banding sobre el tinte.
  DrawGrain(d, p0, p1, rounding);

  // 2. Curvatura de reflexión líquida (Fresnel Sheen): degradado cenital de luz
  // ambiental que sigue el arco de las esquinas: con un clip rectangular el
  // degradado asomaba como una esquina cuadrada de luz en cada esquina redonda
  // de los dropdowns y de los modales.
  Visual::VerticalSheen(d, p0, p1, rounding, (std::min)(46.0f, (p1.y - p0.y) * 0.45f),
                        C32(255, 255, 255, 30), C32(255, 255, 255, 0));
}

static void DrawDropdownGlassEdge(ImDrawList* d, const ImVec2& p0, const ImVec2& p1, float rounding) {
  // 1. Borde dual: corte oscuro exterior + filo de luz interior
  d->AddRect(p0, p1, C32(0, 0, 0, 110), rounding, 1.0f, 0);
  d->AddRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f),
             C32(255, 255, 255, 44), (std::max)(0.0f, rounding - 1.0f), 1.0f, 0);

  // 2. Bisel Especular Cenital Apple curvo (centro brillante, caida en esquinas)
  const float cut = Visual::BevelCut(rounding);
  if (p1.x - p0.x > cut * 2.0f) {
    const float cx0 = p0.x + cut, cx1 = p1.x - cut;
    const float q = (cx1 - cx0) * 0.22f;
    d->AddLine(ImVec2(cx0, p0.y + 0.5f), ImVec2(cx0 + q, p0.y + 0.5f),
               C32(255, 255, 255, 42), 1.0f);
    d->AddLine(ImVec2(cx0 + q, p0.y + 0.5f), ImVec2(cx1 - q, p0.y + 0.5f),
               C32(255, 255, 255, 120), 1.0f);
    d->AddLine(ImVec2(cx1 - q, p0.y + 0.5f), ImVec2(cx1, p0.y + 0.5f),
               C32(255, 255, 255, 42), 1.0f);
    // Sombra interior superior
    d->AddLine(ImVec2(cx0 + 1.0f, p0.y + 1.5f), ImVec2(cx1 - 1.0f, p0.y + 1.5f),
               C32(0, 0, 0, 26), 1.0f);
    // Difusión suave
    d->AddLine(ImVec2(p0.x + cut + 3.0f, p0.y + 2.5f), ImVec2(p1.x - cut - 3.0f, p0.y + 2.5f),
               C32(255, 255, 255, 22), 1.0f);
    // Micro-rebote inferior
    d->AddLine(ImVec2(p0.x + cut, p1.y - 0.5f), ImVec2(p1.x - cut, p1.y - 0.5f),
               C32(255, 255, 255, 16), 1.0f);
  }
}

// ---------------------------------------------------------------------------
// Cierre animado del menú: cuando menuOpen pasa a false, el render hook sigue
// llamando a DrawMenu/DrawMenuBackdrop unos frames para fundir TODAS las
// superficies juntas (antes el menú desaparecía de golpe).
// ---------------------------------------------------------------------------
static float s_menuFade = 1.0f;   // 1 = menú visible, 0 = cerrado
bool MenuFadeActive() { return s_menuFade > 0.012f; }

// ---------------------------------------------------------------------------
// Telón de Fondo: blur profundo + scrim oscuro uniforme. Sin decoraciones.
// Dibujado ANTES del HUD para que el menu quede nitido encima.
// ---------------------------------------------------------------------------
// Icono de los botones del dock. Por defecto: blanco en reposo y la tinta del
// color de accion en hover. Con un relleno CLARO (el celeste de marca) el
// blanco no leeria sobre la barra: NAV_INK_REST/NAV_INK_HOVER ya vienen
// calculados para ese caso en RefreshNavFamily.
static inline ImU32 HoverIconCol(float he, float fade) {
  const int ir0 = (int)((NAV_INK_REST >> IM_COL32_R_SHIFT) & 0xFF);
  const int ig0 = (int)((NAV_INK_REST >> IM_COL32_G_SHIFT) & 0xFF);
  const int ib0 = (int)((NAV_INK_REST >> IM_COL32_B_SHIFT) & 0xFF);
  const int ir1 = (int)((NAV_INK_HOVER >> IM_COL32_R_SHIFT) & 0xFF);
  const int ig1 = (int)((NAV_INK_HOVER >> IM_COL32_G_SHIFT) & 0xFF);
  const int ib1 = (int)((NAV_INK_HOVER >> IM_COL32_B_SHIFT) & 0xFF);
  const int r = (int)((float)ir0 + ((float)ir1 - (float)ir0) * he);
  const int g = (int)((float)ig0 + ((float)ig1 - (float)ig0) * he);
  const int b = (int)((float)ib0 + ((float)ib1 - (float)ib0) * he);
  return FadeCol(IM_COL32(r, g, b, 255), fade);
}

// Dibuja un .nav-item rojo del v8 (sombra + base + shade + velo + borde + inset).
// En hover el rojo brilla (velo fuerte + halo rojo + filo delgado brillante).
static void DrawRedNavItem(ImDrawList* d, ImVec2 b0, ImVec2 b1, float he, float fade) {
  // Implementacion unica en VisualSystem: el HUD (encabezado de las
  // notificaciones) dibuja exactamente la misma barra de accion.
  Visual::DrawActionBar(d, b0, b1, g_visualTheme, he, fade, 7.0f);
}

// Icono FA GIrado 14->0 a la derecha, drop-shadow y halo (fallback manual si no
// hay fuente FA). El halo usa glowK: en hover es he, en la opcion elegida es
// 1 fijo para que brille siempre.
// `tint` (opcional, 0 = sin tinte): pinta el glifo con ese color EN VEZ del
// color de icono del tema. Lo usa el boton de una lista en mantenimiento para
// salirse del acento y avisar con ambar. El halo y la sombra no cambian.
static void DrawDockGlyph(ImDrawList* d, ImWchar fa, void (*fallback)(ImDrawList*, ImVec2, float, ImU32),
                          ImVec2 c, float px, float he, float glowK, float fade, ImU32 tint = 0) {
  if (!d) return;
  const float rot = ICON_ROT_NAV * (1.0f - he);   // girado en reposo, recto en hover
  const ImU32 ink = tint ? FadeCol(tint, fade) : HoverIconCol(he, fade);
  if (g_iconFont) {
    if (glowK > 0.01f) {
      DrawFontIcon(d, g_iconFont, fa, c, px + 7.0f,
                   FadeCol(C32(255, 255, 255, (int)(24 * glowK)), fade), rot);
      DrawFontIcon(d, g_iconFont, fa, c, px + 3.5f,
                   FadeCol(C32(255, 255, 255, (int)(38 * glowK)), fade), rot);
    }
    DrawFontIcon(d, g_iconFont, fa, ImVec2(c.x, c.y + 1.0f), px, FadeCol(C32(0, 0, 0, 46), fade), rot);
    DrawFontIcon(d, g_iconFont, fa, c, px, ink, rot);
  } else if (fallback) {
    if (glowK > 0.01f) fallback(d, c, px + 5.0f, FadeCol(C32(255, 255, 255, (int)(30 * glowK)), fade));
    fallback(d, ImVec2(c.x, c.y + 1.0f), px, FadeCol(C32(0, 0, 0, 46), fade));
    fallback(d, c, px, ink);
  }
}

// Texto estilo sticker: relleno + outline de radio r (8*r vecinos) +
// doble pasada de relleno para mas peso.
// El OUTLINE se resuelve con Visual::OutlineFor: en oscuro es el negro del
// diseno; en claro es el CONTRARIO del relleno (texto blanco sobre una barra de
// accion -> contorno oscuro, tinta oscura sobre papel -> contorno claro).
static void DrawOutlinedText(ImDrawList* d, ImVec2 pos, const char* text, ImU32 fill, ImU32 outline, int r = 1) {
  if (!d || !text) return;
  if (r < 1) r = 1;
  if (r > 2) r = 2;
  const ImU32 edge = Visual::OutlineFor(fill, outline);
  for (int oy = -r; oy <= r; oy++) {
    for (int ox = -r; ox <= r; ox++) {
      if (!ox && !oy) continue;
      d->AddText(ImVec2(pos.x + (float)ox, pos.y + (float)oy), edge, text);
    }
  }
  d->AddText(pos, fill, text);
  d->AddText(ImVec2(pos.x + 1.0f, pos.y), fill, text);
}

// Ancho de texto con letter-spacing (titulos ASCII: un byte por char).
static float CalcTrackedWidth(const char* text, float tracking) {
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

// Sticker con letter-spacing: char por char con tracking + outline.
// Mismo tratamiento de outline que DrawOutlinedText (el contrario del relleno).
static void DrawTrackedOutlinedText(ImDrawList* d, ImVec2 pos, const char* text,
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

// .nav-tooltip del v8: capsula negra 26px r5 + flecha, label bold.
// cx = centro X del boton, topY = borde superior de su shell.
static void DrawV8Tooltip(ImDrawList* bgd, float cx, float topY, const char* label, float he, float fade) {
  if (!bgd || !label) return;
  if (g_boldFont) ImGui::PushFont(g_boldFont);
  ImVec2 tSz = ImGui::CalcTextSize(label);
  const float tipW = (std::max)(77.0f, tSz.x + 18.0f);
  const float tipH = 26.0f;
  const float slideY = (1.0f - he) * 3.0f;
  ImVec2 tipPos(cx - tipW * 0.5f, topY - tipH - 10.0f + slideY);
  ImVec2 tipMax(tipPos.x + tipW, tipPos.y + tipH);
  Visual::OuterGlow(bgd, tipPos, tipMax, 5.0f, FadeCol(C32(0, 0, 0, 140), fade), 1.0f, 5.0f);
  bgd->AddRectFilled(tipPos, tipMax, FadeCol(C32(13, 13, 13, 240), fade), 5.0f);
  bgd->AddRect(tipPos, tipMax, FadeCol(C32(255, 255, 255, 18), fade), 5.0f, 1.0f, 0);
  {
    const float tipCut = Visual::BevelCut(5.0f);
    bgd->AddLine(ImVec2(tipPos.x + tipCut, tipPos.y + 0.5f), ImVec2(tipMax.x - tipCut, tipPos.y + 0.5f),
                 FadeCol(C32(255, 255, 255, 9), fade), 1.0f);
  }
  // Flecha: diamante 8px rotado 45deg (triangulo visible hacia abajo).
  bgd->AddTriangleFilled(ImVec2(cx - 5.0f, tipMax.y - 1.0f), ImVec2(cx + 5.0f, tipMax.y - 1.0f),
                         ImVec2(cx, tipMax.y + 4.0f), FadeCol(C32(13, 13, 13, 240), fade));
  bgd->AddText(ImVec2(cx - tSz.x * 0.5f, tipPos.y + (tipH - tSz.y) * 0.5f),
               FadeCol(C32(233, 233, 233, (int)(255 * (0.35f + 0.65f * he))), fade), label);
  if (g_boldFont) ImGui::PopFont();
}

// ---------------------------------------------------------------------------
// MODAL DE AJUSTES (rediseño 2026-09-18): SIN vidrio, con el lenguaje del navbar
// y de las listas desplegables (placa solida + cabecera de lista con watermark
// girado). Cuatro secciones en el sidebar (HUD / Interfaz / Audio / Sistema) y
// contenido con diversidad REAL de controles: switches, dropdowns, grupos de
// botones, sliders y filas de accion. Incluye el slider del volumen de las
// interacciones (Settings::uiSoundVolume) con prueba de cada efecto.
// ---------------------------------------------------------------------------
static void DrawSettingsModal(Settings& s, ImVec2 disp, ImDrawList* bgDraw, float dt) {
  // ACOGIDA: cuando el Module Manager tiene activa la pagina de Ajustes, esta UI
  // se dibuja DENTRO de su tarjeta de contenido (sin telon, sin placa propia y
  // sin sombra): la superficie la pone el gestor.
  const bool hosted = (g_showModuleManager && s_mmPage == MmPageSettings && s_mmHostReady);
  const float se = hosted
                       ? 1.0f
                       : Smooth01(EaseAppear("settings_modal", g_showSettingsModal, dt, 6.0f, 9.0f));
  if (se <= 0.001f) return;

  static int s_setSection = 0;   // 0=HUD 1=Interfaz 2=Audio 3=Sistema
  const float mW = hosted ? s_mmHostSize.x : (std::min)(800.0f, disp.x - 80.0f);
  const float mH = hosted ? s_mmHostSize.y : (std::min)(540.0f, disp.y - 90.0f);
  const ImVec2 mPos = hosted ? s_mmHostPos
                             : ImVec2((disp.x - mW) * 0.5f, (disp.y - mH) * 0.5f + (1.0f - se) * 20.0f);

  // ---- Telon (SOLO sin acoger): oscurece todo y cierra al hacer clic fuera ----
  if (!hosted) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(disp);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    if (ImGui::Begin("##settings_scrim", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                       ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                       ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus)) {
      // El oscurecido va a la lista de FONDO (detras de todas las ventanas) y se
      // atenua con el progreso, igual que el telon del menu; esta ventana solo
      // existe para capturar el clic fuera del modal.
      bgDraw->AddRectFilled(ImVec2(0, 0), disp, FadeCol(IM_COL32(6, 9, 13, 140), se));
      // Sombra del modal en el telon (esquinas limpias fuera del clip del modal).
      bgDraw->AddRectFilled(ImVec2(mPos.x, mPos.y + 3.0f), ImVec2(mPos.x + mW, mPos.y + mH + 6.0f),
                            FadeCol(C32(0, 0, 0, 45), se), 18.0f);
      if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered()) {
        g_showSettingsModal = false;
        Sound::Play(Sound::Kind::Close);
        RestoreSavedOpenState();
      }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
  }

  // ---- Modal ----
  ImGui::SetNextWindowPos(mPos);
  ImGui::SetNextWindowSize(ImVec2(mW, mH));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
  if (ImGui::Begin("##settings_modal", &g_showSettingsModal,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground)) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const int vtxStart = d->VtxBuffer.Size;
    if (se < 0.999f) ImGui::BeginDisabled(true);
    const ImVec2 p0 = ImGui::GetWindowPos();
    const ImVec2 p1(p0.x + mW, p0.y + mH);

    // ---------- 0. Superficie: la placa propia solo se pinta cuando NO la acoge
    //          el gestor (acogida, la superficie es la tarjeta del Module Manager).
    const float round = hosted ? 10.0f : 18.0f;
    if (!hosted) {
      Visual::OuterGlow(ImGui::GetBackgroundDrawList(), p0, p1, 14.0f,
                        FadeCol(C32(0, 0, 0, 158), se), 1.0f, 12.0f);
      d->AddRectFilled(p0, p1, C32(8, 8, 8, 214), round);
    }

    const float kHeadH = 48.0f;
    const float kSideW = 196.0f;
    const float kPad = 20.0f;
    const ImU32 TXT = C32(255, 255, 255, 255);
    const ImU32 SUB = C32(166, 172, 182, 255);
    const ImU32 DIM = C32(110, 116, 124, 255);
    const ImU32 LINE_COL = C32(255, 255, 255, 16);

    // ---------- 1. Cabecera = encabezado de las listas ----------
    {
      const ImVec2 h0(p0.x, p0.y);
      const ImVec2 h1(p1.x, p0.y + kHeadH);
      d->AddRectFilled(h0, h1, C32(8, 8, 8, 205), round, ImDrawFlags_RoundCornersTop);

      const ImVec2 rb0(h0.x + 5.0f, h0.y + 6.0f);
      const ImVec2 rb1(h1.x - 5.0f, h0.y + 6.0f + 36.0f);
      DrawRedNavItem(d, rb0, rb1, 0.0f, 1.0f);

      // Watermark FA de engranaje: girado unos grados a la derecha y recortado.
      {
        const ImVec2 wmC(rb1.x - 34.0f, (rb0.y + rb1.y) * 0.5f);
        d->PushClipRect(rb0, rb1, true);
        if (g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf013, wmC, 46.0f,
                                     C32(255, 255, 255, 96), ICON_ROT_MARK);
        else DrawIconSettings(d, wmC, 38.0f, C32(255, 255, 255, 96));
        d->PopClipRect();
      }

      // Migaja a la izquierda del boton rojo (mono, discreta). La version sale
      // de Stats::kVersion (fuente unica, igual que el HUD y la barra superior).
      if (g_monoFont) ImGui::PushFont(g_monoFont);
      {
        char crumb[32];
        snprintf(crumb, sizeof(crumb), "CLOUD CLIENT v%s", Stats::kVersion);
        d->AddText(ImVec2(rb0.x + 14.0f, rb0.y + (36.0f - ImGui::GetTextLineHeight()) * 0.5f),
                   C32(255, 255, 255, 150), crumb);
      }
      if (g_monoFont) ImGui::PopFont();

      // Titulo centrado (Changa One italic, tracking + outline).
      ImFont* headFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : g_titleFont);
      if (headFont) ImGui::PushFont(headFont);
      {
        const char* up = T("AJUSTES");
        const float tw = CalcTrackedWidth(up, 0.5f);
        const float ty = rb0.y + (rb1.y - rb0.y - ImGui::GetTextLineHeight()) * 0.5f;
        DrawTrackedOutlinedText(d, ImVec2(rb0.x + (rb1.x - rb0.x - tw) * 0.5f, ty), up,
                                C32(255, 255, 255, 255), C32(10, 4, 6, 230), 2, 0.5f);
      }
      if (headFont) ImGui::PopFont();

      d->AddLine(ImVec2(p0.x, p0.y + kHeadH), ImVec2(p1.x, p0.y + kHeadH), LINE_COL, 1.0f);
    }

// ---------- 2. Sidebar (SECCIONES) ----------
    {
      const float sx0 = p0.x, sy0 = p0.y + kHeadH;
      const float sx1 = p0.x + kSideW;
      d->AddLine(ImVec2(sx1, sy0), ImVec2(sx1, p1.y), LINE_COL, 1.0f);

      if (g_smallFont) ImGui::PushFont(g_smallFont);
      d->AddText(ImVec2(sx0 + 18.0f, sy0 + 16.0f), DIM, T("SECCIONES"));
      if (g_smallFont) ImGui::PopFont();

      // Watermark de cada fila: icono a la derecha, girado a la derecha (-20 ya
      // no: ahora es un GIRO real de ICON_ROT_MARK) y mas grande que la fila,
      // recortado por su encuadre.
      auto setSideGlyph = [&](ImVec2 gr0, ImVec2 gr1, ImWchar fa,
                              void (*fb)(ImDrawList*, ImVec2, float, ImU32), ImU32 col) {
        const ImVec2 wc(gr1.x - 26.0f, (gr0.y + gr1.y) * 0.5f);
        d->PushClipRect(gr0, gr1, true);
        if (g_iconFont) DrawFontIcon(d, g_iconFont, fa, wc, 44.0f, col, ICON_ROT_MARK);
        else if (fb) fb(d, wc, 36.0f, col);
        d->PopClipRect();
      };

      const char* secLabels[5] = { "HUD", "Interfaz", "Audio", "Sistema", "Arraylist" };
      const char* secSubs[5] = { T("elementos en pantalla"), T("aspecto y efectos"),
                                 T("sonidos de interaccion"), T("menu y acciones"),
                                 T("escala, orden y estilo") };
      const ImWchar secFa[5] = { (ImWchar)0xf06e, (ImWchar)0xf53f, (ImWchar)0xf028,
                                 (ImWchar)0xf013, (ImWchar)0xf0c9 };
      static void (*secFb[5])(ImDrawList*, ImVec2, float, ImU32) =
        { DrawIconEye, DrawIconThemeStudio, DrawIconVolume, DrawIconSettings, DrawIconSort };

      for (int i = 0; i < 5; i++) {
        const ImVec2 r0(sx0 + 10.0f, sy0 + 34.0f + (float)i * 46.0f);
        const ImVec2 r1(sx1 - 10.0f, sy0 + 72.0f + (float)i * 46.0f);
        const bool act = (s_setSection == i);
        const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
        char sid[24];
        snprintf(sid, sizeof(sid), "setsec%d", i);
        float& ph = HoverAnim(sid);
        EaseHover(ph, hov, dt);
        if (hov) Sound::Hover(sid);
        const float he = Smooth01(ph);

        if (act) {
          DrawRedNavItem(d, r0, r1, he, 1.0f);
          setSideGlyph(r0, r1, secFa[i], secFb[i], Visual::OnNav(IM_COL32(255, 255, 255, 118)));
          if (g_boldFont) ImGui::PushFont(g_boldFont);
          d->AddText(ImVec2(r0.x + 16.0f, r0.y + 8.0f), C32(0, 0, 0, 130), secLabels[i]);
          d->AddText(ImVec2(r0.x + 15.0f, r0.y + 7.0f),
                     Visual::OnNav(IM_COL32(255, 255, 255, 255)), secLabels[i]);
          if (g_boldFont) ImGui::PopFont();
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(r0.x + 16.0f, r0.y + 25.0f),
                     Visual::OnNav(IM_COL32(255, 255, 255, 190)), secSubs[i]);
          if (g_smallFont) ImGui::PopFont();
        } else {
          d->AddRectFilled(r0, r1, hov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
          d->AddRect(r0, r1, hov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
          setSideGlyph(r0, r1, secFa[i], secFb[i], C32(255, 255, 255, hov ? 122 : 66));
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          d->AddText(ImVec2(r0.x + 15.0f, r0.y + 7.0f), hov ? SUB_LABEL_HOV : SUB_LABEL, secLabels[i]);
          if (g_bodyFont) ImGui::PopFont();
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(r0.x + 15.0f, r0.y + 25.0f), SUB_MUTED, secSubs[i]);
          if (g_smallFont) ImGui::PopFont();
        }

        if (hov && ImGui::IsMouseClicked(0) && !act) {
          s_setSection = i;
          Sound::Play(Sound::Kind::Click);
        }
      }

      // Pista inferior del sidebar (estado real de la sesion).
      {
        const float by = p1.y - 76.0f;
        d->AddLine(ImVec2(sx0 + 10.0f, by - 14.0f), ImVec2(sx1 - 10.0f, by - 14.0f), LINE_COL, 1.0f);
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        char info[96];
        snprintf(info, sizeof(info), "perfil: %s", s.activeProfile.empty() ? "ninguno" : s.activeProfile.c_str());
        d->AddText(ImVec2(sx0 + 10.0f, by), DIM, info);
        snprintf(info, sizeof(info), T("sonidos: %s"), s.uiSounds ? "on" : "off");
        d->AddText(ImVec2(sx0 + 10.0f, by + 16.0f), DIM, info);
        d->AddText(ImVec2(sx0 + 10.0f, by + 32.0f), DIM, T("ESC cierra este modal"));
        if (g_monoFont) ImGui::PopFont();
      }
    }

// ---------- 3. Contenido ----------
    // El cuerpo vive en una child con SCROLL propio (barra fina de 4px a la
    // derecha, como las listas del Config Manager). Antes el contenido se salia
    // por abajo del modal y los ultimos controles de una seccion larga (la de
    // Arraylist, con 13 ajustes) quedaban inalcanzables: sin barra y sin rueda.
    // Al ser una child de ImGui, el recorte y el hit-test los lleva ImGui: un
    // control que queda fuera de la vista (scrolleado) ni se dibuja ni captura
    // clics, aunque su Y siga calculandose igual.
    {
      const float bodyTop = p0.y + kHeadH + 8.0f;
      const float bodyH = (std::max)(120.0f, (p1.y - 40.0f) - bodyTop - 8.0f);
      ImGui::SetCursorScreenPos(ImVec2(p0.x + kSideW + 4.0f, bodyTop));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, C32(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, C32(255, 255, 255, 44));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, C32(255, 255, 255, 70));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, C32(255, 255, 255, 95));
      ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 4.0f);
      // OJO: una child de ImGui tiene SU PROPIO draw list y es el que ImGui
      // recorta a su rect. Por eso el cuerpo se dibuja con la lista de la child
      // (`d = GetWindowDrawList()`), no con la del modal: con la del modal el
      // contenido no se recortaba y al scrollear se veia por encima del
      // encabezado (arriba) y del pie (abajo). Al salir del cuerpo se restaura
      // para el pie y el contorno.
      ImDrawList* dModal = d;
      const bool bodyOpen = ImGui::BeginChild("##settings_body",
                                              ImVec2(mW - kSideW - 8.0f, bodyH), false,
                                              s_dropOpenId.empty()
                                                ? ImGuiWindowFlags_NoBackground
                                                : (ImGuiWindowFlags_NoBackground |
                                                   ImGuiWindowFlags_NoScrollWithMouse));
      if (bodyOpen) {
      d = ImGui::GetWindowDrawList();
      // Origen del CONTENIDO: GetCursorScreenPos ya incluye el scroll de la
      // child, asi que todas las Y de las dos columnas se desplazan solas.
      const ImVec2 bo = ImGui::GetCursorScreenPos();
      const float cx0 = bo.x + kPad - 4.0f;
      const float cx1 = p1.x - kPad;
      const float cw = cx1 - cx0;
      const float colGap = 14.0f;
      const float colW = (cw - colGap) * 0.5f;
      const float ax = cx0, bx = cx0 + colW + colGap;
      float cy = bo.y + 6.0f;

      const int sec = s_setSection;
      const char* secTitles[5] = { T("Elementos en pantalla"), T("Aspecto y efectos"),
                                   T("Sonidos de interaccion"), T("Menu y acciones"),
                                   T("Arraylist (modulos activos)") };
      const char* secDescs[5] = { T("Activa o apaga cada capa del overlay del cliente."),
                                  T("Tema, curvatura, halos y efectos del fondo del menu."),
                                  T("Volumen, presets y prueba de cada efecto del cliente."),
                                  T("Tecla y modo de apertura, perfil activo y mantenimiento."),
                                  T("Escala, orden, alineacion y estilo del arraylist del HUD.") };
      const ImWchar secTitleFa[5] = { (ImWchar)0xf06e, (ImWchar)0xf53f, (ImWchar)0xf028,
                                      (ImWchar)0xf013, (ImWchar)0xf0c9 };
      static void (*secTitleFb[5])(ImDrawList*, ImVec2, float, ImU32) =
        { DrawIconEye, DrawIconThemeStudio, DrawIconVolume, DrawIconSettings, DrawIconSort };

      // Encabezado de seccion = encabezado de las listas (placa + watermark).
      {
        const ImVec2 t0(cx0, cy), t1(cx1, cy + 34.0f);
        d->AddRectFilled(t0, t1, C32(8, 8, 8, 205), 7.0f);
        d->AddRect(t0, t1, SUB_EDGE, 7.0f, 1.0f, 0);
        {
          const ImVec2 wc(t1.x - 26.0f, (t0.y + t1.y) * 0.5f);
          d->PushClipRect(t0, t1, true);
          if (g_iconFont) DrawFontIcon(d, g_iconFont, secTitleFa[sec], wc, 42.0f,
                                       C32(255, 255, 255, 52), ICON_ROT_MARK);
          else secTitleFb[sec](d, wc, 34.0f, C32(255, 255, 255, 52));
          d->PopClipRect();
        }
        if (g_boldFont) ImGui::PushFont(g_boldFont);
        {
          const ImVec2 ts = ImGui::CalcTextSize(secTitles[sec]);
          d->AddText(ImVec2(t0.x + 16.0f, (t0.y + t1.y - ts.y) * 0.5f), TXT, secTitles[sec]);
        }
        if (g_boldFont) ImGui::PopFont();
        cy += 42.0f;
      }
      if (g_smallFont) ImGui::PushFont(g_smallFont);
      d->AddText(ImVec2(cx0, cy), SUB_MUTED, secDescs[sec]);
      if (g_smallFont) ImGui::PopFont();
      cy += 26.0f;

      float ay = cy, by = cy;

      // --- Helpers de colocacion: los widgets del sistema avanzan el cursor y
      //     devuelven la Y siguiente, asi las dos columnas fluyen solas.
      auto putSwitch = [&](float x, float& y, float w, const char* id, const char* label,
                           const char* help, bool* pVal) {
        const float rh = help ? 42.0f : 34.0f;
        const ImVec2 r0(x, y), r1(x + w, y + rh);
        const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
        char hid[64];
        snprintf(hid, sizeof(hid), "set_sw_%s", id);
        float& ph = HoverAnim(hid);
        EaseHover(ph, hov, dt);
        if (hov) Sound::Hover(hid);
        d->AddRectFilled(r0, r1, hov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
        d->AddRect(r0, r1, hov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
        if (g_bodyFont) ImGui::PushFont(g_bodyFont);
        d->AddText(ImVec2(r0.x + 12.0f, help ? r0.y + 6.0f
                                            : r0.y + (rh - ImGui::GetTextLineHeight()) * 0.5f),
                   hov ? SUB_LABEL_HOV : SUB_LABEL, label);
        if (g_bodyFont) ImGui::PopFont();
        if (help) {
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(r0.x + 12.0f, r0.y + 24.0f), SUB_MUTED, help);
          if (g_smallFont) ImGui::PopFont();
        }
        ImGui::SetCursorScreenPos(ImVec2(r1.x - 12.0f - 36.0f, r0.y + (rh - 21.0f) * 0.5f));
        CustomSwitch(id, pVal);
        y = y + rh + 7.0f;
      };

      auto putDropdown = [&](float x, float& y, float w, const char* id, const char* label,
                             int* pSel, const char* const items[], int n) -> bool {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushItemWidth(w);
        const bool ch = CustomDropdown(id, label, pSel, items, n);
        ImGui::PopItemWidth();
        y = ImGui::GetCursorScreenPos().y + 6.0f;
        return ch;
      };

      auto putSegment = [&](float x, float& y, float w, const char* id, const char* label,
                            int* pSel, const char* const items[], int n) -> bool {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushItemWidth(w);
        const bool ch = CustomSegmentedControl(id, label, pSel, items, n);
        ImGui::PopItemWidth();
        y = ImGui::GetCursorScreenPos().y + 6.0f;
        return ch;
      };

      auto putSlider = [&](float x, float& y, float w, const char* label, float* pVal,
                           float mn, float mx, float step, const char* unit) -> bool {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushItemWidth(w);
        const bool ch = CustomSliderCompact(label, pVal, mn, mx, step, unit);
        ImGui::PopItemWidth();
        y = ImGui::GetCursorScreenPos().y + 6.0f;
        return ch;
      };

      // --- Grupo de botones generico (chips de acciones rapidas): hasta 6
      //     chips, 3 por fila, dentro de una tarjeta con su etiqueta.
      auto chipRow = [&](float x, float& y, float w, const char* id, const char* title,
                         const char* const labels[], int n, auto onPick) {
        const float chH = 30.0f;
        const int perRow = (n > 3) ? 3 : n;
        const int rows = (n + perRow - 1) / perRow;
        const float chW = (w - 24.0f - (float)(perRow - 1) * 6.0f) / (float)perRow;
        const ImVec2 g0(x, y), g1(x + w, y + 22.0f + (float)rows * chH + (float)(rows - 1) * 6.0f + 8.0f);
        d->AddRectFilled(g0, g1, SUB_CARD, 7.0f);
        d->AddRect(g0, g1, SUB_EDGE, 7.0f, 1.0f, 0);
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(g0.x + 12.0f, g0.y + 6.0f), SUB_MUTED, title);
        if (g_smallFont) ImGui::PopFont();
        for (int i = 0; i < n; i++) {
          const int rr = i / perRow, cci = i % perRow;
          const ImVec2 b0(g0.x + 12.0f + (float)cci * (chW + 6.0f),
                          g0.y + 22.0f + (float)rr * (chH + 6.0f));
          const ImVec2 b1(b0.x + chW, b0.y + chH);
          char bid[40];
          snprintf(bid, sizeof(bid), "%s_%d", id, i);
          float& ph = HoverAnim(bid);
          const bool hov = ImGui::IsMouseHoveringRect(b0, b1);
          EaseHover(ph, hov, dt);
          if (hov) Sound::Hover(bid);
          d->AddRectFilled(b0, b1, hov ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
          d->AddRect(b0, b1, hov ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          {
            const ImVec2 ts = ImGui::CalcTextSize(labels[i]);
            d->AddText(ImVec2(b0.x + (chW - ts.x) * 0.5f, b0.y + (chH - ts.y) * 0.5f),
                       hov ? SUB_LABEL_HOV : SUB_LABEL, labels[i]);
          }
          if (g_smallFont) ImGui::PopFont();
          if (hov && ImGui::IsMouseClicked(0)) onPick(i);
        }
        y = g1.y + 8.0f;
      };

      // --- Fila de accion: mini icono + etiqueta + ayuda + watermark girado ---
      auto putAction = [&](float x, float& y, float w, const char* id, const char* label,
                           const char* help, ImWchar fa,
                           void (*fb)(ImDrawList*, ImVec2, float, ImU32), bool danger, auto onPick) {
        const float rh = 44.0f;
        const ImVec2 r0(x, y), r1(x + w, y + rh);
        const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
        char hid[64];
        snprintf(hid, sizeof(hid), "set_act_%s", id);
        float& ph = HoverAnim(hid);
        EaseHover(ph, hov, dt);
        if (hov) Sound::Hover(hid);
        const float he = Smooth01(ph);
        d->AddRectFilled(r0, r1, danger ? FadeCol(DANGER_FILL, he)
                                        : (hov ? SUB_CARD_HOV : SUB_CARD), 7.0f);
        d->AddRect(r0, r1, danger ? FadeCol(DANGER_EDGE, he)
                                  : (hov ? SUB_EDGE_HOV : SUB_EDGE), 7.0f, 1.0f, 0);
        const ImU32 icol = danger ? FadeCol(DANGER_TEXT, (std::max)(he, 0.25f))
                                  : (hov ? TXT : SUB);
        const ImVec2 mic(r0.x + 20.0f, r0.y + rh * 0.5f);
        if (g_iconFont) DrawFontIcon(d, g_iconFont, fa, mic, 15.0f, icol, 0.0f);
        else if (fb) fb(d, mic, 14.0f, icol);
        {
          const ImVec2 wc(r1.x - 26.0f, r0.y + rh * 0.5f);
          d->PushClipRect(r0, r1, true);
          if (g_iconFont) DrawFontIcon(d, g_iconFont, fa, wc, 54.0f,
                                       C32(255, 255, 255, hov ? 40 : 22), ICON_ROT_MARK);
          else if (fb) fb(d, wc, 36.0f, C32(255, 255, 255, 24));
          d->PopClipRect();
        }
        if (g_bodyFont) ImGui::PushFont(g_bodyFont);
        d->AddText(ImVec2(r0.x + 38.0f, r0.y + 7.0f),
                   danger ? DANGER_TEXT : (hov ? SUB_LABEL_HOV : SUB_LABEL), label);
        if (g_bodyFont) ImGui::PopFont();
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(r0.x + 38.0f, r0.y + 24.0f), SUB_MUTED, help);
        if (g_smallFont) ImGui::PopFont();
        if (hov && ImGui::IsMouseClicked(0)) onPick();
        y = y + rh + 6.0f;
      };

      // ---------------------------------------------------------------- HUD
      if (sec == 0) {
        putSwitch(ax, ay, colW, "set_hud_wm",  "Watermark",      T("marca de agua del cliente"), &s.hudWatermark);
        putSwitch(ax, ay, colW, "set_hud_al",  "ArrayList",      T("lista de modulos activos"),  &s.hudArrayList);
        putSwitch(ax, ay, colW, "set_hud_ks",  "Keystrokes",     T("teclas WASD y raton"),       &s.hudKeystrokes);
        putSwitch(ax, ay, colW, "set_hud_inf", "Info",           T("FPS, ping y coordenadas"),   &s.hudInfo);
        putSwitch(ax, ay, colW, "set_hud_mov", T("Mover HUD"),      T("arrastra las placas con el ratón"), &s.hudMovable);
        putSwitch(ax, ay, colW, "set_hud_tst", "Notificaciones", T("avisos de los modulos"),     &s.hudToasts);
        putAction(ax, ay, colW, "set_hud_dinotif",
                  s.notificationMode == 1 ? "Dynamic Island" : T("Notificaciones normales"),
                  s.notificationMode == 1 ? T("click para abrir ajustes de la isla") : T("click para activar Dynamic Island"),
                  (ImWchar)0xf0f3, Render::DynamicIsland::DrawIconBell, false, [&]() {
                    if (s.notificationMode == 0) {
                      s.notificationMode = 1;
                      HUD::Notify("Dynamic Island", T("Isla dinámica activada"), 2.0f, HUD::ToastKind::Success);
                    }
                    Render::DynamicIsland::OpenConfig();
                  });

        const char* hudPresets[3] = { T("Todo"), T("Minimo"), "Nada" };
        chipRow(bx, by, colW, "set_hudpreset", T("PRESETS DEL HUD"), hudPresets, 3, [&](int i) {
          if (i == 0) {
            s.hudWatermark = s.hudArrayList = s.hudKeystrokes = s.hudInfo = s.hudToasts = true;
          } else if (i == 1) {
            s.hudWatermark = true;  s.hudArrayList = true;
            s.hudKeystrokes = false; s.hudInfo = true; s.hudToasts = true;
          } else {
            s.hudWatermark = s.hudArrayList = s.hudKeystrokes = s.hudInfo = s.hudToasts = false;
          }
          Sound::Play(Sound::Kind::Toggle);
        });

        // Tarjeta de estado real del overlay (mono, sin datos inventados).
        {
          const ImVec2 i0(bx, by), i1(bx + colW, by + 74.0f);
          d->AddRectFilled(i0, i1, SUB_CARD, 7.0f);
          d->AddRect(i0, i1, SUB_EDGE, 7.0f, 1.0f, 0);
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          char l[4][48];
          snprintf(l[0], sizeof(l[0]), "watermark    %s", s.hudWatermark ? "visible" : "oculto");
          snprintf(l[1], sizeof(l[1]), "arraylist    %s", s.hudArrayList ? "visible" : "oculto");
          snprintf(l[2], sizeof(l[2]), "keystrokes   %s", s.hudKeystrokes ? "visible" : "oculto");
          snprintf(l[3], sizeof(l[3]), "info/toasts  %s / %s", s.hudInfo ? "on" : "off",
                   s.hudToasts ? "on" : "off");
          for (int i = 0; i < 4; i++) {
            d->AddText(ImVec2(i0.x + 12.0f, i0.y + 8.0f + (float)i * 16.0f), DIM, l[i]);
          }
          if (g_monoFont) ImGui::PopFont();
          by = i1.y + 8.0f;
        }
      }

// ------------------------------------------------------------ Interfaz
      if (sec == 1) {
        // ---- MODO CLARO / OSCURO (2026-09-27): la PRIMERA pieza de la seccion
        //      porque manda en todos los colores del cliente. Button Group con
        //      los iconos sol/luna del atlas Font Awesome.
        ImGui::SetCursorScreenPos(ImVec2(ax, ay));
        ImGui::PushItemWidth(colW);
        if (CustomAppearanceGroup("set_appearance", &s.themeMode, &s.themeDarkMode)) {
          const char* modeMsg = (s.themeMode == 2) ? T("Modo negro") : (s.themeMode == 1 ? T("Modo oscuro") : T("Modo claro"));
          HUD::Notify(modeMsg, T("apariencia del cliente actualizada"), 1.6f, HUD::ToastKind::Info);
        }
        ImGui::PopItemWidth();
        ay = ImGui::GetCursorScreenPos().y + 4.0f;

        const char* themeNames[9] = { "#07080a", "#101318", "#181c21", "#2a2f36", "#8d939c",
                                      "#b7bcc3", "#87dbfb", "#f1f4f5", "Personalizado" };
        putDropdown(ax, ay, colW, "set_theme", T("Tema base (acento)"), &s.themeBaseColor, themeNames, 9);

        int rnd = (s.windowRounding <= 5.0f) ? 0 : (s.windowRounding <= 11.0f ? 1 : 2);
        const char* rndNames[3] = { "Recta", "Media", T("Suave") };
        if (putSegment(ax, ay, colW, "set_round", T("Curvatura de ventanas"), &rnd, rndNames, 3)) {
          s.windowRounding = (rnd == 0) ? 4.0f : (rnd == 1 ? 8.0f : 16.0f);
        }

        putSlider(ax, ay, colW, "Glow", &s.glowIntensity, 0.0f, 100.0f, 1.0f, "%");
        putSlider(ax, ay, colW, "Desenfoque", &s.blurIntensity, 0.0f, 32.0f, 1.0f, "px");

        float glassPct = (std::max)(12.0f, (std::min)(90.0f, s.glassOpacity * 100.0f));
        if (putSlider(ax, ay, colW, "Opacidad", &glassPct, 12.0f, 90.0f, 1.0f, "%")) {
          s.glassOpacity = glassPct / 100.0f;
        }

        float shadowPct = (std::max)(0.0f, (std::min)(1.0f, s.glassShadowIntensity)) * 100.0f;
        if (putSlider(ax, ay, colW, "Sombra", &shadowPct, 0.0f, 100.0f, 1.0f, "%")) {
          s.glassShadowIntensity = shadowPct / 100.0f;
        }

        // Paginacion de las listas desplegables (OPCIONAL): a partir de 15 modulos
        // la lista se corta y aparece un pie con flechas (pagina n/N).
        putSwitch(ax, ay, colW, "set_catpag", T("Paginacion de listas"),
                  T("corta a 15 modulos por pagina"), &s.catPagination);

        // GESTOR CENTRAL DE MODULOS: BUTTON GROUP (antes un interruptor, que no
        // decia QUE se activaba). Elegir "Module Manager" desactiva las 6 listas
        // del ClickGUI y toda la gestion (activar, configurar y buscar) pasa por
        // el gestor, que se abre con el boton CLICKGUI del navbar y con CTRL+F.
        // Al ACTIVARLO el menu se cierra solo (el atajo vuelve a abrirlo con el
        // modo ya aplicado) pero NO se descarga el cliente: Minecraft sigue
        // abierto y el juego no se toca.
        ImGui::SetCursorScreenPos(ImVec2(ax, ay));
        ImGui::PushItemWidth(colW);
        if (CustomModuleManagerGroup("set_modmgr", &s.moduleManager)) {
          Config::Save(s);
          if (s.moduleManager) {
            g_showSettingsModal = false;   // el modal no puede sobrevivir al menu
            RestoreSavedOpenState();
            s.menuOpen = false;            // menu cerrado, cliente VIVO
            HUD::Notify("Module Manager", T("gestion central activada"), 2.5f,
                        HUD::ToastKind::Success);
          }
        }
        ImGui::PopItemWidth();
        ay = ImGui::GetCursorScreenPos().y + 4.0f;

        putSwitch(bx, by, colW, "set_uiglow",  "Halos",             T("resplandores de acento"),     &s.uiGlow);
        putSwitch(bx, by, colW, "set_uianim",  "Animaciones",       T("transiciones suaves"),        &s.uiAnimations);
        putSwitch(bx, by, colW, "set_reduce",  T("Reducir movimiento"), T("sin animaciones del HUD"),    &s.reduceMotion);
        putSwitch(bx, by, colW, "set_haze",    "Halo animado",      T("lavado de acento del fondo"), &s.animatedHaze);
        putSwitch(bx, by, colW, "set_bblur",   T("Blur de fondo"),     T("desenfoca el gameplay"),      &s.backgroundBlur);
        putSwitch(bx, by, colW, "set_bnoise",  T("Ruido de fondo"),    T("grano sutil sobre el telon"), &s.backgroundNoise);
        putSwitch(bx, by, colW, "set_rainbow", "Acento arcoiris",   "hue-rotate continuo",        &s.uiRainbow);

        // ---- Idioma de la interfaz: ingles por defecto, espanol opcional.
        //      Es el MISMO estado (Settings::uiLanguage) que el selector de
        //      Theme Studio > Accesibilidad: dos entradas, una sola verdad.
        {
          const char* langNames[2] = { "English", T("Español") };
          if (putDropdown(bx, by, colW, "set_lang", T("Idioma de la interfaz"), &s.uiLanguage,
                          langNames, 2)) {
            i18n::Lang() = (s.uiLanguage == 1) ? i18n::Language::Spanish : i18n::Language::English;
            Config::Save(s);
            Sound::Play(Sound::Kind::Toggle);
          }
        }
      }

      // --------------------------------------------------------------- Audio
      if (sec == 2) {
        putSwitch(ax, ay, colW, "set_snd", T("Sonidos de interaccion"),
                  T("hover, clics, modales y avisos"), &s.uiSounds);

        // Slider del VOLUMEN de las interacciones (porcentaje 0-100). El tic de
        // referencia se limita a ~1 cada 60 ms para no ametrallar al arrastrar.
        float volPct = s.uiSoundVolume * 100.0f;
        if (putSlider(ax, ay, colW, T("Volumen"), &volPct, 0.0f, 100.0f, 1.0f, "%")) {
          s.uiSoundVolume = (std::max)(0.0f, (std::min)(1.0f, volPct / 100.0f));
          Sound::SetVolume(s.uiSoundVolume);   // audible al instante
          static double s_volTickAt = 0.0;
          const double nowV = ImGui::GetTime();
          if (nowV - s_volTickAt > 0.06) {
            s_volTickAt = nowV;
            Sound::Play(Sound::Kind::Hover);
          }
        }

        // Presets de intensidad: mismo ajuste que el slider.
        int inten = (s.uiSoundVolume < 0.55f) ? 0 : (s.uiSoundVolume < 0.90f ? 1 : 2);
        const char* intenNames[3] = { T("Bajo"), T("Medio"), T("Alto") };
        if (putSegment(ax, ay, colW, "set_sndint", T("Intensidad"), &inten, intenNames, 3)) {
          s.uiSoundVolume = (inten == 0) ? 0.35f : (inten == 1 ? 0.75f : 1.0f);
          Sound::SetVolume(s.uiSoundVolume);
          Sound::Play(Sound::Kind::Toggle);
        }

        // Pack de sonidos: cambia el SINTETIZADOR (voz, frecuencia, duracion,
        // decaimiento y FX del pack), no solo el tono. 8 packs con caracter
        // propio; el desplegable los lista todos.
        const char* packNames[8] = { "Clasico", "Cristal", "Profundo", "Arcade",
                                     "Mecanico", "Marimba", "Espacial", "Digital" };
        int packSel = (std::max)(0, (std::min)(Sound::PackCount() - 1, s.soundPack));
        if (putDropdown(ax, ay, colW, "set_sndpack", T("Pack de sonidos"), &packSel,
                        packNames, (std::max)(1, (std::min)(8, Sound::PackCount())))) {
          s.soundPack = packSel;
          Sound::SetPack(packSel);
          // Referencia inmediata del nuevo pack (apertura).
          Sound::Play(Sound::Kind::Open);
        }

        // Prueba de cada efecto: grupo de 6 botones dentro de una tarjeta.
        const char* sndNames[6] = { "Hover", "Click", T("Abrir"), T("Cerrar"), "Toggle", "Aviso" };
        chipRow(bx, by, colW, "set_sndtest", T("PROBAR EFECTOS"), sndNames, 6, [&](int i) {
          static const Sound::Kind kk[6] = { Sound::Kind::Hover, Sound::Kind::Click, Sound::Kind::Open,
                                             Sound::Kind::Close, Sound::Kind::Toggle, Sound::Kind::Warn };
          Sound::Play(kk[i]);
        });

        // Medidor del volumen: 12 segmentos que reflejan el ajuste en vivo.
        {
          const ImVec2 m0c(bx, by), m1c(bx + colW, by + 54.0f);
          d->AddRectFilled(m0c, m1c, SUB_CARD, 7.0f);
          d->AddRect(m0c, m1c, SUB_EDGE, 7.0f, 1.0f, 0);
          const int segs = 12;
          const float gap = 4.0f;
          const float segW2 = (colW - 24.0f - gap * (float)(segs - 1)) / (float)segs;
          const float lvl = (std::max)(0.0f, (std::min)(1.0f, s.uiSoundVolume));
          const int lit = (int)ceilf(lvl * (float)segs);
          for (int i = 0; i < segs; i++) {
            const ImVec2 s0(bx + 12.0f + (float)i * (segW2 + gap), by + 10.0f);
            const ImVec2 s1(s0.x + segW2, s0.y + 12.0f);
            if (i < lit) {
              if (g_visualTheme.glow > 0.01f) {
                Visual::OuterGlow(d, s0, s1, 3.0f,
                                  WithA(SUB_RED, (int)(58 * g_visualTheme.glow)), 1.0f, 3.0f);
              }
              d->AddRectFilled(s0, s1, SUB_RED, 3.0f);
              d->AddRect(s0, s1, C32(0, 0, 0, 140), 3.0f, 1.0f, 0);
            } else {
              d->AddRectFilled(s0, s1, SUB_TRACK, 3.0f);
              d->AddRect(s0, s1, SUB_TRACK_EDGE, 3.0f, 1.0f, 0);
            }
          }
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          char l[64];
          snprintf(l, sizeof(l), T("volumen %d%%  -  sonidos %s"), (int)lroundf(lvl * 100.0f),
                   s.uiSounds ? T("activos") : T("silenciados"));
          d->AddText(ImVec2(bx + 12.0f, by + 30.0f), DIM, l);
          if (g_monoFont) ImGui::PopFont();
          by = m1c.y + 8.0f;
        }
      }

// ------------------------------------------------------------- Sistema
      if (sec == 3) {
        // Tecla de apertura del menu (dropdown con adaptador a menuKey).
        int keyIdx = (s.menuKey == VK_INSERT) ? 1 : 0;
        const char* keyNames[2] = { "RSHIFT", "INSERT" };
        if (putDropdown(ax, ay, colW, "set_menukey", T("Tecla de apertura"), &keyIdx, keyNames, 2)) {
          s.menuKey = (keyIdx == 1) ? VK_INSERT : VK_RSHIFT;
        }

        const char* openNames[2] = { T("Pulsacion"), T("Mantener 3s") };
        putSegment(ax, ay, colW, "set_openmode", T("Modo de apertura"), &s.menuOpenMode, openNames, 2);

        // Perfil activo: lista REAL de CloudClient/configs/*.json (cache 750 ms).
        {
          static std::vector<std::string> s_setProfCache;
          static double s_setProfNext = 0.0;
          const double nowP = ImGui::GetTime();
          if (nowP >= s_setProfNext) {
            s_setProfNext = nowP + 0.75;
            s_setProfCache = Profiles::List();
          }
          std::vector<const char*> items;
          items.push_back("Ninguno");
          for (const auto& n : s_setProfCache) items.push_back(n.c_str());
          int profIdx = 0;
          for (size_t i = 0; i < s_setProfCache.size(); i++) {
            if (s_setProfCache[i] == s.activeProfile) profIdx = (int)i + 1;
          }
          if (putDropdown(ax, ay, colW, "set_prof", T("Perfil activo"), &profIdx, items.data(),
                          (int)items.size())) {
            if (profIdx <= 0) {
              s.activeProfile.clear();
              Sound::Play(Sound::Kind::Click);
              HUD::Notify("Perfil", T("Sin perfil activo"), 2.0f);
            } else {
              const std::string nm = s_setProfCache[(size_t)profIdx - 1];
              if (Profiles::Load(nm, s)) {
                s.activeProfile = nm;
                s.menuOpen = true;
                s.menuKey = VK_RSHIFT;
                Sound::Play(Sound::Kind::Toggle);
                HUD::Notify("Perfil cargado", nm, 2.5f, HUD::ToastKind::Success);
              } else {
                Sound::Play(Sound::Kind::Warn);
                HUD::Notify(T("Error al cargar"), nm, 2.5f, HUD::ToastKind::Error);
              }
            }
          }
        }

        // Reposicionar las ventanas flotantes a su disposicion por defecto.
        putAction(ax, ay, colW, "relayout", T("Reposicionar ventanas"), T("vuelve a la disposicion inicial"),
                  (ImWchar)0xf5fd, DrawIconGrid, false, [&]() {
          g_windowLayoutsLoaded = false;   // fuerza a recalcular la disposicion
          s.visualLayoutRevision = 0;
          Sound::Play(Sound::Kind::Toggle);
          HUD::Notify(T("Ventanas"), T("Disposicion por defecto aplicada"), 2.0f);
        });

        // Tarjeta informativa del estado real del menu.
        {
          const ImVec2 i0(ax, ay), i1(ax + colW, ay + 56.0f);
          d->AddRectFilled(i0, i1, SUB_CARD, 7.0f);
          d->AddRect(i0, i1, SUB_EDGE, 7.0f, 1.0f, 0);
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          char l1[64], l2[64];
          snprintf(l1, sizeof(l1), T("tecla   %s"), s.menuKey == VK_INSERT ? "INSERT" : "RSHIFT");
          snprintf(l2, sizeof(l2), T("modo    %s"), s.menuOpenMode == 0 ? T("una pulsacion") : T("mantener 3s"));
          d->AddText(ImVec2(i0.x + 12.0f, i0.y + 10.0f), DIM, l1);
          d->AddText(ImVec2(i0.x + 12.0f, i0.y + 28.0f), DIM, l2);
          if (g_monoFont) ImGui::PopFont();
          ay = i1.y + 8.0f;
        }

        // Acciones reales (filas) en la columna derecha.
        putAction(bx, by, colW, "save", T("Guardar ahora"), "escribe cloudclient.cfg",
                  (ImWchar)0xf0c7, DrawIconCheck, false, [&]() {
          Config::Save(s);
          Sound::Play(Sound::Kind::Click);
          HUD::Notify(T("Config guardada"), "cloudclient.cfg", 2.5f, HUD::ToastKind::Success);
        });
        putAction(bx, by, colW, "defaults", T("Restaurar defaults"), T("vuelve todo al estado inicial"),
                  (ImWchar)0xf0e2, DrawIconReset, false, [&]() {
          const Settings::WindowLayout keep[9] = { s.clickGuiLayout, s.movementLayout, s.playerLayout,
            s.renderLayout, s.worldLayout, s.miscLayout, s.keybindLayout, s.profileLayout, s.themeLayout };
          const std::string keepUser = s.username;
          const float keepVol = s.uiSoundVolume;
          s = Settings{};
          s.clickGuiLayout = keep[0]; s.movementLayout = keep[1]; s.playerLayout = keep[2];
          s.renderLayout = keep[3]; s.worldLayout = keep[4]; s.miscLayout = keep[5];
          s.keybindLayout = keep[6]; s.profileLayout = keep[7]; s.themeLayout = keep[8];
          s.username = keepUser;
          s.uiSoundVolume = keepVol;
          s.activeProfile.clear();
          s.menuOpen = true;
          s.menuKey = VK_RSHIFT;
          Config::Save(s);
          Sound::Play(Sound::Kind::Warn);
          HUD::Notify(T("Valores por defecto"), T("Config restaurada a los valores de fabrica"));
        });
        putAction(bx, by, colW, "keybinds", T("Abrir Keybinds"), T("asignar teclas a los modulos"),
                  (ImWchar)0xf084, DrawIconKey, false, [&]() {
          if (hosted) {
            // ACOGIDA: en vez de abrir el modal de Keybinds, el gestor cambia de
            // pagina (los binds ya viven dentro, no en un modal aparte).
            s_mmPage = MmPageKeybinds;
            Sound::Play(Sound::Kind::Open);
            return;
          }
          g_showSettingsModal = false;
          SaveOpenStateAndCloseAll();
          g_showKeybindsModal = true;
          Sound::Play(Sound::Kind::Open);
        });
        putAction(bx, by, colW, "cfgmgr", "Config Manager", T("perfiles JSON y archivos de configuracion"),
                  (ImWchar)0xf0c2, DrawIconCloud, false, [&]() {
          if (hosted) {
            s_mmPage = MmPageConfigs;
            Sound::Play(Sound::Kind::Open);
            return;
          }
          g_showSettingsModal = false;
          SaveOpenStateAndCloseAll();
          g_showConfigManager = true;
          s_cfgSection = 0;
          Sound::Play(Sound::Kind::Open);
        });
        putAction(bx, by, colW, "unload", T("Descargar cliente"), T("descarga limpia de la DLL"),
                  (ImWchar)0xf011, DrawIconPower, true, [&]() {
          g_showSettingsModal = false;
          Sound::Play(Sound::Kind::Warn);
          HUD::Notify("Cloud Client", T("Descargando cliente... hasta pronto."), 3.0f);
          s.selfDestruct = true;
        });
      }
      // ------------------------------------------------------------ Arraylist
      // Rediseno 2026-09-19: escala, orden, alineacion, estilo y adorno del
      // arraylist del HUD. Todo persiste en cloudclient.cfg.
      if (sec == 4) {
        const char* alOrderNames[4] = { "Anchura", "A-Z", "Orden", "Categ." };
        putSegment(ax, ay, colW, "al_order", T("Orden de los modulos"), &s.alOrder, alOrderNames, 4);

        const char* alAlignNames[3] = { T("Derecha"), T("Izquierda"), T("Justif.") };
        putSegment(ax, ay, colW, "al_align", T("Alineacion del bloque"), &s.alAlign, alAlignNames, 3);

        const char* alStyleNames[2] = { T("Placa"), "Minimal" };
        putSegment(ax, ay, colW, "al_style", T("Estilo de fila"), &s.alStyle, alStyleNames, 2);

        putSlider(ax, ay, colW, "Escala", &s.alScale, 0.70f, 1.60f, 0.05f, "x");
        putSlider(ax, ay, colW, T("Alto de fila"), &s.alRowH, 14.0f, 34.0f, 1.0f, "px");
        putSlider(ax, ay, colW, "Separacion", &s.alGap, 0.0f, 10.0f, 1.0f, "px");
        putSlider(ax, ay, colW, T("Ancho minimo"), &s.alMinW, 70.0f, 200.0f, 1.0f, "px");

        float alOp = s.alOpacity * 100.0f;
        if (putSlider(bx, by, colW, T("Opacidad de la placa"), &alOp, 0.0f, 100.0f, 1.0f, "%")) {
          s.alOpacity = alOp / 100.0f;
        }

        putSwitch(bx, by, colW, "al_icon", T("Icono de categoria"), nullptr, &s.alIcon);
        putSwitch(bx, by, colW, "al_bar",  T("Barra de acento"),     nullptr, &s.alAccentBar);
        putSwitch(bx, by, colW, "al_theme", T("Colores del tema"), T("icono, texto y placa con el tema"), &s.alThemeColors);
        putSwitch(bx, by, colW, "al_shad", "Sombra",              nullptr, &s.alShadow);
        putSwitch(bx, by, colW, "al_bord", T("Borde y filo"),        nullptr, &s.alBorder);
        putSwitch(bx, by, colW, "al_cnt",  T("Contador ACTIVE"),     nullptr, &s.alCounter);
        putSwitch(bx, by, colW, "al_det",  T("Detalles del modulo"), T("estado junto al nombre (estilo Slinky)"), &s.hudAlDetails);

        // Presets: fijan orden + alineacion + estilo + metrica de una vez.
        const char* alPresets[4] = { "Silueta", T("Placas"), "Minimal", "Izqda" };
        chipRow(bx, by, colW, "al_presets", T("PRESETS DEL ARRAYLIST"), alPresets, 4, [&](int i) {
          if (i == 0) {          // silueta clasica escalonada (por anchura, derecha)
            s.alOrder = 0; s.alAlign = 0; s.alStyle = 0; s.alAccentBar = true;
            s.alIcon = true; s.alBorder = true; s.alShadow = true; s.alRowH = 21.0f;
            s.alGap = 2.0f; s.alMinW = 96.0f; s.alScale = 1.0f; s.alOpacity = 0.86f;
            s.alThemeColors = true;
          } else if (i == 1) {   // placas uniformes justificadas
            s.alOrder = 3; s.alAlign = 2; s.alStyle = 0; s.alAccentBar = true;
            s.alIcon = true; s.alBorder = true; s.alShadow = true; s.alRowH = 23.0f;
            s.alGap = 3.0f; s.alMinW = 128.0f; s.alScale = 1.0f; s.alOpacity = 0.90f;
            s.alThemeColors = true;
          } else if (i == 2) {   // minimal: solo texto con sombra
            s.alOrder = 1; s.alAlign = 0; s.alStyle = 1; s.alAccentBar = false;
            s.alIcon = false; s.alBorder = false; s.alShadow = false; s.alRowH = 19.0f;
            s.alGap = 0.0f; s.alMinW = 70.0f; s.alScale = 1.0f;
            s.alThemeColors = true;
          } else {               // columna a la izquierda
            s.alOrder = 0; s.alAlign = 1; s.alStyle = 0; s.alAccentBar = true;
            s.alIcon = true; s.alBorder = true; s.alShadow = true; s.alRowH = 21.0f;
            s.alGap = 2.0f; s.alMinW = 110.0f; s.alScale = 1.0f; s.alOpacity = 0.86f;
            s.alThemeColors = true;
          }
          Sound::Play(Sound::Kind::Toggle);
        });

        // Tarjeta de estado real (mono, sin datos inventados).
        {
          const ImVec2 i0(bx, by), i1(bx + colW, by + 58.0f);
          d->AddRectFilled(i0, i1, SUB_CARD, 7.0f);
          d->AddRect(i0, i1, SUB_EDGE, 7.0f, 1.0f, 0);
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          const char* ord[4] = { "anchura", "a-z", "orden", "categoria" };
          const char* ali[3] = { T("derecha"), T("izquierda"), T("justificada") };
          char l1[64], l2[64], l3[64];
          snprintf(l1, sizeof(l1), "orden     %s", ord[(std::max)(0, (std::min)(3, s.alOrder))]);
          snprintf(l2, sizeof(l2), T("alinear   %s"), ali[(std::max)(0, (std::min)(2, s.alAlign))]);
          snprintf(l3, sizeof(l3), "escala    %.2fx", (double)s.alScale);
          d->AddText(ImVec2(i0.x + 12.0f, i0.y + 8.0f), DIM, l1);
          d->AddText(ImVec2(i0.x + 12.0f, i0.y + 24.0f), DIM, l2);
          d->AddText(ImVec2(i0.x + 12.0f, i0.y + 40.0f), DIM, l3);
          if (g_monoFont) ImGui::PopFont();
        }
      }

      // El contenido manda: un Dummy al final garantiza que la ultima pieza
      // (aunque sea solo pintada, sin item) entre completa en el rango de
      // scroll, y que la barra llegue hasta abajo.
      ImGui::SetCursorScreenPos(ImVec2(bo.x, (std::max)(ay, by) + 10.0f));
      ImGui::Dummy(ImVec2(1.0f, 1.0f));
      // El modal se funde dos veces (FadeVertsFrom + FadeWindowDrawList) y el
      // cuerpo vive en SU propia lista (FindWindowByName no localiza una child:
      // su ID incluye el padre), asi que el cuerpo se funde aqui con el MISMO
      // factor neto (se*se) para no adelantarse al abrir ni quedarse al cerrar.
      if (se < 0.999f) FadeVertsFrom(d, 0, se * se);
      d = dModal;   // vuelve la lista del modal (pie y contorno)
      }   // fin del cuerpo con scroll
      ImGui::EndChild();
      ImGui::PopStyleVar();
      ImGui::PopStyleColor(4);

      // ---------- 4. Pie ----------
      {
        const float footY = p1.y - 40.0f;
        d->AddLine(ImVec2(p0.x + kSideW, footY), ImVec2(p1.x, footY), LINE_COL, 1.0f);
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        d->AddText(ImVec2(p0.x + kSideW + kPad, footY + (40.0f - ImGui::GetTextLineHeight()) * 0.5f),
                   DIM, T("los cambios se aplican al instante"));
        if (g_monoFont) ImGui::PopFont();

        // Boton secundario: chip de tarjeta oscura (el primario rojo vive en la
        // cabecera, como en el resto de modales).
        const ImVec2 c0(p1.x - kPad - 92.0f, footY + 7.0f), c1(p1.x - kPad, footY + 33.0f);
        const bool chov = ImGui::IsMouseHoveringRect(c0, c1);
        float& cph = HoverAnim("setclose");
        EaseHover(cph, chov, dt);
        if (chov) Sound::Hover("setclose");
        d->AddRectFilled(c0, c1, chov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
        d->AddRect(c0, c1, chov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
        if (g_bodyFont) ImGui::PushFont(g_bodyFont);
        {
          const ImVec2 ts = ImGui::CalcTextSize(T("Cerrar"));
          d->AddText(ImVec2(c0.x + (c1.x - c0.x - ts.x) * 0.5f, c0.y + (c1.y - c0.y - ts.y) * 0.5f),
                     chov ? SUB_LABEL_HOV : SUB_LABEL, T("Cerrar"));
        }
        if (g_bodyFont) ImGui::PopFont();
        if (chov && ImGui::IsMouseClicked(0)) {
          if (hosted) {
            s_mmPage = MmPageNone;   // acogida: "Cerrar" vuelve a la lista
            Sound::Play(Sound::Kind::Close);
          } else {
            g_showSettingsModal = false;
            Sound::Play(Sound::Kind::Close);
            RestoreSavedOpenState();
          }
        }
      }
    }
    // ---------- 5. Contorno del modal ----------
    // Mismo filo que el panel de las listas: blanco 22 (1px) + outline gris
    // oscuro 58,60,66,210 (1.5px), por encima de todo el contenido.
    d->AddRect(p0, p1, C32(255, 255, 255, 22), round, 1.0f, 0);
    d->AddRect(p0, p1, C32(58, 60, 66, 210), round, 1.5f, 0);

    if (se < 0.999f) ImGui::EndDisabled();
    FadeVertsFrom(d, vtxStart, se);
  }
  ImGui::End();
  FadeWindowDrawList("##settings_modal", se);
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
}

// ---------------------------------------------------------------------------
// Controles propios de Cloud Rewind (viven aqui porque usan helpers definidos
// mas arriba en el archivo: Sound, HoverAnim, Custom* y fuentes).
// ---------------------------------------------------------------------------
// Fila de tecla para los 3 atajos de Rewind (captura propia: no usa los
// indices del gestor de modulos). Misma tarjeta SUB_CARD 40px que CustomSubKeybind.
static void RewindKeyRow(const char* id, const char* label, int* pKey, int capIdx) {
  if (!pKey) return;
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float rowH = 40.0f;
  ImDrawList* d = ImGui::GetWindowDrawList();
  const bool capturing = (s_rwCapIdx == capIdx);
  std::string kStr = capturing ? "..." : (*pKey == 0 ? "None" : KeyToStr(*pKey, id));
  ImVec2 kbdSz = ImGui::CalcTextSize(kStr.c_str());
  const float kbdW = (std::max)(kbdSz.x + 20.0f, 54.0f);
  const float kbdH = 24.0f;
  ImVec2 kbdPos(p.x + availW - kbdW - 8.0f, p.y + (rowH - kbdH) * 0.5f);
  ImVec2 kbdMax(kbdPos.x + kbdW, kbdPos.y + kbdH);
  char kbdBtnId[64];
  snprintf(kbdBtnId, sizeof(kbdBtnId), "##rwkbd_%s", id);
  ImGui::SetCursorScreenPos(kbdPos);
  ImGui::InvisibleButton(kbdBtnId, ImVec2(kbdW, kbdH));
  const bool kbdHov = ImGui::IsItemHovered();
  if (kbdHov) Sound::Hover(kbdBtnId);
  if (kbdHov && ImGui::IsMouseClicked(0)) {
    s_rwCapIdx = capturing ? -1 : capIdx;
    Sound::Play(Sound::Kind::Click);
  }
  // Captura: feed ImGui + estado real (igual que el modal de Keybinds).
  if (capturing) {
    int vk = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) vk = VK_ESCAPE;
    else if (ImGui::IsKeyPressed(ImGuiKey_Delete)) vk = VK_DELETE;
    else if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) vk = VK_BACK;
    else {
      for (int k = (int)ImGuiKey_NamedKey_BEGIN; k < (int)ImGuiKey_NamedKey_END && vk == 0; k++) {
        if (!ImGui::IsKeyPressed((ImGuiKey)k)) continue;
        if (k >= ImGuiKey_A && k <= ImGuiKey_Z) vk = 'A' + (k - ImGuiKey_A);
        else if (k >= ImGuiKey_0 && k <= ImGuiKey_9) vk = '0' + (k - ImGuiKey_0);
        else if (k == ImGuiKey_LeftShift || k == ImGuiKey_RightShift) vk = VK_SHIFT;
        else if (k == ImGuiKey_LeftCtrl || k == ImGuiKey_RightCtrl) vk = VK_CONTROL;
        else if (k == ImGuiKey_LeftAlt || k == ImGuiKey_RightAlt) vk = VK_MENU;
        else if (k == ImGuiKey_Space) vk = VK_SPACE;
        else if (k == ImGuiKey_Insert) vk = VK_INSERT;
        else if (k == ImGuiKey_Tab) vk = VK_TAB;
        else if (k >= ImGuiKey_F1 && k <= ImGuiKey_F12) vk = VK_F1 + (k - ImGuiKey_F1);
      }
      if (vk == 0) vk = RawKeyPressedVK();
    }
    if (vk != 0) {
      if (vk == VK_ESCAPE) {
        // Cancelar deja el bind como estaba.
      } else if (vk == VK_DELETE || vk == VK_BACK) {
        *pKey = 0;
        Sound::Play(Sound::Kind::Warn);
      } else {
        *pKey = vk;
        Sound::Play(Sound::Kind::Toggle);
      }
      s_rwCapIdx = -1;
    }
  }
  const ImVec2 p1(p.x + availW, p.y + rowH);
  char animId[64];
  snprintf(animId, sizeof(animId), "rwkb_h::%s", id);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  float& cht = HoverAnim(animId);
  EaseHover(cht, kbdHov, dt);
  const float chte = Smooth01(cht);
  d->AddRectFilled(p, p1, chte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(p, p1, chte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  {
    const float bc = Visual::BevelCut(8.0f);
    d->AddLine(ImVec2(p.x + bc, p.y + 0.5f), ImVec2(p1.x - bc, p.y + 0.5f),
               C32(255, 255, 255, (int)(9 + 11 * chte)), 1.0f);
  }
  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(p.x + 9.0f, p.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f),
             chte > 0.01f ? SUB_LABEL_HOV : SUB_LABEL, label);
  if (g_bodyFont) ImGui::PopFont();
  if (capturing) {
    const float pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 6.0f);
    d->AddRectFilled(kbdPos, kbdMax, WithA(SUB_RED, 90), 7.0f);
    d->AddRect(kbdPos, kbdMax, C32(255, 255, 255, (int)(120 + 80 * pulse)), 7.0f, 1.2f, 0);
    d->AddText(ImVec2(kbdPos.x + (kbdW - kbdSz.x) * 0.5f, kbdPos.y + 4.5f),
               Visual::OnNav(IM_COL32(255, 255, 255, 255)), kStr.c_str());
  } else if (*pKey == 0) {
    d->AddRectFilled(kbdPos, kbdMax, SUB_TRACK, 7.0f);
    d->AddText(ImVec2(kbdPos.x + (kbdW - kbdSz.x) * 0.5f, kbdPos.y + 4.5f), SUB_LABEL, kStr.c_str());
  } else {
    d->AddRectFilled(kbdPos, kbdMax, SUB_RED, 7.0f);
    d->AddText(ImVec2(kbdPos.x + (kbdW - kbdSz.x) * 0.5f, kbdPos.y + 4.5f),
               Visual::OnNav(IM_COL32(255, 255, 255, 255)), kStr.c_str());
  }
  SetCursorAfterWidget(ImVec2(p.x, p.y + rowH + 5.0f));
}

// Fila de accion (boton fantasma a la derecha): abrir carpeta, refrescar, etc.
static bool RewindActionRow(const char* id, const char* label, const char* help, const char* btn) {
  float availW = ImGui::CalcItemWidth();
  if (availW <= 0.0f || availW > ImGui::GetContentRegionAvail().x) {
    availW = ImGui::GetContentRegionAvail().x - 6.0f;
  }
  if (availW < 60.0f) availW = 60.0f;
  ImVec2 p = ImGui::GetCursorScreenPos();
  const float rowH = 40.0f;
  ImDrawList* d = ImGui::GetWindowDrawList();
  ImVec2 bSz = ImGui::CalcTextSize(btn);
  const float bW = (std::max)(bSz.x + 24.0f, 80.0f);
  const float bH = 26.0f;
  ImVec2 b0(p.x + availW - bW - 8.0f, p.y + (rowH - bH) * 0.5f);
  ImVec2 b1(b0.x + bW, b0.y + bH);
  char bid[64];
  snprintf(bid, sizeof(bid), "##rwact_%s", id);
  ImGui::SetCursorScreenPos(b0);
  ImGui::InvisibleButton(bid, ImVec2(bW, bH));
  const bool hov = ImGui::IsItemHovered();
  if (hov) Sound::Hover(bid);
  const bool clicked = hov && ImGui::IsMouseClicked(0);
  if (clicked) Sound::Play(Sound::Kind::Click);
  const ImVec2 p1(p.x + availW, p.y + rowH);
  char animId[64];
  snprintf(animId, sizeof(animId), "rwact_h::%s", id);
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  float& ht = HoverAnim(animId);
  EaseHover(ht, hov, dt);
  const float hte = Smooth01(ht);
  d->AddRectFilled(p, p1, hte > 0.01f ? SUB_CARD_HOV : SUB_CARD, 8.0f);
  d->AddRect(p, p1, hte > 0.01f ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(p.x + 9.0f, p.y + 8.0f), hte > 0.01f ? SUB_LABEL_HOV : SUB_LABEL, label);
  if (g_smallFont) ImGui::PushFont(g_smallFont);
  d->AddText(ImVec2(p.x + 9.0f, p.y + 22.0f), SUB_MUTED, help);
  if (g_smallFont) ImGui::PopFont();
  if (g_bodyFont) ImGui::PopFont();
  d->AddRectFilled(b0, b1, hov ? SUB_CARD_HOV : SUB_TRACK, 7.0f);
  d->AddRect(b0, b1, SUB_EDGE, 7.0f, 1.0f, 0);
  if (g_bodyFont) ImGui::PushFont(g_bodyFont);
  d->AddText(ImVec2(b0.x + (bW - bSz.x) * 0.5f, b0.y + (bH - bSz.y) * 0.5f), SUB_VALUE, btn);
  if (g_bodyFont) ImGui::PopFont();
  SetCursorAfterWidget(ImVec2(p.x, p.y + rowH + 5.0f));
  return clicked;
}

// ---------------------------------------------------------------------------
// Efectos propios de Cloud Rewind (adaptaciones de React Bits al lenguaje del
// cliente: spotlight que sigue al cursor, anillo de progreso y contador
// animado). Todo respeta glow/edge/red de SUB_* y el easing existente.
// ---------------------------------------------------------------------------
// Halo radial que sigue al cursor sobre una tarjeta (SpotlightCard).
static void RwSpot(ImDrawList* d, const ImVec2& r0, const ImVec2& r1, float strength = 1.0f) {
  const ImVec2 m = ImGui::GetIO().MousePos;
  const float rad = 95.0f;
  if (m.x < r0.x - rad || m.x > r1.x + rad || m.y < r0.y - rad || m.y > r1.y + rad) return;
  d->AddCircleFilled(m, rad, C32(255, 255, 255, (int)(10.0f * strength)), 24);
  d->AddCircleFilled(m, rad * 0.45f, C32(255, 255, 255, (int)(14.0f * strength)), 20);
}
// Anillo de progreso (CircularProgress): pista + arco desde arriba.
static void RwRing(ImDrawList* d, ImVec2 c, float r, float frac, ImU32 track, ImU32 fill, float th) {
  if (frac < 0.0f) frac = 0.0f;
  if (frac > 1.0f) frac = 1.0f;
  d->PathArcTo(c, r, 0.0f, 6.28318f, 28);
  d->PathStroke(track, th, 0);
  if (frac > 0.004f) {
    d->PathArcTo(c, r, -1.5708f, -1.5708f + frac * 6.28318f, 28);
    d->PathStroke(fill, th, 0);
  }
}
// Contador animado hacia el objetivo (Counter): sin saltos entre frames.
static float RwCount(const char* key, float target, float dt) {
  float& v = HoverAnim(key);
  const float sp = dt * (4.0f + fabsf(target - v) * 6.0f);
  v += (std::max)(-sp, (std::min)(sp, target - v));
  return v;
}

// ---------------------------------------------------------------------------
// CLOUD REWIND (modal): grabacion, clips, screenshots, historial y
// reproductor. Mismo lenguaje que Keybinds/Config Manager: scrim, placa
// solida 8,8,8,214 r18, cabecera de lista con DrawRedNavItem + watermark FA
// girado 10 grados y recortado, sidebar con watermarks y contenido con los
// controles Custom* compartidos.
// ---------------------------------------------------------------------------
static void DrawRewindModal(Settings& s, ImVec2 disp, ImDrawList* bgDraw, float dt) {
  const float re = Smooth01(EaseAppear("rewind_modal", g_showRewindModal, dt, 6.0f, 9.0f));
  if (re <= 0.001f) return;
  RewindRefreshHistory(false);
  // Si se cerro el clip seleccionado fuera (borrado), soltar el player.
  if (s_rwSel >= 0 && (s_rwSel >= (int)s_rwHistory.size())) {
    s_rwSel = -1;
    RewindClosePlayer();
  }

  const float mW = (std::min)(1000.0f, disp.x - 80.0f);
  const float mH = (std::min)(660.0f, disp.y - 90.0f);
  const ImVec2 mPos((disp.x - mW) * 0.5f, (disp.y - mH) * 0.5f + (1.0f - re) * 20.0f);

  // ---- Telon: oscurece y cierra al clic fuera ----
  ImGui::SetNextWindowPos(ImVec2(0, 0));
  ImGui::SetNextWindowSize(disp);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
  if (ImGui::Begin("##rewind_scrim", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus)) {
    bgDraw->AddRectFilled(ImVec2(0, 0), disp, FadeCol(IM_COL32(6, 9, 13, 140), re));
    bgDraw->AddRectFilled(ImVec2(mPos.x, mPos.y + 3.0f), ImVec2(mPos.x + mW, mPos.y + mH + 6.0f),
                          FadeCol(C32(0, 0, 0, 45), re), 18.0f);
    if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered()) {
      g_showRewindModal = false;
      RewindClosePlayer();
      Sound::Play(Sound::Kind::Close);
      RestoreSavedOpenState();
    }
  }
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar(3);

  // ---- Modal ----
  ImGui::SetNextWindowPos(mPos);
  ImGui::SetNextWindowSize(ImVec2(mW, mH));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
  if (ImGui::Begin("##rewind_modal", &g_showRewindModal,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground)) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const int vtxStart = d->VtxBuffer.Size;
    if (re < 0.999f) ImGui::BeginDisabled(true);
    const ImVec2 p0 = ImGui::GetWindowPos();
    const ImVec2 p1(p0.x + mW, p0.y + mH);
    const float round = 18.0f;
    Visual::OuterGlow(ImGui::GetBackgroundDrawList(), p0, p1, 14.0f,
                      FadeCol(C32(0, 0, 0, 158), re), 1.0f, 12.0f);
    d->AddRectFilled(p0, p1, C32(8, 8, 8, 214), round);

    const float kHeadH = 48.0f;
    const float kSideW = 208.0f;
    const ImU32 SUB = C32(166, 172, 182, 255);
    const ImU32 DIM = C32(110, 116, 124, 255);
    const ImU32 LINE_COL = C32(255, 255, 255, 16);

    // ---------- 1. Cabecera ----------
    {
      const ImVec2 h0(p0.x, p0.y);
      const ImVec2 h1(p1.x, p0.y + kHeadH);
      d->AddRectFilled(h0, h1, C32(8, 8, 8, 205), round, ImDrawFlags_RoundCornersTop);
      const ImVec2 rb0(h0.x + 5.0f, h0.y + 6.0f);
      const ImVec2 rb1(h1.x - 5.0f, h0.y + 6.0f + 36.0f);
      DrawRedNavItem(d, rb0, rb1, 0.0f, 1.0f);
      {
        const ImVec2 wmC(rb1.x - 34.0f, (rb0.y + rb1.y) * 0.5f);
        d->PushClipRect(rb0, rb1, true);
        if (g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf03d, wmC, 46.0f,
                                     C32(255, 255, 255, 96), ICON_ROT_MARK);
        else DrawIconRewind(d, wmC, 38.0f, C32(255, 255, 255, 96));
        d->PopClipRect();
      }
      if (g_monoFont) ImGui::PushFont(g_monoFont);
      {
        char crumb[48];
        snprintf(crumb, sizeof(crumb), "CLOUD CLIENT v%s", Stats::kVersion);
        d->AddText(ImVec2(rb0.x + 14.0f, rb0.y + (36.0f - ImGui::GetTextLineHeight()) * 0.5f),
                   C32(255, 255, 255, 150), crumb);
      }
      if (g_monoFont) ImGui::PopFont();
      ImFont* headFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : g_titleFont);
      if (headFont) ImGui::PushFont(headFont);
      {
        const char* up = "CLOUD REWIND";
        const float tw = CalcTrackedWidth(up, 0.5f);
        const float ty = rb0.y + (rb1.y - rb0.y - ImGui::GetTextLineHeight()) * 0.5f;
        DrawTrackedOutlinedText(d, ImVec2(rb0.x + (rb1.x - rb0.x - tw) * 0.5f, ty), up,
                                C32(255, 255, 255, 255), C32(10, 4, 6, 230), 2, 0.5f);
      }
      if (headFont) ImGui::PopFont();
      d->AddLine(ImVec2(p0.x, p0.y + kHeadH), ImVec2(p1.x, p0.y + kHeadH), LINE_COL, 1.0f);
    }

    // ---------- 2. Sidebar ----------
    const bool recLive = Rewind::IsRecording();
    struct RwPage { const char* name; ImWchar fa; const char* sub; };
    const RwPage pages[3] = {
      { "Record", 0xf03d, recLive ? "REC" : "grabar" },
      { "Library", 0xf1da, "clips" },
      { "Settings", 0xf013, "ajustes" },
    };
    {
      const float sx0 = p0.x, sy0 = p0.y + kHeadH;
      for (int pg = 0; pg < 3; ++pg) {
        const float rh = 52.0f;
        const ImVec2 r0(sx0 + 12.0f, sy0 + 12.0f + (float)pg * (rh + 8.0f));
        const ImVec2 r1(p0.x + kSideW - 4.0f, r0.y + rh);
        char sid[32];
        snprintf(sid, sizeof(sid), "##rwpage%d", pg);
        ImGui::SetCursorScreenPos(r0);
        ImGui::PushID(sid);
        ImGui::InvisibleButton("##rwpg", ImVec2(r1.x - r0.x, rh));
        const bool hov = ImGui::IsItemHovered();
        if (hov) Sound::Hover(sid);
        if (hov && ImGui::IsMouseClicked(0) && s_rewindPage != pg) {
          s_rwPageDir = (pg > s_rewindPage) ? 1 : -1;
          s_rewindPage = pg;
          s_rwPageAnim = 0.0f;
          s_rwCapIdx = -1;
          Sound::Play(Sound::Kind::Click);
        }
        ImGui::PopID();
        const bool act = (s_rewindPage == pg);
        if (act) {
          Visual::DrawActionBar(d, r0, r1, g_visualTheme, 0.0f, 1.0f, 9.0f);
        } else {
          d->AddRectFilled(r0, r1, hov ? SUB_CARD_HOV : SUB_CARD, 9.0f);
          d->AddRect(r0, r1, hov ? SUB_EDGE_HOV : SUB_EDGE, 9.0f, 1.0f, 0);
        }
        d->PushClipRect(r0, r1, true);
        const ImVec2 wmc(r1.x - 24.0f, (r0.y + r1.y) * 0.5f);
        if (g_iconFont) DrawFontIcon(d, g_iconFont, pages[pg].fa, wmc, 44.0f,
                                     act ? C32(255, 255, 255, 150) : C32(255, 255, 255, 66), ICON_ROT_MARK);
        d->PopClipRect();
        if (g_bodyFont) ImGui::PushFont(g_bodyFont);
        d->AddText(ImVec2(r0.x + 12.0f, r0.y + 8.0f), act ? C32(255, 255, 255, 255) : SUB, pages[pg].name);
        if (g_bodyFont) ImGui::PopFont();
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        char cnt[48];
        if (pg == 0) {
          if (recLive) {
            const int se = (int)Rewind::RecElapsed();
            snprintf(cnt, sizeof(cnt), "REC %02d:%02d", se / 60, se % 60);
          } else {
            snprintf(cnt, sizeof(cnt), "BUF %02d:%02d", (int)Rewind::BufferedSeconds() / 60,
                     (int)Rewind::BufferedSeconds() % 60);
          }
        } else if (pg == 1) {
          snprintf(cnt, sizeof(cnt), "%d clips", (int)s_rwHistory.size());
        } else {
          snprintf(cnt, sizeof(cnt), "F6 F7 F8");
        }
        d->AddText(ImVec2(r0.x + 12.0f, r0.y + 28.0f), DIM, cnt);
        if (g_monoFont) ImGui::PopFont();
        RwSpot(d, r0, r1, (hov || act) ? 1.0f : 0.0f);
      }
    }

    // ---------- 3. Contenido ----------
    const float cx0 = p0.x + kSideW + 8.0f;
    const float cy0 = p0.y + kHeadH + 12.0f;
    const float cx1 = p1.x - 16.0f;
    const float contentW = cx1 - cx0;
    // Transicion de pagina: el contenido entra deslizando desde el lado de la
    // pagina nueva + fundido (mismo easing que el Keybinds). s_rwPageAnim va a
    // 1.0 y se resetea en el clic del sidebar.
    s_rwPageAnim = (std::min)(1.0f, s_rwPageAnim + dt * 4.5f);
    const float pEase = Smooth01(s_rwPageAnim);
    const float pSlide = (1.0f - pEase) * 26.0f * (float)s_rwPageDir;
    const int bodyV0 = d->VtxBuffer.Size;
    ImGui::SetCursorScreenPos(ImVec2(cx0 - pSlide, cy0));
    ImGui::PushID("rwbody");
    const bool colLayout = (s_rewindPage == 0);
    if (colLayout) {
      // ===== RECORD: dos columnas (Captura | Ajustes) con secciones =====
      const float gap = 16.0f;
      const float colL = floorf((contentW - gap) * 0.52f);
      const float colR = contentW - gap - colL;
      const float lx = cx0 - pSlide;
      const float rx = cx0 + colL + gap - pSlide;
      d->PushClipRect(ImVec2(cx0 - 2.0f, cy0 - 4.0f), ImVec2(cx1 + 2.0f, p1.y - 52.0f), true);
      // --- Columna izquierda: estado + acciones ---
      ImGui::SetCursorScreenPos(ImVec2(lx, cy0));
      ImGui::PushItemWidth(colL);
      {
        // Tarjeta de estado: anillo de buffer + contadores animados + LED.
        const float bufSecs = (float)Rewind::BufferedSeconds();
        const float bufFill = s.rewindBufferSeconds > 0
            ? bufSecs / (float)s.rewindBufferSeconds : 0.0f;
        const float bufA = RwCount("rw_bufsecs", bufSecs, dt);
        const float frmA = RwCount("rw_bufn", (float)Rewind::BufferedFrames(), dt);
        char st1[96], st2[96], st3[96];
        if (recLive) {
          const int se = (int)Rewind::RecElapsed();
          snprintf(st1, sizeof(st1), "REC  %02d:%02d", se / 60, se % 60);
        } else {
          snprintf(st1, sizeof(st1), "IDLE  buffer %.0fs / %ds", bufA, s.rewindBufferSeconds);
        }
        snprintf(st2, sizeof(st2), "buffer   %.0f frames", frmA);
        snprintf(st3, sizeof(st3), "capture  %dfps  %dp  q%d", s.rewindFps,
                 s.rewindRes == 0 ? 540 : (s.rewindRes == 1 ? 720 : 1080), s.rewindQuality);
        ImVec2 sp = ImGui::GetCursorScreenPos();
        const float ch = 86.0f;
        d->AddRectFilled(sp, ImVec2(sp.x + colL, sp.y + ch), SUB_CARD, 10.0f);
        d->AddRect(sp, ImVec2(sp.x + colL, sp.y + ch), SUB_EDGE, 10.0f, 1.0f, 0);
        {
          const float bc = Visual::BevelCut(10.0f);
          d->AddLine(ImVec2(sp.x + bc, sp.y + 0.5f), ImVec2(sp.x + colL - bc, sp.y + 0.5f),
                     C32(255, 255, 255, 12), 1.0f);
        }
        // Anillo de llenado del buffer a la izquierda.
        const ImVec2 ringC(sp.x + 30.0f, sp.y + ch * 0.5f);
        RwRing(d, ringC, 19.0f, bufFill, C32(255, 255, 255, 26),
               recLive ? C32(255, 70, 80, 255) : Visual::Accent(g_visualTheme), 5.0f);
        if (recLive) {
          const float pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 5.0f);
          d->AddCircleFilled(ringC, 5.0f, C32(255, 55, 65, (int)(170 + 70 * pulse)));
        } else {
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          char pc[8];
          snprintf(pc, sizeof(pc), "%d", (int)(bufFill * 100.0f + 0.5f));
          ImVec2 psz = ImGui::CalcTextSize(pc);
          d->AddText(ImVec2(ringC.x - psz.x * 0.5f, ringC.y - psz.y * 0.5f), DIM, pc);
          if (g_monoFont) ImGui::PopFont();
        }
        if (g_boldFont) ImGui::PushFont(g_boldFont);
        d->AddText(ImVec2(sp.x + 60.0f, sp.y + 13.0f),
                   recLive ? C32(255, 90, 100, 255) : C32(210, 215, 223, 255), st1);
        if (g_boldFont) ImGui::PopFont();
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        d->AddText(ImVec2(sp.x + 60.0f, sp.y + 36.0f), DIM, st2);
        d->AddText(ImVec2(sp.x + 60.0f, sp.y + 54.0f), DIM, st3);
        if (g_monoFont) ImGui::PopFont();
        RwSpot(d, sp, ImVec2(sp.x + colL, sp.y + ch), 0.8f);
        SetCursorAfterWidget(ImVec2(sp.x, sp.y + ch + 10.0f));
      }
      // Boton REC/STOP grande (rojo navbar).
      {
        ImVec2 bp = ImGui::GetCursorScreenPos();
        const float bh = 48.0f;
        ImGui::SetCursorScreenPos(bp);
        ImGui::PushID("rw_rec");
        ImGui::InvisibleButton("##rwrec", ImVec2(colL, bh));
        const bool hov = ImGui::IsItemHovered();
        if (hov) Sound::Hover("rw_rec");
        if (hov && ImGui::IsMouseClicked(0)) {
          Rewind::WantToggleRec();
          g_showRewindModal = false;
          RewindClosePlayer();
          RestoreSavedOpenState();
          Sound::Play(Sound::Kind::Open);
        }
        ImGui::PopID();
        Visual::DrawActionBar(d, bp, ImVec2(bp.x + colL, bp.y + bh), g_visualTheme,
                              hov ? 1.0f : (recLive ? 0.35f : 0.0f), 1.0f, 10.0f);
        RwSpot(d, bp, ImVec2(bp.x + colL, bp.y + bh), hov ? 1.2f : 0.0f);
        const char* lbl = recLive ? "STOP" : "START REC";
        if (g_boldFont) ImGui::PushFont(g_boldFont);
        ImVec2 lsz = ImGui::CalcTextSize(lbl);
        const float totalW = lsz.x + 20.0f;
        const float startX = bp.x + (colL - totalW) * 0.5f;
        const ImVec2 dotC(startX + 6.0f, bp.y + bh * 0.5f);
        if (recLive) {
          d->AddRectFilled(ImVec2(dotC.x - 6.0f, dotC.y - 6.0f), ImVec2(dotC.x + 6.0f, dotC.y + 6.0f),
                           C32(255, 255, 255, 255), 2.0f);
        } else {
          d->AddCircleFilled(dotC, 6.0f, C32(255, 255, 255, 240));
        }
        d->AddText(ImVec2(startX + 20.0f, bp.y + (bh - lsz.y) * 0.5f),
                   Visual::OnNav(IM_COL32(255, 255, 255, 255)), lbl);
        if (g_boldFont) ImGui::PopFont();
        SetCursorAfterWidget(ImVec2(bp.x, bp.y + bh + 10.0f));
      }
      // Seccion: insta-save (clip + screenshot) con iconos.
      CustomSectionDivider("rw_s0", "Instant", false);
      {
        // Dos botones lado a lado: Clip (F7) y Screenshot (F8).
        const float halfW = (colL - 8.0f) * 0.5f;
        ImVec2 rp = ImGui::GetCursorScreenPos();
        struct Pair { const char* id; const char* lbl; const char* key; ImWchar fa; int act; };
        const Pair pr[2] = {
          { "clip", "Clip", "F7", (ImWchar)0xf1da, 0 },
          { "shot", "Shot", "F8", (ImWchar)0xf030, 1 },
        };
        for (int pi = 0; pi < 2; ++pi) {
          ImVec2 b0(rp.x + (float)pi * (halfW + 8.0f), rp.y);
          ImVec2 b1(b0.x + halfW, b0.y + 54.0f);
          char bid[32];
          snprintf(bid, sizeof(bid), "##rwinst%s", pr[pi].id);
          ImGui::SetCursorScreenPos(b0);
          ImGui::PushID(bid);
          ImGui::InvisibleButton("##rwinst", ImVec2(halfW, 54.0f));
          const bool hov = ImGui::IsItemHovered();
          if (hov) Sound::Hover(bid);
          if (hov && ImGui::IsMouseClicked(0)) {
            if (pr[pi].act == 0) Rewind::WantClip();
            else { Rewind::WantShot(); g_showRewindModal = false; RewindClosePlayer(); RestoreSavedOpenState(); }
            Sound::Play(Sound::Kind::Toggle);
          }
          ImGui::PopID();
          d->AddRectFilled(b0, b1, hov ? SUB_CARD_HOV : SUB_CARD, 8.0f);
          d->AddRect(b0, b1, hov ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
          const ImVec2 ic(b0.x + 20.0f, b0.y + 27.0f);
          if (g_iconFont) DrawFontIcon(d, g_iconFont, pr[pi].fa, ic, 18.0f,
                                       Visual::Accent(g_visualTheme), 0.0f);
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          d->AddText(ImVec2(b0.x + 38.0f, b0.y + 11.0f), hov ? SUB_LABEL_HOV : SUB_LABEL, pr[pi].lbl);
          if (g_bodyFont) ImGui::PopFont();
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          d->AddText(ImVec2(b0.x + 38.0f, b0.y + 30.0f), DIM, pr[pi].key);
          if (g_monoFont) ImGui::PopFont();
          RwSpot(d, b0, b1, hov ? 1.0f : 0.0f);
        }
        SetCursorAfterWidget(ImVec2(rp.x, rp.y + 54.0f + 10.0f));
      }
      ImGui::PopItemWidth();
      // --- Columna derecha: ajustes de captura ---
      ImGui::SetCursorScreenPos(ImVec2(rx, cy0));
      ImGui::PushItemWidth(colR);
      CustomSectionDivider("rw_c1", "Capture", true);
      {
        float f = (float)s.rewindFps;
        if (CustomSliderCompact("Frame rate", &f, 5.0f, 15.0f, 1.0f, "fps")) s.rewindFps = (int)(f + 0.5f);
      }
      {
        const char* rs[] = { "540p", "720p", "1080p" };
        CustomSegmentedControl("rw_res", "Resolution", &s.rewindRes, rs, 3);
      }
      {
        float f = (float)s.rewindQuality;
        if (CustomSliderCompact("JPEG quality", &f, 60.0f, 95.0f, 1.0f, "%")) s.rewindQuality = (int)(f + 0.5f);
        // Presets de calidad.
        {
          ImVec2 qp = ImGui::GetCursorScreenPos();
          const char* ql[3] = { "Low", "Med", "High" };
          const int qv[3] = { 65, 80, 90 };
          float qx = qp.x;
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          for (int qi = 0; qi < 3; ++qi) {
            ImVec2 qsz = ImGui::CalcTextSize(ql[qi]);
            const float qw = qsz.x + 22.0f, qh = 24.0f;
            ImVec2 b0(qx, qp.y), b1(qx + qw, qp.y + qh);
            char qid[32];
            snprintf(qid, sizeof(qid), "##rwq%d", qi);
            ImGui::SetCursorScreenPos(b0);
            ImGui::PushID(qid);
            ImGui::InvisibleButton("##rwq", ImVec2(qw, qh));
            const bool hov = ImGui::IsItemHovered();
            if (hov) Sound::Hover(qid);
            if (hov && ImGui::IsMouseClicked(0)) { s.rewindQuality = qv[qi]; Sound::Play(Sound::Kind::Click); }
            ImGui::PopID();
            const bool sel = (s.rewindQuality == qv[qi]);
            d->AddRectFilled(b0, b1, sel ? WithA(SUB_RED, 200) : (hov ? SUB_CARD_HOV : SUB_TRACK), qh * 0.5f);
            d->AddRect(b0, b1, sel ? WithA(SUB_RED, 220) : SUB_TRACK_EDGE, qh * 0.5f, 1.0f, 0);
            d->AddText(ImVec2(b0.x + (qw - qsz.x) * 0.5f, b0.y + (qh - qsz.y) * 0.5f),
                       sel ? C32(255, 255, 255, 255) : SUB_LABEL, ql[qi]);
            qx += qw + 6.0f;
          }
          if (g_bodyFont) ImGui::PopFont();
          SetCursorAfterWidget(ImVec2(qp.x, qp.y + 24.0f + 8.0f));
        }
      }
      CustomSectionDivider("rw_c2", "Buffer & clip", false);
      {
        float f = (float)s.rewindBufferSeconds;
        if (CustomSliderCompact("Buffer length", &f, 30.0f, 300.0f, 10.0f, "s")) s.rewindBufferSeconds = (int)(f + 0.5f);
      }
      {
        float f = (float)s.rewindClipSeconds;
        if (CustomSliderCompact("Clip length", &f, 15.0f, 120.0f, 5.0f, "s")) s.rewindClipSeconds = (int)(f + 0.5f);
        // Presets rapidos de duracion.
        {
          ImVec2 qp = ImGui::GetCursorScreenPos();
          const char* dl[3] = { "15s", "30s", "60s" };
          const int dv[3] = { 15, 30, 60 };
          float qx = qp.x;
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          for (int di = 0; di < 3; ++di) {
            ImVec2 dsz = ImGui::CalcTextSize(dl[di]);
            const float dw = dsz.x + 22.0f, dh = 24.0f;
            ImVec2 b0(qx, qp.y), b1(qx + dw, qp.y + dh);
            char did2[32];
            snprintf(did2, sizeof(did2), "##rwd%d", di);
            ImGui::SetCursorScreenPos(b0);
            ImGui::PushID(did2);
            ImGui::InvisibleButton("##rwd", ImVec2(dw, dh));
            const bool hov = ImGui::IsItemHovered();
            if (hov) Sound::Hover(did2);
            if (hov && ImGui::IsMouseClicked(0)) { s.rewindClipSeconds = dv[di]; Sound::Play(Sound::Kind::Click); }
            ImGui::PopID();
            const bool sel = (s.rewindClipSeconds == dv[di]);
            d->AddRectFilled(b0, b1, sel ? WithA(SUB_RED, 200) : (hov ? SUB_CARD_HOV : SUB_CARD), dh * 0.5f);
            d->AddRect(b0, b1, sel ? WithA(SUB_RED, 220) : SUB_EDGE, dh * 0.5f, 1.0f, 0);
            d->AddText(ImVec2(b0.x + (dw - dsz.x) * 0.5f, b0.y + (dh - dsz.y) * 0.5f),
                       sel ? C32(255, 255, 255, 255) : SUB_LABEL, dl[di]);
            qx += dw + 6.0f;
          }
          if (g_bodyFont) ImGui::PopFont();
          SetCursorAfterWidget(ImVec2(qp.x, qp.y + 24.0f + 8.0f));
        }
      }
      ImGui::PopItemWidth();
      d->PopClipRect();
    } else if (s_rewindPage == 1) {
      // ===== LIBRARY: lista (izq) + reproductor (der), con filtros =====
      const float listW = 320.0f;
      const float bodyH = p1.y - cy0 - 16.0f;
      ImVec2 lp(cx0 - pSlide, cy0);
      // --- Cabecera: buscador + chips de filtro + orden ---
      const float headH = 62.0f;
      {
        // Buscador (SUB_CARD, lupa vectorial) a la izquierda.
        const float sbW = listW - 8.0f;
        ImVec2 s0(lp.x, lp.y), s1(lp.x + sbW, lp.y + 26.0f);
        ImGui::SetCursorScreenPos(s0);
        ImGui::PushItemWidth(sbW - 26.0f);
        ImGui::SetCursorScreenPos(ImVec2(s0.x + 26.0f, s0.y + 3.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetColorU32(ImVec4(0.65f, 0.68f, 0.72f, 1.0f)));
        ImGui::InputTextWithHint("##rw_search", "Search...", s_rwSearch, sizeof(s_rwSearch));
        ImGui::PopStyleColor(2);
        ImGui::PopItemWidth();
        d->AddRectFilled(s0, s1, SUB_CARD, 7.0f);
        d->AddRect(s0, s1, SUB_EDGE, 7.0f, 1.0f, 0);
        // Lupa vectorial.
        const ImVec2 c(s0.x + 13.0f, s0.y + 13.0f);
        d->AddCircle(c, 5.0f, SUB_LABEL, 16, 1.6f);
        d->AddLine(ImVec2(c.x + 3.6f, c.y + 3.6f), ImVec2(c.x + 8.0f, c.y + 8.0f), SUB_LABEL, 1.6f);
        // Chips de filtro (All / Clips / Shots) + orden a la derecha.
        float cy = lp.y + 32.0f;
        const char* fLabels[3] = { "All", "Clips", "Shots" };
        float cx = lp.x;
        for (int fi = 0; fi < 3; ++fi) {
          ImVec2 csz = ImGui::CalcTextSize(fLabels[fi]);
          const float cw = csz.x + 20.0f, chh2 = 24.0f;
          ImVec2 b0(cx, cy), b1(cx + cw, cy + chh2);
          char cid[32];
          snprintf(cid, sizeof(cid), "##rwf%d", fi);
          ImGui::SetCursorScreenPos(b0);
          ImGui::PushID(cid);
          ImGui::InvisibleButton("##rwf", ImVec2(cw, chh2));
          const bool hov = ImGui::IsItemHovered();
          if (hov) Sound::Hover(cid);
          if (hov && ImGui::IsMouseClicked(0)) { s_rwFilter = fi; Sound::Play(Sound::Kind::Click); }
          ImGui::PopID();
          if (s_rwFilter == fi) {
            d->AddRectFilled(b0, b1, WithA(SUB_RED, 210), chh2 * 0.5f);
            d->AddRect(b0, b1, C32(0, 0, 0, 140), chh2 * 0.5f, 1.0f, 0);
            if (g_bodyFont) ImGui::PushFont(g_bodyFont);
            d->AddText(ImVec2(b0.x + 10.0f, cy + (chh2 - csz.y) * 0.5f),
                       Visual::OnNav(IM_COL32(255, 255, 255, 255)), fLabels[fi]);
            if (g_bodyFont) ImGui::PopFont();
          } else {
            d->AddRectFilled(b0, b1, hov ? SUB_CARD_HOV : SUB_TRACK, chh2 * 0.5f);
            d->AddRect(b0, b1, SUB_TRACK_EDGE, chh2 * 0.5f, 1.0f, 0);
            if (g_bodyFont) ImGui::PushFont(g_bodyFont);
            d->AddText(ImVec2(b0.x + 10.0f, cy + (chh2 - csz.y) * 0.5f), SUB_LABEL, fLabels[fi]);
            if (g_bodyFont) ImGui::PopFont();
          }
          cx += cw + 6.0f;
        }
        // Vista lista/rejilla: toggle en flujo tras los chips.
        {
          const float vw = 30.0f, vh = 24.0f;
          ImVec2 b0(cx, cy), b1(cx + vw, cy + vh);
          ImGui::SetCursorScreenPos(b0);
          ImGui::PushID("##rwview");
          ImGui::InvisibleButton("##rwview", ImVec2(vw, vh));
          const bool hov = ImGui::IsItemHovered();
          if (hov) Sound::Hover("rwview");
          if (hov && ImGui::IsMouseClicked(0)) { s_rwView = 1 - s_rwView; Sound::Play(Sound::Kind::Click); }
          ImGui::PopID();
          d->AddRectFilled(b0, b1, (hov || s_rwView == 1) ? SUB_CARD_HOV : SUB_CARD, 6.0f);
          d->AddRect(b0, b1, SUB_EDGE, 6.0f, 1.0f, 0);
          // Icono rejilla vectorial (3x2 celdas).
          for (int gy = 0; gy < 2; ++gy)
            for (int gx = 0; gx < 3; ++gx)
              d->AddRectFilled(ImVec2(b0.x + 7.0f + gx * 6.0f, b0.y + 7.0f + gy * 6.0f),
                               ImVec2(b0.x + 11.0f + gx * 6.0f, b0.y + 11.0f + gy * 6.0f),
                               s_rwView == 1 ? C32(255, 255, 255, 255) : SUB_LABEL, 1.0f);
        }
        // Orden: boton compacto que cicla Recent/Largest/Longest.
        {
          const char* sLabels[3] = { "Recent", "Largest", "Longest" };
          const char* sl = sLabels[s_rwSort];
          ImVec2 ssz = ImGui::CalcTextSize(sl);
          const float ow = ssz.x + 34.0f, oh = 24.0f;
          ImVec2 b0(lp.x + listW - 8.0f - ow, cy), b1(lp.x + listW - 8.0f, cy + oh);
          ImGui::SetCursorScreenPos(b0);
          ImGui::PushID("##rwsort");
          ImGui::InvisibleButton("##rwsort", ImVec2(ow, oh));
          const bool hov = ImGui::IsItemHovered();
          if (hov) Sound::Hover("rwsort");
          if (hov && ImGui::IsMouseClicked(0)) {
            s_rwSort = (s_rwSort + 1) % 3;
            Sound::Play(Sound::Kind::Toggle);
          }
          ImGui::PopID();
          d->AddRectFilled(b0, b1, hov ? SUB_CARD_HOV : SUB_CARD, 6.0f);
          d->AddRect(b0, b1, SUB_EDGE, 6.0f, 1.0f, 0);
          if (g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf0dc, ImVec2(b0.x + 13.0f, cy + 12.0f), 13.0f, SUB_LABEL, 0.0f);
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          d->AddText(ImVec2(b0.x + 24.0f, cy + (oh - ssz.y) * 0.5f), SUB_VALUE, sl);
          if (g_bodyFont) ImGui::PopFont();
        }
      }
      // --- Lista (con scroll), filtrada + ordenada ---
      ImGui::SetCursorScreenPos(ImVec2(lp.x, lp.y + headH));
      if (ImGui::BeginChild("##rw_list", ImVec2(listW, bodyH - headH), false, 0)) {
        // Indices filtrados y ordenados.
        std::vector<int> idx;
        for (int ri = 0; ri < (int)s_rwHistory.size(); ++ri) {
          const Rewind::ClipInfo& ci = s_rwHistory[(size_t)ri];
          if (s_rwFilter == 1 && !ci.video) continue;
          if (s_rwFilter == 2 && ci.video) continue;
          if (s_rwSearch[0]) {
            std::string lo = ci.name;
            for (char& c : lo) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            std::string q = s_rwSearch;
            for (char& c : q) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (lo.find(q) == std::string::npos) continue;
          }
          idx.push_back(ri);
        }
        std::sort(idx.begin(), idx.end(), [&](int a, int b) {
          const Rewind::ClipInfo& x = s_rwHistory[(size_t)a];
          const Rewind::ClipInfo& y = s_rwHistory[(size_t)b];
          if (s_rwSort == 1) return x.bytes > y.bytes;
          if (s_rwSort == 2) return x.secs > y.secs;
          return a < b;   // ya vienen recientes primero
        });
        if (idx.empty()) {
          ImVec2 ep = ImGui::GetCursorScreenPos();
          d->AddRect(ep, ImVec2(ep.x + listW - 8.0f, ep.y + 64.0f), DIM, 8.0f, 1.0f, 0);
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          d->AddText(ImVec2(ep.x + 12.0f, ep.y + 14.0f), SUB,
                     s_rwHistory.empty() ? "Sin clips todavia" : "Sin resultados");
          if (g_bodyFont) ImGui::PopFont();
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(ep.x + 12.0f, ep.y + 34.0f), DIM,
                     s_rwHistory.empty() ? "Graba con F6 o guarda con F7" : "Prueba otro filtro o busqueda");
          if (g_smallFont) ImGui::PopFont();
          SetCursorAfterWidget(ImVec2(ep.x, ep.y + 64.0f + 6.0f));
        }
        // Abrir seleccion (lista y rejilla comparten logica).
        auto rwOpenSel = [&](int ri) {
          const Rewind::ClipInfo& ci = s_rwHistory[(size_t)ri];
          if (ci.broken) return;
          RewindClosePlayer();
          s_rwSel = ri;
          s_rwPlayPos = 0.0f;
          s_rwTrimA = s_rwTrimB = -1;
          if (ci.video) {
            std::string err;
            if (Rewind::OpenMovie(ci.path, s_rwMovie, err)) {
              s_rwMovieOpen = true;
              s_rwPlaying = true;
              Rewind::MovieFrame(s_rwMovie, 0);
            } else {
              HUD::Notify("Player", err, 2.5f, HUD::ToastKind::Error);
              Sound::Play(Sound::Kind::Warn);
            }
          }
          Sound::Play(Sound::Kind::Click);
        };
        auto rwCommitRename = [&](int ri) {
          std::string np = Rewind::RenameClip(s_rwHistory[(size_t)ri].path, s_rwRenameBuf);
          if (!np.empty()) {
            RewindRefreshHistory(true);
            for (int j = 0; j < (int)s_rwHistory.size(); ++j) {
              if (s_rwHistory[(size_t)j].path == np) { s_rwSel = j; break; }
            }
            HUD::Notify("Rewind", "Renombrado", 1.5f);
            Sound::Play(Sound::Kind::Toggle);
          } else {
            HUD::Notify("Rewind", "Nombre no valido", 2.0f, HUD::ToastKind::Warning);
            Sound::Play(Sound::Kind::Warn);
          }
          s_rwRename = -1;
        };
        auto rwStartRename = [&](int ri) {
          const Rewind::ClipInfo& ci = s_rwHistory[(size_t)ri];
          std::string base = ci.name;
          const size_t dot = base.find_last_of('.');
          if (dot != std::string::npos) base = base.substr(0, dot);
          snprintf(s_rwRenameBuf, sizeof(s_rwRenameBuf), "%s", base.c_str());
          s_rwRename = ri;
          Sound::Play(Sound::Kind::Click);
        };
        // F2 con seleccion = renombrar (sin robar el buscador).
        if (s_rwSel >= 0 && s_rwSel < (int)s_rwHistory.size() && s_rwRename < 0 &&
            !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_F2)) {
          rwStartRename(s_rwSel);
        }
        if (s_rwView == 1) {
          // ===== REJILLA 2 columnas con miniaturas =====
          const float gap = 8.0f;
          const float cw = (listW - 8.0f - gap) * 0.5f;
          const float th = cw * 9.0f / 16.0f;
          const float chh = th + 34.0f;
          ImVec2 gp = ImGui::GetCursorScreenPos();
          for (int k = 0; k < (int)idx.size(); ++k) {
            const int ri = idx[(size_t)k];
            const Rewind::ClipInfo& ci = s_rwHistory[(size_t)ri];
            const int col = k % 2, row = k / 2;
            ImVec2 cp(gp.x + col * (cw + gap), gp.y + row * (chh + gap));
            char gid[32];
            snprintf(gid, sizeof(gid), "##rwg%d", ri);
            ImGui::SetCursorScreenPos(cp);
            ImGui::PushID(gid);
            ImGui::InvisibleButton("##rwg", ImVec2(cw, chh));
            const bool hov = ImGui::IsItemHovered();
            if (hov) Sound::Hover(gid);
            // DEL arriba-derecha (22px).
            const ImVec2 del0(cp.x + cw - 26.0f, cp.y + 4.0f), del1(cp.x + cw - 4.0f, cp.y + 26.0f);
            const ImVec2 mmg = ImGui::GetIO().MousePos;
            const bool overDel = (mmg.x >= del0.x && mmg.x <= del1.x && mmg.y >= del0.y && mmg.y <= del1.y);
            if (hov && ImGui::IsMouseClicked(0) && !ci.broken && !overDel) rwOpenSel(ri);
            ImGui::PopID();
            const bool sel = (s_rwSel == ri);
            d->AddRectFilled(cp, ImVec2(cp.x + cw, cp.y + chh),
                             sel ? WithA(SUB_RED, 70) : (hov ? SUB_CARD_HOV : SUB_CARD), 8.0f);
            d->AddRect(cp, ImVec2(cp.x + cw, cp.y + chh),
                       sel ? WithA(SUB_RED, 200) : SUB_EDGE, 8.0f, 1.0f, 0);
            const ImVec2 t0(cp.x + 5.0f, cp.y + 5.0f), t1(cp.x + cw - 5.0f, cp.y + 5.0f + th);
            d->AddRectFilled(t0, t1, C32(0, 0, 0, 200), 5.0f);
            void* thumb = ci.broken ? nullptr : Rewind::ClipThumb(ci.path);
            if (thumb) {
              d->AddImageRounded((ImTextureID)thumb, t0, t1, ImVec2(0, 0), ImVec2(1, 1),
                                 IM_COL32(255, 255, 255, 255), 5.0f);
            } else if (g_iconFont) {
              DrawFontIcon(d, g_iconFont, (ImWchar)(ci.video ? 0xf03d : 0xf030),
                           ImVec2((t0.x + t1.x) * 0.5f, (t0.y + t1.y) * 0.5f), 18.0f,
                           ci.broken ? C32(120, 120, 120, 255) : WithA(Visual::Accent(g_visualTheme), 200), 0.0f);
            }
            d->AddRect(t0, t1, sel ? WithA(SUB_RED, 180) : SUB_EDGE, 5.0f, 1.0f, 0);
            // Badge de duracion abajo-derecha del thumb.
            if (ci.video && !ci.broken) {
              char dd[16];
              RewindFmtDur(ci.secs, dd, sizeof(dd));
              ImVec2 dsz = ImGui::CalcTextSize(dd);
              const ImVec2 b0(t1.x - dsz.x - 12.0f, t1.y - 20.0f), b1(t1.x - 4.0f, t1.y - 4.0f);
              d->AddRectFilled(b0, b1, C32(0, 0, 0, 190), 4.0f);
              if (g_monoFont) ImGui::PushFont(g_monoFont);
              d->AddText(ImVec2(b0.x + 4.0f, b0.y + (16.0f - dsz.y) * 0.5f), C32(255, 255, 255, 235), dd);
              if (g_monoFont) ImGui::PopFont();
            }
            // Nombre o editor inline.
            if (s_rwRename == ri) {
              ImGui::SetCursorScreenPos(ImVec2(cp.x + 6.0f, cp.y + 5.0f + th + 4.0f));
              ImGui::PushID("rnmg");
              ImGui::PushItemWidth(cw - 12.0f);
              ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
              if (ImGui::InputText("##rwnmg", s_rwRenameBuf, sizeof(s_rwRenameBuf),
                                   ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll))
                rwCommitRename(ri);
              ImGui::PopStyleColor();
              ImGui::PopItemWidth();
              ImGui::PopID();
            } else if (g_bodyFont) {
              ImGui::PushFont(g_bodyFont);
              std::string nm = ci.name;
              if (nm.size() > 20) nm = nm.substr(0, 18) + "..";
              d->AddText(ImVec2(cp.x + 6.0f, cp.y + 5.0f + th + 6.0f),
                         sel ? C32(255, 255, 255, 255) : SUB, nm.c_str());
              ImGui::PopFont();
            }
            // DEL arriba-derecha.
            {
              char did[32];
              snprintf(did, sizeof(did), "##rwgdel%d", ri);
              ImGui::SetCursorScreenPos(del0);
              ImGui::PushID(did);
              ImGui::InvisibleButton("##rwgdel", ImVec2(22.0f, 22.0f));
              const bool dhov = ImGui::IsItemHovered();
              if (dhov) Sound::Hover(did);
              if (dhov && ImGui::IsMouseClicked(0) && Rewind::RemoveFile(ci.path)) {
                Rewind::DropThumb(ci.path);
                if (s_rwSel == ri) { s_rwSel = -1; RewindClosePlayer(); }
                else if (s_rwSel > ri) { s_rwSel--; }
                RewindRefreshHistory(true);
                Sound::Play(Sound::Kind::Warn);
              }
              ImGui::PopID();
              d->AddRectFilled(del0, del1, dhov ? C32(200, 40, 50, 255) : C32(0, 0, 0, 170), 6.0f);
              d->AddLine(ImVec2(del0.x + 7.0f, del0.y + 7.0f), ImVec2(del1.x - 7.0f, del1.y - 7.0f),
                         C32(255, 255, 255, 255), 1.8f);
              d->AddLine(ImVec2(del1.x - 7.0f, del0.y + 7.0f), ImVec2(del0.x + 7.0f, del1.y - 7.0f),
                         C32(255, 255, 255, 255), 1.8f);
            }
            RwSpot(d, cp, ImVec2(cp.x + cw, cp.y + chh), (hov || sel) ? 1.0f : 0.0f);
          }
          const int rows = ((int)idx.size() + 1) / 2;
          SetCursorAfterWidget(ImVec2(gp.x, gp.y + rows * (chh + gap)));
        } else {
        const float rh = 64.0f;
        const float thumbW = 78.0f;
        for (int k = 0; k < (int)idx.size(); ++k) {
          const int ri = idx[(size_t)k];
          const Rewind::ClipInfo& ci = s_rwHistory[(size_t)ri];
          ImVec2 rp = ImGui::GetCursorScreenPos();
          char rid[32];
          snprintf(rid, sizeof(rid), "##rwrow%d", ri);
          ImGui::PushID(rid);
          ImGui::InvisibleButton("##rwrow", ImVec2(listW - 8.0f, rh));
          const bool hov = ImGui::IsItemHovered();
          if (hov) Sound::Hover(rid);
          // Clic en la fila (fuera de los botones de accion) = reproducir.
          const ImVec2 mm = ImGui::GetIO().MousePos;
          const bool overActions = (mm.x > rp.x + listW - 8.0f - 92.0f);
          if (hov && ImGui::IsMouseClicked(0) && !ci.broken && !overActions) rwOpenSel(ri);
          ImGui::PopID();
          const bool sel = (s_rwSel == ri);
          const ImVec2 r1(rp.x + listW - 8.0f, rp.y + rh);
          d->AddRectFilled(rp, r1, sel ? WithA(SUB_RED, 70) : (hov ? SUB_CARD_HOV : SUB_CARD), 8.0f);
          d->AddRect(rp, r1, sel ? WithA(SUB_RED, 200) : SUB_EDGE, 8.0f, 1.0f, 0);
          RwSpot(d, rp, r1, (hov || sel) ? 1.0f : 0.0f);
          // Miniatura (thumbnail cacheado) o icono FA si no hay.
          const ImVec2 t0(rp.x + 6.0f, rp.y + 6.0f), t1(t0.x + thumbW - 12.0f, r1.y - 6.0f);
          d->AddRectFilled(t0, t1, C32(0, 0, 0, 200), 5.0f);
          void* thumb = ci.broken ? nullptr : Rewind::ClipThumb(ci.path);
          if (thumb) {
            d->AddImageRounded((ImTextureID)thumb, t0, t1, ImVec2(0, 0), ImVec2(1, 1),
                               IM_COL32(255, 255, 255, 255), 5.0f);
          } else if (g_iconFont) {
            DrawFontIcon(d, g_iconFont, (ImWchar)(ci.video ? 0xf03d : 0xf030),
                         ImVec2((t0.x + t1.x) * 0.5f, (t0.y + t1.y) * 0.5f), 18.0f,
                         ci.broken ? C32(120, 120, 120, 255) : WithA(Visual::Accent(g_visualTheme), 200), 0.0f);
          }
          d->AddRect(t0, t1, sel ? WithA(SUB_RED, 180) : SUB_EDGE, 5.0f, 1.0f, 0);
          // Nombre (o editor inline con F2/lapiz) + metadata.
          const float tx = t1.x + 10.0f;
          if (s_rwRename == ri) {
            ImGui::SetCursorScreenPos(ImVec2(tx, rp.y + 8.0f));
            ImGui::PushID("rnm");
            ImGui::PushItemWidth(r1.x - 8.0f - 30.0f - tx);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            if (ImGui::InputText("##rwnm", s_rwRenameBuf, sizeof(s_rwRenameBuf),
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll))
              rwCommitRename(ri);
            ImGui::PopStyleColor(2);
            ImGui::PopItemWidth();
            ImGui::PopID();
            d->AddRect(ImVec2(tx - 4.0f, rp.y + 6.0f), ImVec2(r1.x - 8.0f - 30.0f, rp.y + 30.0f),
                       WithA(SUB_RED, 200), 5.0f, 1.0f, 0);
          } else if (g_bodyFont) {
            ImGui::PushFont(g_bodyFont);
            std::string nm = ci.name;
            if (nm.size() > 22) nm = nm.substr(0, 20) + "..";
            d->AddText(ImVec2(tx, rp.y + 10.0f), sel ? C32(255, 255, 255, 255) : SUB, nm.c_str());
            ImGui::PopFont();
          }
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          {
            char meta[96];
            if (ci.video && !ci.broken) {
              char dd[16], ss2[16];
              snprintf(meta, sizeof(meta), "%s  %s  %s", ci.date.c_str(),
                       RewindFmtDur(ci.secs, dd, sizeof(dd)), RewindFmtSize(ci.bytes, ss2, sizeof(ss2)));
            } else if (ci.broken) {
              snprintf(meta, sizeof(meta), "ilegible");
            } else {
              char ss2[16];
              snprintf(meta, sizeof(meta), "%s  PNG  %s", ci.date.c_str(),
                       RewindFmtSize(ci.bytes, ss2, sizeof(ss2)));
            }
            d->AddText(ImVec2(tx, rp.y + 34.0f), DIM, meta);
          }
          if (g_monoFont) ImGui::PopFont();
          // Botones de accion verticales a la derecha: DEL (siempre) + Play ext
          // (solo clips) + Reveal. Tres iconos de 22px.
          auto chrBtn = [&](const char* bid, ImWchar fa, float y, bool danger) -> bool {
            const float bs = 22.0f;
            ImVec2 b0(r1.x - 8.0f - bs, y), b1(r1.x - 8.0f, y + bs);
            char full[40];
            snprintf(full, sizeof(full), "##%s%d", bid, ri);
            ImGui::SetCursorScreenPos(b0);
            ImGui::PushID(full);
            ImGui::InvisibleButton("##cbtn", ImVec2(bs, bs));
            const bool bh = ImGui::IsItemHovered();
            if (bh) Sound::Hover(full);
            const bool bc = bh && ImGui::IsMouseClicked(0);
            ImGui::PopID();
            d->AddRectFilled(b0, b1, bh ? (danger ? C32(200, 40, 50, 255) : SUB_CARD_HOV) : SUB_TRACK, 6.0f);
            d->AddRect(b0, b1, danger && bh ? C32(255, 120, 130, 220) : SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
            if (g_iconFont) DrawFontIcon(d, g_iconFont, fa, ImVec2((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f),
                                         12.0f, danger && bh ? C32(255, 255, 255, 255) : SUB_LABEL, 0.0f);
            return bc;
          };
          // Fila de 3 botones en la parte inferior derecha de la tarjeta.
          const float by = r1.y - 8.0f - 22.0f;
          const float bx0 = r1.x - 8.0f - 22.0f * 3.0f - 8.0f;
          {
            // Reveal
            ImGui::SetCursorScreenPos(ImVec2(bx0, by));
            ImGui::PushID(ri);
            ImGui::PushID("rev");
            ImGui::InvisibleButton("##rev", ImVec2(22.0f, 22.0f));
            const bool bh = ImGui::IsItemHovered();
            if (bh) Sound::Hover("rwrev");
            if (bh && ImGui::IsMouseClicked(0)) { Rewind::RevealInFolder(ci.path); Sound::Play(Sound::Kind::Click); }
            ImGui::PopID();
            ImGui::PopID();
            ImVec2 b0(bx0, by), b1(bx0 + 22.0f, by + 22.0f);
            d->AddRectFilled(b0, b1, bh ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
            d->AddRect(b0, b1, SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
            if (g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf07c, ImVec2(bx0 + 11.0f, by + 11.0f), 12.0f, SUB_LABEL, 0.0f);
          }
          {
            // Copy path
            ImGui::SetCursorScreenPos(ImVec2(bx0 + 26.0f, by));
            ImGui::PushID(ri);
            ImGui::PushID("cpy");
            ImGui::InvisibleButton("##cpy", ImVec2(22.0f, 22.0f));
            const bool bh = ImGui::IsItemHovered();
            if (bh) Sound::Hover("rwcpy");
            if (bh && ImGui::IsMouseClicked(0)) { Rewind::CopyPath(ci.path); HUD::Notify("Rewind", "Path copiado", 1.5f); Sound::Play(Sound::Kind::Toggle); }
            ImGui::PopID();
            ImGui::PopID();
            ImVec2 b0(bx0 + 26.0f, by), b1(bx0 + 48.0f, by + 22.0f);
            d->AddRectFilled(b0, b1, bh ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
            d->AddRect(b0, b1, SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
            if (g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf0c5, ImVec2(bx0 + 37.0f, by + 11.0f), 12.0f, SUB_LABEL, 0.0f);
          }
          {
            // Play external
            ImGui::SetCursorScreenPos(ImVec2(bx0 + 52.0f, by));
            ImGui::PushID(ri);
            ImGui::PushID("ext");
            ImGui::InvisibleButton("##ext", ImVec2(22.0f, 22.0f));
            const bool bh = ImGui::IsItemHovered();
            if (bh) Sound::Hover("rwext");
            if (bh && ImGui::IsMouseClicked(0)) { Rewind::OpenExternal(ci.path); Sound::Play(Sound::Kind::Open); }
            ImGui::PopID();
            ImGui::PopID();
            ImVec2 b0(bx0 + 52.0f, by), b1(bx0 + 74.0f, by + 22.0f);
            d->AddRectFilled(b0, b1, bh ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
            d->AddRect(b0, b1, SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
            if (g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf08e, ImVec2(bx0 + 63.0f, by + 11.0f), 12.0f, SUB_LABEL, 0.0f);
          }
          // Lapiz (renombrar) + DEL a la derecha (arriba).
          {
            const float bs = 22.0f;
            ImVec2 b0(r1.x - 8.0f - bs * 2.0f - 6.0f, rp.y + 8.0f), b1(r1.x - 8.0f - bs - 6.0f, rp.y + 8.0f + bs);
            char pid2[40];
            snprintf(pid2, sizeof(pid2), "##rwpen%d", ri);
            ImGui::SetCursorScreenPos(b0);
            ImGui::PushID(pid2);
            ImGui::InvisibleButton("##rwpen", ImVec2(bs, bs));
            const bool ph = ImGui::IsItemHovered();
            if (ph) Sound::Hover(pid2);
            if (ph && ImGui::IsMouseClicked(0)) rwStartRename(ri);
            ImGui::PopID();
            d->AddRectFilled(b0, b1, ph ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
            d->AddRect(b0, b1, SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
            // Lapiz vectorial.
            const ImVec2 pc((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f);
            d->AddLine(ImVec2(pc.x - 4.0f, pc.y + 4.0f), ImVec2(pc.x + 2.0f, pc.y - 2.0f), SUB_LABEL, 1.8f);
            d->AddLine(ImVec2(pc.x + 2.0f, pc.y - 2.0f), ImVec2(pc.x + 5.0f, pc.y - 5.0f), SUB_LABEL, 1.8f);
            d->AddLine(ImVec2(pc.x - 4.0f, pc.y + 4.0f), ImVec2(pc.x - 1.0f, pc.y + 1.0f), SUB_LABEL, 1.8f);
          }
          if (chrBtn("del", (ImWchar)0xf1f8, rp.y + 8.0f, true)) {
            if (Rewind::RemoveFile(ci.path)) {
              Rewind::DropThumb(ci.path);
              if (s_rwSel == ri) { s_rwSel = -1; RewindClosePlayer(); }
              else if (s_rwSel > ri) { s_rwSel--; }
              if (s_rwRename == ri) s_rwRename = -1;
              RewindRefreshHistory(true);
              Sound::Play(Sound::Kind::Warn);
            }
          }
          SetCursorAfterWidget(ImVec2(rp.x, rp.y + rh + 6.0f));
        }  // for lista
        }  // else vista lista
      }
      ImGui::EndChild();
      // Reproductor a la derecha.
      const float px0 = cx0 + listW + 12.0f - pSlide;
      const float px1 = cx1 - pSlide;
      const float pw = px1 - px0;
      if (pw > 120.0f) {
        const float vH = pw * 9.0f / 16.0f;
        const ImVec2 vp0(px0, cy0);
        const ImVec2 vp1(px0 + pw, cy0 + (vH > bodyH - 120.0f ? bodyH - 120.0f : vH));
        d->AddRectFilled(vp0, vp1, C32(0, 0, 0, 255), 8.0f);
        bool hasFrame = false;
        if (s_rwSel >= 0 && s_rwSel < (int)s_rwHistory.size()) {
          const Rewind::ClipInfo& ci = s_rwHistory[(size_t)s_rwSel];
          if (ci.video && s_rwMovieOpen) {
            if (s_rwPlaying && s_rwMovie.n > 1) {
              s_rwPlayPos += dt * (float)s_rwMovie.fps * s_rwSpeed;
              if (s_rwPlayPos >= (float)(s_rwMovie.n - 1)) {
                s_rwPlayPos = 0.0f;  // loop
              }
            }
            int fi = (int)s_rwPlayPos;
            if (fi < 0) fi = 0;
            if (fi > s_rwMovie.n - 1) fi = s_rwMovie.n - 1;
            if (Rewind::MovieFrame(s_rwMovie, fi)) {
              if (void* tex = Rewind::MovieTex(s_rwMovie)) {
                d->AddImageRounded((ImTextureID)tex, vp0, vp1, ImVec2(0, 0), ImVec2(1, 1),
                                   IM_COL32(255, 255, 255, 255), 8.0f);
                hasFrame = true;
              }
            }
          } else if (!ci.video && !ci.broken) {
            if (void* tex = Rewind::PngView(ci.path)) {
              d->AddImageRounded((ImTextureID)tex, vp0, vp1, ImVec2(0, 0), ImVec2(1, 1),
                                 IM_COL32(255, 255, 255, 255), 8.0f);
              hasFrame = true;
            }
          }
        }
        if (!hasFrame) {
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          ImVec2 esz = ImGui::CalcTextSize("Elige un clip de la lista");
          d->AddText(ImVec2(vp0.x + (pw - esz.x) * 0.5f, vp0.y + (vp1.y - vp0.y - esz.y) * 0.5f),
                     DIM, "Elige un clip de la lista");
          if (g_bodyFont) ImGui::PopFont();
        }
        d->AddRect(vp0, vp1, SUB_EDGE, 8.0f, 1.0f, 0);
        // Timeline + transporte (solo video abierto).
        float ty = vp1.y + 10.0f;
        if (s_rwMovieOpen && s_rwMovie.n > 1) {
          const float railH = 8.0f;
          const ImVec2 t0(px0, ty), t1(px0 + pw, ty + railH + 12.0f);
          ImGui::SetCursorScreenPos(t0);
          ImGui::PushID("rw_timeline");
          ImGui::InvisibleButton("##rwtl", ImVec2(pw, railH + 12.0f));
          if (ImGui::IsItemActive() && ImGui::IsMouseDown(0)) {
            const float pct = (ImGui::GetIO().MousePos.x - px0) / pw;
            s_rwPlayPos = (std::max)(0.0f, (std::min)(1.0f, pct)) * (float)(s_rwMovie.n - 1);
          }
          ImGui::PopID();
          d->AddRectFilled(ImVec2(px0, ty), ImVec2(px0 + pw, ty + railH), SUB_TRACK, 4.0f);
          const float fw = pw * (s_rwPlayPos / (float)(s_rwMovie.n - 1));
          if (fw > 1.0f) d->AddRectFilled(ImVec2(px0, ty), ImVec2(px0 + fw, ty + railH), SUB_RED, 4.0f);
          // Region de trim sombreada + ticks A/B.
          if (s_rwTrimA >= 0 && s_rwTrimB >= 0) {
            int a = s_rwTrimA, b = s_rwTrimB;
            if (a > b) { const int tmp = a; a = b; b = tmp; }
            const float ax = px0 + pw * ((float)a / (float)(s_rwMovie.n - 1));
            const float bxx = px0 + pw * ((float)b / (float)(s_rwMovie.n - 1));
            d->AddRectFilled(ImVec2(ax, ty - 2.0f), ImVec2(bxx, ty + railH + 2.0f), WithA(SUB_RED, 90), 3.0f);
          }
          const float kx = px0 + fw;
          d->AddCircleFilled(ImVec2(kx, ty + railH * 0.5f), 6.0f, C32(255, 255, 255, 255));
          d->AddCircle(ImVec2(kx, ty + railH * 0.5f), 7.0f, SUB_RED, 20, 1.5f);
          if (s_rwTrimA >= 0) {
            const float ax = px0 + pw * ((float)s_rwTrimA / (float)(s_rwMovie.n - 1));
            d->AddTriangleFilled(ImVec2(ax - 5.0f, ty - 3.0f), ImVec2(ax + 5.0f, ty - 3.0f), ImVec2(ax, ty + 4.0f), C32(255, 210, 90, 255));
          }
          if (s_rwTrimB >= 0) {
            const float bxx = px0 + pw * ((float)s_rwTrimB / (float)(s_rwMovie.n - 1));
            d->AddTriangleFilled(ImVec2(bxx - 5.0f, ty - 3.0f), ImVec2(bxx + 5.0f, ty - 3.0f), ImVec2(bxx, ty + 4.0f), C32(120, 200, 255, 255));
          }
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          char ta[16], tb[16], fc[32];
          d->AddText(ImVec2(px0, ty + railH + 2.0f), SUB,
                     RewindFmtDur((double)s_rwPlayPos / (double)s_rwMovie.fps, ta, sizeof(ta)));
          RewindFmtDur((double)s_rwMovie.n / (double)s_rwMovie.fps, tb, sizeof(tb));
          snprintf(fc, sizeof(fc), "f %d/%d", (int)s_rwPlayPos + 1, s_rwMovie.n);
          ImVec2 fcs = ImGui::CalcTextSize(fc);
          d->AddText(ImVec2(px0 + (pw - fcs.x) * 0.5f, ty + railH + 2.0f), DIM, fc);
          ImVec2 tbsz = ImGui::CalcTextSize(tb);
          d->AddText(ImVec2(px0 + pw - tbsz.x, ty + railH + 2.0f), DIM, tb);
          if (g_monoFont) ImGui::PopFont();
          ty += railH + 24.0f;
          // Transporte: atras / play-pausa / adelante / cerrar.
          const float bw2 = 34.0f, bh2 = 30.0f;
          float bx = px0;
          struct TBtn { const char* id; int kind; };  // 0=step-,1=play,2=step+,3=close
          const TBtn btns[4] = { { "rw_prev", 0 }, { "rw_play", 1 }, { "rw_next", 2 }, { "rw_close", 3 } };
          for (int bi = 0; bi < 4; ++bi) {
            ImVec2 b0(bx, ty), b1(bx + bw2, ty + bh2);
            ImGui::SetCursorScreenPos(b0);
            ImGui::PushID(btns[bi].id);
            ImGui::InvisibleButton("##rwtb", ImVec2(bw2, bh2));
            const bool hov = ImGui::IsItemHovered();
            if (hov) Sound::Hover(btns[bi].id);
            if (hov && ImGui::IsMouseClicked(0)) {
              if (btns[bi].kind == 0) { s_rwPlayPos = (std::max)(0.0f, s_rwPlayPos - 1.0f); s_rwPlaying = false; Sound::Play(Sound::Kind::Click); }
              else if (btns[bi].kind == 1) { s_rwPlaying = !s_rwPlaying; Sound::Play(Sound::Kind::Toggle); }
              else if (btns[bi].kind == 2) { s_rwPlayPos = (std::min)((float)(s_rwMovie.n - 1), s_rwPlayPos + 1.0f); s_rwPlaying = false; Sound::Play(Sound::Kind::Click); }
              else { RewindClosePlayer(); s_rwSel = -1; Sound::Play(Sound::Kind::Close); }
            }
            ImGui::PopID();
            const bool on = (btns[bi].kind == 1 && s_rwPlaying);
            d->AddRectFilled(b0, b1, (hov || on) ? WithA(SUB_RED, hov ? 220 : 140) : SUB_CARD, 7.0f);
            d->AddRect(b0, b1, SUB_EDGE, 7.0f, 1.0f, 0);
            const ImVec2 ic((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f);
            const ImU32 ink = C32(255, 255, 255, 255);
            if (btns[bi].kind == 0 && g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf060, ic, 15.0f, ink, 0.0f);
            else if (btns[bi].kind == 2 && g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf061, ic, 15.0f, ink, 0.0f);
            else if (btns[bi].kind == 1) {
              if (g_iconFont && !s_rwPlaying) DrawFontIcon(d, g_iconFont, (ImWchar)0xf04b, ImVec2(ic.x + 1.0f, ic.y), 15.0f, ink, 0.0f);
              else if (!s_rwPlaying) d->AddTriangleFilled(ImVec2(ic.x - 4.0f, ic.y - 6.0f), ImVec2(ic.x - 4.0f, ic.y + 6.0f), ImVec2(ic.x + 6.0f, ic.y), ink);
              else { d->AddRectFilled(ImVec2(ic.x - 5.0f, ic.y - 6.0f), ImVec2(ic.x - 1.0f, ic.y + 6.0f), ink, 1.0f); d->AddRectFilled(ImVec2(ic.x + 1.0f, ic.y - 6.0f), ImVec2(ic.x + 5.0f, ic.y + 6.0f), ink, 1.0f); }
            } else if (btns[bi].kind == 3) {
              d->AddLine(ImVec2(ic.x - 5.0f, ic.y - 5.0f), ImVec2(ic.x + 5.0f, ic.y + 5.0f), ink, 2.0f);
              d->AddLine(ImVec2(ic.x + 5.0f, ic.y - 5.0f), ImVec2(ic.x - 5.0f, ic.y + 5.0f), ink, 2.0f);
            }
            if (btns[bi].kind == 0 && !g_iconFont) { d->AddLine(ImVec2(ic.x + 4.0f, ic.y - 6.0f), ImVec2(ic.x - 4.0f, ic.y), ink, 2.0f); d->AddLine(ImVec2(ic.x - 4.0f, ic.y), ImVec2(ic.x + 4.0f, ic.y + 6.0f), ink, 2.0f); }
            if (btns[bi].kind == 2 && !g_iconFont) { d->AddLine(ImVec2(ic.x - 4.0f, ic.y - 6.0f), ImVec2(ic.x + 4.0f, ic.y), ink, 2.0f); d->AddLine(ImVec2(ic.x + 4.0f, ic.y), ImVec2(ic.x - 4.0f, ic.y + 6.0f), ink, 2.0f); }
            RwSpot(d, b0, b1, (hov || on) ? 1.0f : 0.0f);
            bx += bw2 + 8.0f;
          }
          // Velocidad en la misma fila (cabe junto al transporte).
          {
            const float speeds[4] = { 0.25f, 0.5f, 1.0f, 2.0f };
            const char* sLabels[4] = { "0.25x", "0.5x", "1x", "2x" };
            if (g_bodyFont) ImGui::PushFont(g_bodyFont);
            for (int spi = 0; spi < 4; ++spi) {
              ImVec2 ssz = ImGui::CalcTextSize(sLabels[spi]);
              const float sw = ssz.x + 20.0f, sh = 30.0f;
              ImVec2 b0(bx, ty), b1(bx + sw, ty + sh);
              char spid[32];
              snprintf(spid, sizeof(spid), "##rwsp%d", spi);
              ImGui::SetCursorScreenPos(b0);
              ImGui::PushID(spid);
              ImGui::InvisibleButton("##rwsp", ImVec2(sw, sh));
              const bool hov = ImGui::IsItemHovered();
              if (hov) Sound::Hover(spid);
              if (hov && ImGui::IsMouseClicked(0)) { s_rwSpeed = speeds[spi]; Sound::Play(Sound::Kind::Click); }
              ImGui::PopID();
              const bool sel = (s_rwSpeed == speeds[spi]);
              d->AddRectFilled(b0, b1, sel ? WithA(SUB_RED, 200) : (hov ? SUB_CARD_HOV : SUB_CARD), 7.0f);
              d->AddRect(b0, b1, sel ? WithA(SUB_RED, 220) : SUB_EDGE, 7.0f, 1.0f, 0);
              d->AddText(ImVec2(b0.x + (sw - ssz.x) * 0.5f, b0.y + (sh - ssz.y) * 0.5f),
                         sel ? C32(255, 255, 255, 255) : SUB_LABEL, sLabels[spi]);
              bx += sw + 8.0f;
            }
            if (g_bodyFont) ImGui::PopFont();
          }
          // Trim en segunda fila (no cabe junto al resto).
          ty += 30.0f + 8.0f;
          bx = px0;
          {
            if (g_bodyFont) ImGui::PushFont(g_bodyFont);
            struct TrimBtn { const char* id; const char* lbl; int kind; };  // 0=A, 1=B, 2=export
            const TrimBtn tb[3] = { { "rw_ta", "Set start", 0 }, { "rw_tb", "Set end", 1 }, { "rw_tx", "Trim", 2 } };
            for (int tbi = 0; tbi < 3; ++tbi) {
              ImVec2 tsz = ImGui::CalcTextSize(tb[tbi].lbl);
              const float tw = tsz.x + 24.0f, th = 30.0f;
              ImVec2 b0(bx, ty), b1(bx + tw, ty + th);
              ImGui::SetCursorScreenPos(b0);
              ImGui::PushID(tb[tbi].id);
              ImGui::InvisibleButton("##rwtb", ImVec2(tw, th));
              const bool hov = ImGui::IsItemHovered();
              if (hov) Sound::Hover(tb[tbi].id);
              if (hov && ImGui::IsMouseClicked(0)) {
                if (tb[tbi].kind == 0) { s_rwTrimA = (int)s_rwPlayPos; Sound::Play(Sound::Kind::Click); }
                else if (tb[tbi].kind == 1) { s_rwTrimB = (int)s_rwPlayPos; Sound::Play(Sound::Kind::Click); }
                else {
                  int a = s_rwTrimA, b = s_rwTrimB;
                  if (a < 0 || b < 0) {
                    HUD::Notify("Trim", "Marca inicio y fin primero", 2.0f, HUD::ToastKind::Warning);
                    Sound::Play(Sound::Kind::Warn);
                  } else {
                    if (a > b) { const int tmp = a; a = b; b = tmp; }
                    std::string out;
                    if (Rewind::ExportMovieRange(s_rwMovie, a, b, out)) {
                      RewindRefreshHistory(true);
                      Sound::Play(Sound::Kind::Toggle);
                    } else {
                      HUD::Notify("Trim", "No se pudo exportar", 2.5f, HUD::ToastKind::Error);
                      Sound::Play(Sound::Kind::Warn);
                    }
                  }
                }
              }
              ImGui::PopID();
              const bool marked = (tb[tbi].kind == 0 && s_rwTrimA >= 0) || (tb[tbi].kind == 1 && s_rwTrimB >= 0);
              d->AddRectFilled(b0, b1, marked ? WithA(SUB_RED, 140) : (hov ? SUB_CARD_HOV : SUB_CARD), 7.0f);
              d->AddRect(b0, b1, marked ? WithA(SUB_RED, 220) : SUB_EDGE, 7.0f, 1.0f, 0);
              d->AddText(ImVec2(b0.x + (tw - tsz.x) * 0.5f, b0.y + (th - tsz.y) * 0.5f),
                         marked ? C32(255, 255, 255, 255) : SUB_LABEL, tb[tbi].lbl);
              bx += tw + 8.0f;
            }
            if (g_bodyFont) ImGui::PopFont();
          }
          // Espacio = play/pausa, flechas = step (sin robar el buscador).
          if (!ImGui::GetIO().WantTextInput && g_showRewindModal) {
            if (ImGui::IsKeyPressed(ImGuiKey_Space)) {
              s_rwPlaying = !s_rwPlaying;
              Sound::Play(Sound::Kind::Toggle);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
              s_rwPlayPos = (std::max)(0.0f, s_rwPlayPos - 1.0f);
              s_rwPlaying = false;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
              s_rwPlayPos = (std::min)((float)(s_rwMovie.n - 1), s_rwPlayPos + 1.0f);
              s_rwPlaying = false;
            }
          }
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(px0, ty + bh2 + 6.0f), DIM, "Space play/pause  ·  <-/-> frame  ·  F2 rename");
          if (g_smallFont) ImGui::PopFont();
        }
      }
    } else if (s_rewindPage == 2) {
      // ===== SETTINGS: dos columnas (Shortcuts | General) =====
      const float gap = 16.0f;
      const float colL = floorf((contentW - gap) * 0.52f);
      d->PushClipRect(ImVec2(cx0 - 2.0f, cy0 - 4.0f), ImVec2(cx1 + 2.0f, p1.y - 52.0f), true);
      ImGui::SetCursorScreenPos(ImVec2(cx0 - pSlide, cy0));
      ImGui::PushItemWidth(colL);
      CustomSectionDivider("rw_kb", "Shortcuts", true);
      RewindKeyRow("rec", "Record / Stop", &s.rewindRecKey, 0);
      RewindKeyRow("clip", "Save clip", &s.rewindClipKey, 1);
      RewindKeyRow("shot", "Screenshot", &s.rewindShotKey, 2);
      ImGui::PopItemWidth();
      // Columna derecha.
      ImGui::SetCursorScreenPos(ImVec2(cx0 + colL + gap - pSlide, cy0));
      ImGui::PushItemWidth(contentW - gap - colL);
      CustomSectionDivider("rw_cfg", "General", true);
      CustomSubToggle("rw_buf", "Background buffer", &s.rewindEnabled);
      CustomSubToggle("rw_ind", "REC indicator", &s.rewindIndicator);
      CustomSubToggle("rw_auto", "Auto clip on kill/death", &s.rewindAutoClip);
      {
        int mb = s.rewindDiskCapMb;
        const int steps[5] = { 0, 1024, 2048, 5120, 10240 };
        int sel = 0;
        for (int ci = 0; ci < 5; ++ci) if (steps[ci] == mb) { sel = ci; break; }
        const char* dl[5] = { "Off", "1 GB", "2 GB", "5 GB", "10 GB" };
        CustomSegmentedControl("rw_disk", "Disk cap", &sel, dl, 5);
        s.rewindDiskCapMb = steps[sel];
      }
      {
        // Barra de uso de disco (mono, datos reales).
        ImVec2 sp = ImGui::GetCursorScreenPos();
        float caw = ImGui::CalcItemWidth();
        if (caw <= 0.0f || caw > ImGui::GetContentRegionAvail().x) caw = ImGui::GetContentRegionAvail().x - 6.0f;
        const long long used = Rewind::FolderBytes();
        char ub[32], cb[32];
        RewindFmtSize(used, ub, sizeof(ub));
        if (s.rewindDiskCapMb > 0) RewindFmtSize((long long)s.rewindDiskCapMb * 1024LL * 1024LL, cb, sizeof(cb));
        else snprintf(cb, sizeof(cb), "no cap");
        const float barH = 8.0f;
        d->AddRectFilled(ImVec2(sp.x, sp.y + 4.0f), ImVec2(sp.x + caw, sp.y + 4.0f + barH), SUB_TRACK, 4.0f);
        float frac = 0.0f;
        if (s.rewindDiskCapMb > 0) {
          frac = (float)((double)used / ((double)s.rewindDiskCapMb * 1024.0 * 1024.0));
          if (frac < 0.0f) frac = 0.0f;
          if (frac > 1.0f) frac = 1.0f;
        }
        if (frac > 0.01f) {
          d->AddRectFilled(ImVec2(sp.x, sp.y + 4.0f), ImVec2(sp.x + caw * frac, sp.y + 4.0f + barH),
                           frac > 0.9f ? C32(255, 80, 90, 255) : Visual::Accent(g_visualTheme), 4.0f);
        }
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        char db[96];
        snprintf(db, sizeof(db), "disk  %s / %s", ub, cb);
        d->AddText(ImVec2(sp.x, sp.y + 18.0f), DIM, db);
        if (g_monoFont) ImGui::PopFont();
        SetCursorAfterWidget(ImVec2(sp.x, sp.y + 36.0f));
      }
      if (RewindActionRow("folder", "Folder", Rewind::Folder().c_str(), "Open")) {
        Rewind::OpenFolder();
      }
      {
        ImVec2 sp = ImGui::GetCursorScreenPos();
        float caw = ImGui::CalcItemWidth();
        if (caw <= 0.0f || caw > ImGui::GetContentRegionAvail().x) caw = ImGui::GetContentRegionAvail().x - 6.0f;
        const float ch = 74.0f;
        d->AddRectFilled(sp, ImVec2(sp.x + caw, sp.y + ch), SUB_CARD, 7.0f);
        d->AddRect(sp, ImVec2(sp.x + caw, sp.y + ch), SUB_EDGE, 7.0f, 1.0f, 0);
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        char l1[96], l2[96], l3[96];
        snprintf(l1, sizeof(l1), "buffer %d frames / %.0fs", (int)Rewind::BufferedFrames(), Rewind::BufferedSeconds());
        snprintf(l2, sizeof(l2), "last write %.0f ms", Rewind::LastWriteMs());
        snprintf(l3, sizeof(l3), "%d clips", (int)s_rwHistory.size());
        d->AddText(ImVec2(sp.x + 12.0f, sp.y + 8.0f), DIM, l1);
        d->AddText(ImVec2(sp.x + 12.0f, sp.y + 28.0f), DIM, l2);
        d->AddText(ImVec2(sp.x + 12.0f, sp.y + 48.0f), DIM, l3);
        if (g_monoFont) ImGui::PopFont();
        SetCursorAfterWidget(ImVec2(sp.x, sp.y + ch + 8.0f));
      }
      ImGui::PopItemWidth();
      d->PopClipRect();
    }
    // Fundido de entrada de la pagina (slide + fade).
    FadeVertsFrom(d, bodyV0, pEase);
    ImGui::PopID();
    // ---------- 4. Pie ----------
    {
      const float fh = 46.0f;
      const ImVec2 f0(p0.x, p1.y - fh), f1(p1.x, p1.y);
      d->AddLine(ImVec2(p0.x, f0.y), ImVec2(p1.x, f0.y), LINE_COL, 1.0f);
      if (g_monoFont) ImGui::PushFont(g_monoFont);
      char range[64];
      snprintf(range, sizeof(range), "%d clips", (int)s_rwHistory.size());
      d->AddText(ImVec2(f0.x + 20.0f, f0.y + (fh - ImGui::GetTextLineHeight()) * 0.5f), DIM, range);
      if (g_monoFont) ImGui::PopFont();
      const char* cLbl = "Close";
      ImVec2 csz = ImGui::CalcTextSize(cLbl);
      const ImVec2 c0(p1.x - 20.0f - (csz.x + 28.0f), f0.y + (fh - 28.0f) * 0.5f);
      const ImVec2 c1_(c0.x + csz.x + 28.0f, c0.y + 28.0f);
      ImGui::SetCursorScreenPos(c0);
      ImGui::PushID("rw_close");
      ImGui::InvisibleButton("##rwclose", ImVec2(c1_.x - c0.x, 28.0f));
      const bool hov = ImGui::IsItemHovered();
      if (hov) Sound::Hover("rw_close");
      if (hov && ImGui::IsMouseClicked(0)) {
        g_showRewindModal = false;
        RewindClosePlayer();
        RestoreSavedOpenState();
        Sound::Play(Sound::Kind::Close);
      }
      ImGui::PopID();
      d->AddRectFilled(c0, c1_, hov ? SUB_CARD_HOV : SUB_CARD, 14.0f);
      d->AddRect(c0, c1_, SUB_EDGE, 14.0f, 1.0f, 0);
      if (g_bodyFont) ImGui::PushFont(g_bodyFont);
      d->AddText(ImVec2(c0.x + 14.0f, c0.y + (28.0f - csz.y) * 0.5f), SUB_VALUE, cLbl);
      if (g_bodyFont) ImGui::PopFont();
    }

    // ---------- 5. Contorno del modal ----------
    d->AddRect(p0, p1, C32(255, 255, 255, 22), round, 1.0f, 0);
    d->AddRect(p0, p1, C32(58, 60, 66, 210), round, 1.5f, 0);

    if (re < 0.999f) ImGui::EndDisabled();
    FadeVertsFrom(d, vtxStart, re);
  }
  ImGui::End();
  FadeWindowDrawList("##rewind_modal", re);
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
}

// ---------------------------------------------------------------------------
// THEME STUDIO (modal, rediseño 2026-09-18)
//
//   Antes: ventana flotante de vidrio con el RGB del acento y 4 switches.
//   Ahora: mesa de trabajo con el MISMO lenguaje del Config Manager / Keybinds
//   / Ajustes: placa solida `8,8,8,214` (sin vidrio ni glassmorphism), cabecera
//   = encabezado de las listas (barra roja insetada + watermark FA girado 10
//   grados y recortado) SIN minimizar y SIN equis, sidebar de 7 paginas, cuerpo
//   con scroll propio (barra fina a la derecha) y contenido a dos columnas con
//   controles variados (switches, sliders, dropdowns, grupos de botones,
//   acciones de tarjeta y un color picker real).
//
//   Paginas (indice real): 0 Acento · 1 Ventana · 2 Efectos · 3 Movimiento ·
//   4 Layouts · 5 Accesibilidad · 6 Degradado.
//   ORDEN DEL SIDEBAR: Acento, Degradado, Ventana, Efectos, Movimiento, Layouts,
//   Accesibilidad (tabla tsSideOrder[]): los ajustes del degradado quedan justo
//   debajo de los del acento, que es de donde sale el primer extremo de la rampa.
//   Todo escribe ajustes REALES que se consumen en el render, incluidos los
//   nuevos de este rediseño: accentEditMode, uiAnimSpeed, noiseAmount,
//   vignette, uiConfirmActions y uiTooltips.
// ---------------------------------------------------------------------------
static void DrawThemeStudioModal(Settings& s, ImVec2 disp, ImDrawList* bgDraw, float dt) {
  // El estado sigue viviendo en g_winTheme.open: el boton del dock, el guardado
  // de layouts y el ESC del menu siguen funcionando sin tocar nada.
  // ACOGIDA: con la pagina de Theme Studio activa en el Module Manager, la mesa
  // de trabajo se dibuja DENTRO de su tarjeta de contenido (sin telon ni placa).
  const bool hosted = (g_showModuleManager && s_mmPage == MmPageTheme && s_mmHostReady);
  const float te = hosted ? 1.0f
                          : Smooth01(EaseAppear("theme_modal", g_winTheme.open, dt, 6.0f, 9.0f));
  if (te <= 0.001f) return;

  static int s_tsPage = 0;
  // Objetivo del editor de color de la pagina 0: 0 = acento global, 1 = color de
  // accion (la barra del navbar y todo lo que la usa). Solo estado de interfaz.
  static int s_tsAccentTarget = 0;

  const float mW = hosted ? s_mmHostSize.x : (std::min)(1000.0f, disp.x - 80.0f);
  const float mH = hosted ? s_mmHostSize.y : (std::min)(660.0f, disp.y - 90.0f);
  const ImVec2 mPos = hosted ? s_mmHostPos
                             : ImVec2((disp.x - mW) * 0.5f, (disp.y - mH) * 0.5f + (1.0f - te) * 20.0f);

  auto closeStudio = [&]() {
    if (hosted) {
      // Acogida: "Cerrar" (y el clic fuera) vuelven a la LISTA de modulos.
      s_mmPage = MmPageNone;
      Sound::Play(Sound::Kind::Close);
      return;
    }
    g_winTheme.open = false;
    RestoreSavedOpenState();
    Sound::Play(Sound::Kind::Close);
  };

  // ---- Telon (SOLO sin acoger): atenua el juego y captura el clic fuera ----
  if (!hosted) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(disp);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    if (ImGui::Begin("##theme_scrim", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus)) {
      bgDraw->AddRectFilled(ImVec2(0, 0), disp, FadeCol(IM_COL32(6, 9, 13, 140), te));
      bgDraw->AddRectFilled(ImVec2(mPos.x, mPos.y + 3.0f), ImVec2(mPos.x + mW, mPos.y + mH + 6.0f),
                            FadeCol(C32(0, 0, 0, 45), te), 18.0f);
      if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered()) closeStudio();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
  }

  // ---- Placa del modal ----
  ImGui::SetNextWindowPos(mPos);
  ImGui::SetNextWindowSize(ImVec2(mW, mH));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
  if (ImGui::Begin("##theme_studio", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground)) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const int vtxStart = d->VtxBuffer.Size;
    if (te < 0.999f) ImGui::BeginDisabled(true);
    const ImVec2 p0 = ImGui::GetWindowPos();
    const ImVec2 p1(p0.x + mW, p0.y + mH);

    const float round = hosted ? 10.0f : 18.0f;
    const float kHeadH = 48.0f;
    const float kSideW = 208.0f;
    const float kPad = 20.0f;
    const ImU32 TXT = C32(255, 255, 255, 255);
    const ImU32 SUB = C32(166, 172, 182, 255);
    const ImU32 DIM = C32(110, 116, 124, 255);
    const ImU32 LINE_COL = C32(255, 255, 255, 16);

    // Sombra proyectada fuera del clip del modal (esquinas limpias) y placa
    // propia: las DOS solo cuando el gestor NO acoge la mesa de trabajo.
    if (!hosted) {
      Visual::OuterGlow(ImGui::GetBackgroundDrawList(), p0, p1, 14.0f,
                        FadeCol(C32(0, 0, 0, 158), te), 1.0f, 12.0f);
      d->AddRectFilled(p0, p1, C32(8, 8, 8, 214), round);
    }

    // 8 paginas: la validacion tiene que llegar hasta la ultima (Apariencia, 7).
    // Con el limite antiguo (`> 5`) el clic del sidebar SI ponia s_tsPage = 6,
    // pero el frame siguiente lo devolvia a 0: la pagina nunca se abria.
    if (s_tsPage < 0 || s_tsPage > 7) s_tsPage = 0;
    const int pg = s_tsPage;

    // Metadatos de las 8 paginas: nombre corto (sidebar), titulo y descripcion
    // (cabecera de la pagina), glifo Font Awesome y su fallback vectorial.
    // Apariencia (7) es la pagina NUEVA del modo claro/oscuro.
    static const char* tsNames[8] = { T("Acento"), T("Ventana"), "Efectos", T("Movimiento"),
                                      "Layouts", "Accesibilidad", "Degradado", T("Apariencia") };
    static const char* tsSubs[8] = { T("acento y barra de acciones"), T("forma y vidrio de los paneles"),
                                     T("fondo del menu"), T("animaciones globales"),
                                     T("donde vive cada lista"), T("sonido y ayudas visuales"),
                                     T("rampas de dos colores"), T("modo oscuro y modo claro") };
    static const char* tsTitles[8] = { T("Color de acento y accion"), T("Forma y vidrio"), T("Efectos del fondo"),
                                       "Animaciones", "Layouts", "Accesibilidad", "Degradado",
                                       T("Apariencia del cliente") };
    static const char* tsDescs[8] = {
      T("Dos colores para el cliente: el ACENTO general y el color de ACCION (la barra del navbar, los botones de los modales, los switches y los chips). Elige una paleta lista o define el tuyo con las barras RGB o el color picker."),
      T("Curvatura de las ventanas del ClickGUI y acabado de las superficies: brillo, desenfoque, opacidad, borde y saturacion."),
      T("Que hace el telon que cubre el juego: desenfoque del frame, grano, halo de acento que respira y vineta en las esquinas."),
      T("Velocidad global de las transiciones del cliente y respeto por el movimiento reducido."),
      T("Reposiciona las seis listas del ClickGUI, guarda donde viven o aplica una distribucion rapida."),
      T("Sonido de las interacciones (con su volumen), descripciones emergentes y confirmaciones."),
      T("Convierte el acento y/o el color de ACCION en una RAMPA de dos colores con angulo: presets listos, segundo color propio y previsualizacion en vivo sobre las piezas reales del cliente."),
      T("Tema oscuro (de fabrica) o tema claro para TODA la interfaz: paneles, textos, botones, sliders, switches, menus, tooltips y estados de hover. Sobre papel el acento y el color de accion conservan su matiz y ganan cuerpo; los colores del juego no cambian.")
    };
    static const ImWchar tsFa[8] = { (ImWchar)0xf53f, (ImWchar)0xf2d2, (ImWchar)0xf72b,
                                     (ImWchar)0xf021, (ImWchar)0xf5fd, (ImWchar)0xf29a,
                                     (ImWchar)0xf043, (ImWchar)0xf186 };
    static void (*tsFb[8])(ImDrawList*, ImVec2, float, ImU32) =
      { DrawIconThemeStudio, DrawIconGrid, DrawIconThemeStudio, DrawIconRefresh,
        DrawIconGrid, DrawIconEye, DrawIconThemeStudio, DrawIconThemeStudio };
    // ORDEN DEL SIDEBAR (distinto del indice de pagina): Apariencia y Degradado
    // viven justo debajo de Acento, porque los tres son "el color y la luz del
    // cliente" (modo, rampa y acento). Los indices de pagina no se tocan: cada
    // cuerpo sigue leyendo `pg == N`.
    static const int tsSideOrder[8] = { 0, 7, 6, 1, 2, 3, 4, 5 };

// ---------- 1. Cabecera = encabezado de las listas ----------
    // Barra roja insetada a ancho completo (igual que el modal de Keybinds),
    // titulo en Changa One italic con tracking + outline, watermark FA de la
    // paleta girado a la derecha y recortado, y la migaja del acento VIVO en
    // mono. Sin minimizar y sin equis: se cierra con ESC, clic fuera o el boton
    // del pie (los tres caminos existen para que nunca quede atrapado).
    {
      const ImVec2 h0(p0.x, p0.y);
      const ImVec2 h1(p1.x, p0.y + kHeadH);
      d->AddRectFilled(h0, h1, C32(8, 8, 8, 205), round, ImDrawFlags_RoundCornersTop);

      const ImVec2 rb0(h0.x + 5.0f, h0.y + 6.0f);
      const ImVec2 rb1(h1.x - 5.0f, h0.y + 6.0f + 36.0f);
      DrawRedNavItem(d, rb0, rb1, 0.0f, 1.0f);

      {
        const ImVec2 wmC(rb1.x - 34.0f, (rb0.y + rb1.y) * 0.5f);
        d->PushClipRect(rb0, rb1, true);
        if (g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf53f, wmC, 46.0f,
                                     C32(255, 255, 255, 96), ICON_ROT_MARK);
        else DrawIconThemeStudio(d, wmC, 38.0f, C32(255, 255, 255, 96));
        d->PopClipRect();
      }

      if (g_monoFont) ImGui::PushFont(g_monoFont);
      {
        // La migaja muestra los DOS colores vivos del cliente (acento y barra de
        // acciones) para que el reparto se vea sin abrir la pagina de Acento.
        const ImU32 acc = Visual::Accent(g_visualTheme);
        const ImU32 navc = Visual::Nav(g_visualTheme);
        char hex[64];
        snprintf(hex, sizeof(hex), "#%02X%02X%02X  /  #%02X%02X%02X",
                 (int)((acc >> IM_COL32_R_SHIFT) & 0xFF),
                 (int)((acc >> IM_COL32_G_SHIFT) & 0xFF),
                 (int)((acc >> IM_COL32_B_SHIFT) & 0xFF),
                 (int)((navc >> IM_COL32_R_SHIFT) & 0xFF),
                 (int)((navc >> IM_COL32_G_SHIFT) & 0xFF),
                 (int)((navc >> IM_COL32_B_SHIFT) & 0xFF));
        d->AddText(ImVec2(rb0.x + 14.0f, rb0.y + (36.0f - ImGui::GetTextLineHeight()) * 0.5f),
                   C32(255, 255, 255, 150), hex);
      }
      if (g_monoFont) ImGui::PopFont();

      ImFont* headFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : g_titleFont);
      if (headFont) ImGui::PushFont(headFont);
      {
        const char* up = "THEME STUDIO";
        const float tw = CalcTrackedWidth(up, 0.5f);
        const float ty = rb0.y + (rb1.y - rb0.y - ImGui::GetTextLineHeight()) * 0.5f;
        DrawTrackedOutlinedText(d, ImVec2(rb0.x + (rb1.x - rb0.x - tw) * 0.5f, ty), up,
                                C32(255, 255, 255, 255), C32(10, 4, 6, 230), 2, 0.5f);
      }
      if (headFont) ImGui::PopFont();

      d->AddLine(ImVec2(p0.x, p0.y + kHeadH), ImVec2(p1.x, p0.y + kHeadH), LINE_COL, 1.0f);
    }

// ---------- 2. Sidebar: las 7 paginas ----------
    // El item activo es el nav-item rojo del navbar; los seis llevan el icono
    // como watermark GIRADO a la derecha, mas grande que la fila y recortado por
    // ella, en la misma posicion que los iconos del encabezado y del Config
    // Manager (center = r1.x - 26).
    {
      const float sx0 = p0.x, sy0 = p0.y + kHeadH;
      const float sx1 = p0.x + kSideW;
      d->AddLine(ImVec2(sx1, sy0), ImVec2(sx1, p1.y), LINE_COL, 1.0f);

      if (g_smallFont) ImGui::PushFont(g_smallFont);
      d->AddText(ImVec2(sx0 + 18.0f, sy0 + 14.0f), DIM, T("PAGINAS"));
      if (g_smallFont) ImGui::PopFont();

      auto sideGlyph = [&](ImVec2 gr0, ImVec2 gr1, int i, ImU32 col) {
        const ImVec2 wc(gr1.x - 26.0f, (gr0.y + gr1.y) * 0.5f);
        d->PushClipRect(gr0, gr1, true);
        if (g_iconFont) DrawFontIcon(d, g_iconFont, tsFa[i], wc, 44.0f, col, ICON_ROT_MARK);
        else tsFb[i](d, wc, 36.0f, col);
        d->PopClipRect();
      };

      // 8 filas: el paso baja de 46 a 42px y la fila se queda en 36px para que
      // la pagina NUEVA (Apariencia) entre sin comerse la pista inferior.
      for (int i = 0; i < 8; i++) {
        // `i` = fila del sidebar; `pi` = pagina real que se abre (orden propio).
        const int pi = tsSideOrder[i];
        const ImVec2 r0(sx0 + 10.0f, sy0 + 32.0f + (float)i * 42.0f);
        const ImVec2 r1(sx1 - 10.0f, sy0 + 68.0f + (float)i * 42.0f);
        const bool act = (pg == pi);
        const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
        char sid[24];
        snprintf(sid, sizeof(sid), "tsside%d", i);
        float& ph = HoverAnim(sid);
        EaseHover(ph, hov, dt);
        if (hov) Sound::Hover(sid);
        const float he = Smooth01(ph);

        if (act) {
          DrawRedNavItem(d, r0, r1, he, 1.0f);
          sideGlyph(r0, r1, pi, Visual::OnNav(IM_COL32(255, 255, 255, 118)));
          if (g_boldFont) ImGui::PushFont(g_boldFont);
          d->AddText(ImVec2(r0.x + 16.0f, r0.y + 6.0f), C32(0, 0, 0, 130), tsNames[pi]);
          d->AddText(ImVec2(r0.x + 15.0f, r0.y + 5.0f),
                     Visual::OnNav(IM_COL32(255, 255, 255, 255)), tsNames[pi]);
          if (g_boldFont) ImGui::PopFont();
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(r0.x + 15.0f, r0.y + 22.0f),
                     Visual::OnNav(IM_COL32(255, 255, 255, 190)), tsSubs[pi]);
          if (g_smallFont) ImGui::PopFont();
        } else {
          d->AddRectFilled(r0, r1, hov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
          d->AddRect(r0, r1, hov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
          sideGlyph(r0, r1, pi, C32(255, 255, 255, hov ? 120 : 62));
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          d->AddText(ImVec2(r0.x + 15.0f, r0.y + 5.0f), hov ? SUB_LABEL_HOV : SUB_LABEL, tsNames[pi]);
          if (g_bodyFont) ImGui::PopFont();
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(r0.x + 15.0f, r0.y + 22.0f), SUB_MUTED, tsSubs[pi]);
          if (g_smallFont) ImGui::PopFont();
        }

        if (hov && ImGui::IsMouseClicked(0) && !act) {
          s_tsPage = pi;
          Sound::Play(Sound::Kind::Click);
        }
      }

      // Pista inferior: estado REAL de la sesion (nada inventado). Con 8 paginas
      // la pista baja lo justo para no quedar debajo de la ultima fila.
      {
        const float by = (std::max)(p1.y - 118.0f, sy0 + 32.0f + 8.0f * 42.0f + 16.0f);
        d->AddLine(ImVec2(sx0 + 10.0f, by - 14.0f), ImVec2(sx1 - 10.0f, by - 14.0f), LINE_COL, 1.0f);
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        char l1[64], l2[64], l3[64], l4[64];
        snprintf(l1, sizeof(l1), T("pagina   %d/8 %s"), pg + 1, tsNames[pg]);
        snprintf(l2, sizeof(l2), "motion   %s", g_visualTheme.motion ? "on" : "off");
        snprintf(l3, sizeof(l3), "vel      %.2fx", s.uiAnimSpeed);
        snprintf(l4, sizeof(l4), T("sonido   %s"), s.uiSounds ? "on" : "off");
        d->AddText(ImVec2(sx0 + 10.0f, by), DIM, l1);
        d->AddText(ImVec2(sx0 + 10.0f, by + 16.0f), DIM, l2);
        d->AddText(ImVec2(sx0 + 10.0f, by + 32.0f), DIM, l3);
        d->AddText(ImVec2(sx0 + 10.0f, by + 48.0f), DIM, l4);
        if (g_monoFont) ImGui::PopFont();
      }
    }

// ---------- 3. Contenido: cabecera de la pagina + dos columnas ----------
    // Mismo cuerpo con SCROLL que el modal de Ajustes (barra fina de 4px): las
    // paginas largas (Acento, Degradado) ya no se salen por abajo del modal.
    {
      const float bodyTop = p0.y + kHeadH + 8.0f;
      const float bodyH = (std::max)(120.0f, (p1.y - 40.0f) - bodyTop - 8.0f);
      ImGui::SetCursorScreenPos(ImVec2(p0.x + kSideW + 4.0f, bodyTop));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, C32(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, C32(255, 255, 255, 44));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, C32(255, 255, 255, 70));
      ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, C32(255, 255, 255, 95));
      ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 4.0f);
      // Misma regla que en Ajustes: el cuerpo se dibuja con la lista de la child
      // (la unica que ImGui recorta a su rect); si no, al scrollear la pagina se
      // ve por encima de la cabecera y del pie.
      ImDrawList* dModal = d;
      const bool tsBodyOpen = ImGui::BeginChild("##theme_body",
                                                ImVec2(mW - kSideW - 8.0f, bodyH), false,
                                                s_dropOpenId.empty()
                                                  ? ImGuiWindowFlags_NoBackground
                                                  : (ImGuiWindowFlags_NoBackground |
                                                     ImGuiWindowFlags_NoScrollWithMouse));
      if (tsBodyOpen) {
      d = ImGui::GetWindowDrawList();
      const ImVec2 bo = ImGui::GetCursorScreenPos();
      const float cx0 = bo.x + kPad - 4.0f;
      const float cx1 = p1.x - kPad;
      const float cw = cx1 - cx0;
      const float colGap = 16.0f;
      const float colW = (cw - colGap) * 0.5f;
      const float ax = cx0, bx = cx0 + colW + colGap;
      float cy = bo.y + 6.0f;

      // Cabecera de la pagina = encabezado de las listas (placa + watermark).
      {
        const ImVec2 t0(cx0, cy), t1(cx1, cy + 34.0f);
        d->AddRectFilled(t0, t1, C32(8, 8, 8, 205), 7.0f);
        d->AddRect(t0, t1, SUB_EDGE, 7.0f, 1.0f, 0);
        {
          const ImVec2 wc(t1.x - 26.0f, (t0.y + t1.y) * 0.5f);
          d->PushClipRect(t0, t1, true);
          if (g_iconFont) DrawFontIcon(d, g_iconFont, tsFa[pg], wc, 42.0f,
                                       C32(255, 255, 255, 52), ICON_ROT_MARK);
          else tsFb[pg](d, wc, 34.0f, C32(255, 255, 255, 52));
          d->PopClipRect();
        }
        if (g_boldFont) ImGui::PushFont(g_boldFont);
        {
          const ImVec2 tsz = ImGui::CalcTextSize(tsTitles[pg]);
          d->AddText(ImVec2(t0.x + 16.0f, (t0.y + t1.y - tsz.y) * 0.5f), TXT, tsTitles[pg]);
        }
        if (g_boldFont) ImGui::PopFont();
        cy += 42.0f;
      }
      if (g_smallFont) ImGui::PushFont(g_smallFont);
      d->AddText(ImVec2(cx0, cy), SUB_MUTED, tsDescs[pg]);
      if (g_smallFont) ImGui::PopFont();
      cy += 30.0f;

      float ay = cy, by = cy;

      // Helpers de colocacion: los widgets del sistema mueven el cursor y
      // devuelven la Y siguiente, asi que las dos columnas fluyen solas. Los ids
      // y las claves de hover llevan prefijo "ts" para no chocar con Ajustes.
      auto secTitle = [&](float x, float& y, const char* label) {
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        d->AddText(ImVec2(x, y + 2.0f), C32(96, 102, 110, 255), label);
        if (g_monoFont) ImGui::PopFont();
        y += 21.0f;
      };
      auto cl = [](float v) { return (std::max)(0.0f, (std::min)(1.0f, v)); };

      auto putSwitch = [&](float x, float& y, float w, const char* id, const char* label,
                           const char* help, bool* pVal) {
        const float rh = help ? 42.0f : 34.0f;
        const ImVec2 r0(x, y), r1(x + w, y + rh);
        const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
        char hid[64];
        snprintf(hid, sizeof(hid), "ts_sw_%s", id);
        float& ph = HoverAnim(hid);
        EaseHover(ph, hov, dt);
        if (hov) Sound::Hover(hid);
        d->AddRectFilled(r0, r1, hov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
        d->AddRect(r0, r1, hov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
        if (g_bodyFont) ImGui::PushFont(g_bodyFont);
        d->AddText(ImVec2(r0.x + 12.0f, help ? r0.y + 6.0f
                                            : r0.y + (rh - ImGui::GetTextLineHeight()) * 0.5f),
                   hov ? SUB_LABEL_HOV : SUB_LABEL, label);
        if (g_bodyFont) ImGui::PopFont();
        if (help) {
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(r0.x + 12.0f, r0.y + 24.0f), SUB_MUTED, help);
          if (g_smallFont) ImGui::PopFont();
        }
        ImGui::SetCursorScreenPos(ImVec2(r1.x - 12.0f - 36.0f, r0.y + (rh - 21.0f) * 0.5f));
        CustomSwitch(id, pVal);
        y = y + rh + 7.0f;
      };

      auto putSlider = [&](float x, float& y, float w, const char* label, float* pVal,
                           float mn, float mx, float step, const char* unit) -> bool {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushItemWidth(w);
        const bool ch = CustomSliderCompact(label, pVal, mn, mx, step, unit);
        ImGui::PopItemWidth();
        y = ImGui::GetCursorScreenPos().y + 6.0f;
        return ch;
      };

auto putDropdown = [&](float x, float& y, float w, const char* id, const char* label,
                             int* pSel, const char* const items[], int n) -> bool {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushItemWidth(w);
        const bool ch = CustomDropdown(id, label, pSel, items, n);
        ImGui::PopItemWidth();
        y = ImGui::GetCursorScreenPos().y + 6.0f;
        return ch;
      };

      auto putSegment = [&](float x, float& y, float w, const char* id, const char* label,
                            int* pSel, const char* const items[], int n) -> bool {
        ImGui::SetCursorScreenPos(ImVec2(x, y));
        ImGui::PushItemWidth(w);
        const bool ch = CustomSegmentedControl(id, label, pSel, items, n);
        ImGui::PopItemWidth();
        y = ImGui::GetCursorScreenPos().y + 6.0f;
        return ch;
      };

      // Grupo de botones: hasta 6 chips, 3 por fila, dentro de una tarjeta con
      // su etiqueta. Se usa para presets y acciones rapidas.
      auto chipRow = [&](float x, float& y, float w, const char* id, const char* title,
                         const char* const labels[], int n, auto onPick) {
        const float chH = 30.0f;
        const int perRow = (n > 3) ? 3 : n;
        const int rows = (n + perRow - 1) / perRow;
        const float chW = (w - 24.0f - (float)(perRow - 1) * 6.0f) / (float)perRow;
        const ImVec2 g0(x, y), g1(x + w, y + 22.0f + (float)rows * chH + (float)(rows - 1) * 6.0f + 8.0f);
        d->AddRectFilled(g0, g1, SUB_CARD, 7.0f);
        d->AddRect(g0, g1, SUB_EDGE, 7.0f, 1.0f, 0);
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        d->AddText(ImVec2(g0.x + 12.0f, g0.y + 6.0f), SUB_MUTED, title);
        if (g_monoFont) ImGui::PopFont();
        for (int i = 0; i < n; i++) {
          const int rr = i / perRow, cci = i % perRow;
          const ImVec2 b0(g0.x + 12.0f + (float)cci * (chW + 6.0f),
                          g0.y + 22.0f + (float)rr * (chH + 6.0f));
          const ImVec2 b1(b0.x + chW, b0.y + chH);
          char bid[40];
          snprintf(bid, sizeof(bid), "ts_%s_%d", id, i);
          float& ph = HoverAnim(bid);
          const bool hov = ImGui::IsMouseHoveringRect(b0, b1);
          EaseHover(ph, hov, dt);
          if (hov) Sound::Hover(bid);
          d->AddRectFilled(b0, b1, hov ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
          d->AddRect(b0, b1, hov ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          {
            const ImVec2 ts = ImGui::CalcTextSize(labels[i]);
            d->AddText(ImVec2(b0.x + (chW - ts.x) * 0.5f, b0.y + (chH - ts.y) * 0.5f),
                       hov ? SUB_LABEL_HOV : SUB_LABEL, labels[i]);
          }
          if (g_smallFont) ImGui::PopFont();
          if (hov && ImGui::IsMouseClicked(0)) {
            onPick(i);
            Sound::Play(Sound::Kind::Click);
          }
        }
        y = g1.y + 8.0f;
      };

// Fila de accion: mini icono + etiqueta + ayuda + watermark girado.
      auto putAction = [&](float x, float& y, float w, const char* id, const char* label,
                           const char* help, ImWchar fa,
                           void (*fb)(ImDrawList*, ImVec2, float, ImU32), bool danger, auto onPick) {
        const float rh = 44.0f;
        const ImVec2 r0(x, y), r1(x + w, y + rh);
        const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
        char hid[64];
        snprintf(hid, sizeof(hid), "ts_act_%s", id);
        float& ph = HoverAnim(hid);
        EaseHover(ph, hov, dt);
        if (hov) Sound::Hover(hid);
        const float he = Smooth01(ph);
        d->AddRectFilled(r0, r1, danger ? FadeCol(DANGER_FILL, he)
                                        : (hov ? SUB_CARD_HOV : SUB_CARD), 7.0f);
        d->AddRect(r0, r1, danger ? FadeCol(DANGER_EDGE, he)
                                  : (hov ? SUB_EDGE_HOV : SUB_EDGE), 7.0f, 1.0f, 0);
        const ImU32 icol = danger ? FadeCol(DANGER_TEXT, (std::max)(he, 0.25f))
                                  : (hov ? TXT : SUB);
        const ImVec2 mic(r0.x + 20.0f, r0.y + rh * 0.5f);
        if (g_iconFont) DrawFontIcon(d, g_iconFont, fa, mic, 15.0f, icol, 0.0f);
        else if (fb) fb(d, mic, 14.0f, icol);
        {
          const ImVec2 wc(r1.x - 26.0f, r0.y + rh * 0.5f);
          d->PushClipRect(r0, r1, true);
          if (g_iconFont) DrawFontIcon(d, g_iconFont, fa, wc, 54.0f,
                                       C32(255, 255, 255, hov ? 40 : 22), ICON_ROT_MARK);
          else if (fb) fb(d, wc, 36.0f, C32(255, 255, 255, 24));
          d->PopClipRect();
        }
        if (g_bodyFont) ImGui::PushFont(g_bodyFont);
        d->AddText(ImVec2(r0.x + 38.0f, r0.y + 7.0f),
                   danger ? DANGER_TEXT : (hov ? SUB_LABEL_HOV : SUB_LABEL), label);
        if (g_bodyFont) ImGui::PopFont();
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(r0.x + 38.0f, r0.y + 24.0f), SUB_MUTED, help);
        if (g_smallFont) ImGui::PopFont();
        if (hov && ImGui::IsMouseClicked(0)) onPick();
        y = y + rh + 6.0f;
      };

      // Tarjeta de lectura: titulo mono + lineas de estado REAL.
      auto infoCard = [&](float x, float& y, float w, const char* title,
                          const char* const lines[], int n) {
        const float h = 22.0f + (float)n * 16.0f + 8.0f;
        const ImVec2 i0(x, y), i1(x + w, y + h);
        d->AddRectFilled(i0, i1, SUB_CARD, 7.0f);
        d->AddRect(i0, i1, SUB_EDGE, 7.0f, 1.0f, 0);
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        d->AddText(ImVec2(i0.x + 12.0f, i0.y + 6.0f), SUB_MUTED, title);
        for (int i = 0; i < n; i++) {
          d->AddText(ImVec2(i0.x + 12.0f, i0.y + 22.0f + (float)i * 16.0f), DIM, lines[i]);
        }
        if (g_monoFont) ImGui::PopFont();
        y = i1.y + 8.0f;
      };

      // ---------------------------------------------------------------------
      //  EDITOR DE COLOR reutilizable: barras RGB (una por canal) o color
      //  picker HSV propio (cuadrado SV + carril de matiz). Lo comparten el
      //  acento / color de accion (pagina 0) y los DOS extremos de la rampa del
      //  degradado (pagina 6): un solo dibujo y un solo juego de ids.
      //    `id`      -> ids y claves de hover unicos dentro del modal
      //    `mode`    -> 0 barras RGB, 1 color picker
      //    `rgb`     -> color que se edita (3 floats, se escribe en el sitio)
      //    `pPalIdx` -> si no es null, pasa a 8 ("personalizado") al editar
      //  Devuelve true si el color cambio en este frame.
      // ---------------------------------------------------------------------
      auto putColorEditor = [&](float x, float& y, float w, const char* id,
                                int mode, float* rgb, int* pPalIdx) -> bool {
        bool edited = false;
        auto touch = [&]() { if (pPalIdx) *pPalIdx = 8; };
        if (mode == 0) {
          // Modo clasico: tres barras finas, una por canal. Cualquier edicion
          // marca el color como "personalizado".
          struct Chn { const char* n; int idx; ImU32 fill; };
          const Chn chns[3] = { { "R", 0, C32(235, 92, 92, 255) },
                                { "G", 1, C32(110, 220, 150, 255) },
                                { "B", 2, C32(96, 150, 255, 255) } };
          for (const Chn& ch : chns) {
            char cid[64], kid[64];
            snprintf(cid, sizeof(cid), "%s_bar%d", id, ch.idx);
            snprintf(kid, sizeof(kid), "tsbar_%s_%d", id, ch.idx);
            const float trH = 22.0f;
            const ImVec2 t0(x, y), t1(x + w - 54.0f, y + trH);
            ImGui::SetCursorScreenPos(t0);
            ImGui::PushID(cid);
            ImGui::InvisibleButton("##tsbar", ImVec2(t1.x - t0.x, trH));
            const bool bh = ImGui::IsItemHovered();
            if (bh) Sound::Hover(kid);
            if (ImGui::IsItemActive() && ImGui::IsMouseDown(0)) {
              const float pct = (ImGui::GetIO().MousePos.x - t0.x) / (t1.x - t0.x);
              rgb[ch.idx] = cl(pct);
              touch();
              edited = true;
            }
            ImGui::PopID();
            const float barY = t0.y + (trH - 8.0f) * 0.5f;
            d->AddRectFilled(ImVec2(t0.x, barY), ImVec2(t1.x, barY + 8.0f), SUB_TRACK, 4.0f);
            d->AddRect(ImVec2(t0.x, barY), ImVec2(t1.x, barY + 8.0f), SUB_TRACK_EDGE, 4.0f, 1.0f, 0);
            const float fw = (t1.x - t0.x) * cl(rgb[ch.idx]);
            d->AddRectFilled(ImVec2(t0.x, barY), ImVec2(t0.x + fw, barY + 8.0f), ch.fill, 4.0f);
            d->AddCircleFilled(ImVec2(t0.x + fw, barY + 4.0f), 7.0f,
                               bh ? C32(255, 255, 255, 255) : C32(255, 255, 255, 215), 20);
            d->AddCircleFilled(ImVec2(t0.x + fw, barY + 4.0f), 4.5f, ch.fill, 18);
            if (g_monoFont) ImGui::PushFont(g_monoFont);
            {
              char lbl[24];
              snprintf(lbl, sizeof(lbl), "%s %3d", ch.n, (int)(cl(rgb[ch.idx]) * 255.0f + 0.5f));
              d->AddText(ImVec2(t1.x + 12.0f, t0.y + 4.0f), bh ? SUB_LABEL_HOV : SUB_LABEL, lbl);
            }
            if (g_monoFont) ImGui::PopFont();
            y += 26.0f;
          }
          return edited;
        }

        // Color picker propio: cuadrado SV + carril de matiz, dibujados a mano.
        // El cuadrado SV es UN quad de 4 esquinas (blanco / matiz / negro /
        // negro): la mezcla exacta sin textura ni shader. El carril de matiz
        // son 6 bandas con gradiente vertical.
        float hh, ss, vv;
        ImGui::ColorConvertRGBtoHSV(cl(rgb[0]), cl(rgb[1]), cl(rgb[2]), hh, ss, vv);
        const float railW = 18.0f;
        const float qW = (std::max)(80.0f, w - railW - 12.0f);
        const float qH = 128.0f;
        const ImVec2 q0(x, y), q1(q0.x + qW, q0.y + qH);
        const ImVec2 h0(q1.x + 12.0f, q0.y), h1(h0.x + railW, q1.y);

        float hr, hg, hb;
        ImGui::ColorConvertHSVtoRGB(hh, 1.0f, 1.0f, hr, hg, hb);
        const ImU32 hueCol = C32((int)(hr * 255.0f + 0.5f), (int)(hg * 255.0f + 0.5f),
                                      (int)(hb * 255.0f + 0.5f), 255);

        char svId[64], hueId[64], svKey[64], hueKey[64];
        snprintf(svId, sizeof(svId), "%s_sv", id);
        snprintf(hueId, sizeof(hueId), "%s_hue", id);
        snprintf(svKey, sizeof(svKey), "tssv_%s", id);
        snprintf(hueKey, sizeof(hueKey), "tshue_%s", id);

        ImGui::SetCursorScreenPos(q0);
        ImGui::PushID(svId);
        ImGui::InvisibleButton("##tssv", ImVec2(qW, qH));
        const bool svH = ImGui::IsItemHovered();
        if (svH) Sound::Hover(svKey);
        if (ImGui::IsItemActive() && ImGui::IsMouseDown(0)) {
          const ImVec2 m = ImGui::GetIO().MousePos;
          ss = cl((m.x - q0.x) / qW);
          vv = 1.0f - cl((m.y - q0.y) / qH);
          ImGui::ColorConvertHSVtoRGB(hh, ss, vv, rgb[0], rgb[1], rgb[2]);
          touch();
          edited = true;
        }
        ImGui::PopID();
        d->AddRectFilledMultiColor(q0, q1, C32(255, 255, 255, 255), hueCol,
                                   C32(0, 0, 0, 255), C32(0, 0, 0, 255));
        d->AddRect(q0, q1, C32(255, 255, 255, 36), 6.0f, 1.0f, 0);
        {
          const ImVec2 mk(q0.x + ss * qW, q0.y + (1.0f - vv) * qH);
          d->AddCircleFilled(mk, 7.0f, C32(0, 0, 0, 90), 22);
          d->AddCircle(mk, 7.0f, C32(255, 255, 255, 240), 22, 2.0f);
        }

        ImGui::SetCursorScreenPos(h0);
        ImGui::PushID(hueId);
        ImGui::InvisibleButton("##tshue", ImVec2(railW, qH));
        const bool huH = ImGui::IsItemHovered();
        if (huH) Sound::Hover(hueKey);
        if (ImGui::IsItemActive() && ImGui::IsMouseDown(0)) {
          const float pct = cl((ImGui::GetIO().MousePos.y - h0.y) / (h1.y - h0.y));
          hh = (std::min)(0.999f, pct);
          ImGui::ColorConvertHSVtoRGB(hh, ss, vv, rgb[0], rgb[1], rgb[2]);
          touch();
          edited = true;
        }
        ImGui::PopID();
        for (int i = 0; i < 6; i++) {
          float a0, a1, a2, b0, b1, b2;
          ImGui::ColorConvertHSVtoRGB((float)i / 6.0f, 1.0f, 1.0f, a0, a1, a2);
          ImGui::ColorConvertHSVtoRGB((float)(i + 1) / 6.0f, 1.0f, 1.0f, b0, b1, b2);
          const ImU32 cA = C32((int)(a0 * 255.0f + 0.5f), (int)(a1 * 255.0f + 0.5f),
                                    (int)(a2 * 255.0f + 0.5f), 255);
          const ImU32 cB = C32((int)(b0 * 255.0f + 0.5f), (int)(b1 * 255.0f + 0.5f),
                                    (int)(b2 * 255.0f + 0.5f), 255);
          const float y0 = h0.y + (h1.y - h0.y) * (float)i / 6.0f;
          const float y1 = h0.y + (h1.y - h0.y) * (float)(i + 1) / 6.0f;
          d->AddRectFilledMultiColor(ImVec2(h0.x, y0), ImVec2(h1.x, y1), cA, cA, cB, cB);
        }
        d->AddRect(h0, h1, C32(255, 255, 255, 36), 5.0f, 1.0f, 0);
        {
          const float ky = h0.y + hh * (h1.y - h0.y);
          d->AddRectFilled(ImVec2(h0.x - 3.0f, ky - 2.0f), ImVec2(h1.x + 3.0f, ky + 2.0f),
                           C32(255, 255, 255, 235), 2.0f);
          d->AddRect(ImVec2(h0.x - 3.5f, ky - 2.5f), ImVec2(h1.x + 3.5f, ky + 2.5f),
                     C32(0, 0, 0, 170), 2.0f, 1.0f, 0);
        }
        y = (std::max)(q1.y, h1.y) + 10.0f;
        return edited;
      };


// ===================== PAGINA 0 · ACENTO =====================
      if (pg == 0) {
        // ---- Objetivo del editor ----
        // Un solo editor (paleta, presets, barras RGB y color picker) para los DOS
        // colores del cliente: el acento global y el color de ACCION (la barra del
        // navbar y todo lo que la usa: botones de modales, switches, chips, dots).
        int tgtSel = (s_tsAccentTarget == 1) ? 1 : 0;
        {
          const char* tgtNames[2] = { T("Acento general"), T("Barra de acciones") };
          if (putSegment(ax, ay, colW, "ts_acctarget", T("Objetivo del editor"), &tgtSel, tgtNames, 2)) {
            s_tsAccentTarget = tgtSel;
            // Editar el color de la barra implica dejar de seguir al acento.
            if (tgtSel == 1) s.navFollowsAccent = false;
            Sound::Play(Sound::Kind::Toggle);
          }
        }
        const bool tgtNav = (tgtSel == 1);
        // Punteros al color objetivo: todo el editor escribe aqui.
        float* tgtRGB = tgtNav ? s.navColor : s.customAccentColor;
        int& tgtIdx = tgtNav ? s.navPreset : s.themeBaseColor;
        const ImVec4* tgtPal = tgtNav ? NAV_PRESETS : SWATCH_COLORS;

        if (tgtNav) {
          // Volver a atar la barra al acento devuelve el editor al acento (si no,
          // estarias editando un color que la barra ya no usa). putSwitch no
          // devuelve nada: se compara el valor antes/despues.
          const bool followBefore = s.navFollowsAccent;
          putSwitch(ax, ay, colW, "tsnavfollow", T("Seguir al acento"),
                    T("la barra de acciones usa el color del acento"), &s.navFollowsAccent);
          if (!followBefore && s.navFollowsAccent) {
            s_tsAccentTarget = 0;
            Sound::Play(Sound::Kind::Toggle);
          }
        }

        // ---- Columna izquierda: paleta lista + presupuestos ----
        secTitle(ax, ay, tgtNav ? T("paleta de accion") : "paleta base");
        {
          const float swH = 56.0f, swGap = 8.0f;
          const int perRow = 5;
          const float swW = (colW - (float)(perRow - 1) * swGap) / (float)perRow;
          for (int i = 0; i < 9; i++) {
            const int rr = i / perRow, cc = i % perRow;
            const ImVec2 s0(ax + (float)cc * (swW + swGap), ay + (float)rr * (swH + swGap));
            const ImVec2 s1(s0.x + swW, s0.y + swH);
            char sid[24];
            snprintf(sid, sizeof(sid), "tssw%d", i);
            ImGui::SetCursorScreenPos(s0);
            ImGui::PushID(sid);
            ImGui::InvisibleButton("##tssw", ImVec2(swW, swH));
            const bool hov = ImGui::IsItemHovered();
            if (ImGui::IsItemClicked()) {
              tgtIdx = i;
              // Elegir una paleta sincroniza tambien el color personalizado: las
              // barras RGB y el color picker muestran SIEMPRE el color activo.
              if (i < 8) {
                tgtRGB[0] = tgtPal[i].x;
                tgtRGB[1] = tgtPal[i].y;
                tgtRGB[2] = tgtPal[i].z;
              }
              Sound::Play(Sound::Kind::Toggle);
            }
            ImGui::PopID();
            if (hov) Sound::Hover(sid);

            const bool sel = (tgtIdx == i);
            const float c0 = (std::max)(0.0f, (std::min)(1.0f, tgtRGB[0]));
            const float c1 = (std::max)(0.0f, (std::min)(1.0f, tgtRGB[1]));
            const float c2 = (std::max)(0.0f, (std::min)(1.0f, tgtRGB[2]));
            const ImU32 fill = (i < 8) ? U32(tgtPal[i])
                                       : U32(ImVec4(c0, c1, c2, 1.0f));
            d->AddRectFilled(s0, s1, fill, 10.0f);
            d->AddRect(s0, s1, hov ? C32(255, 255, 255, 90) : C32(255, 255, 255, 36),
                       10.0f, 1.0f, 0);
            // El noveno cuadro es "personalizado": se marca con el glifo de la
            // paleta para que no lea como un gris mas de la lista.
            if (i == 8) {
              const ImVec2 mc((s0.x + s1.x) * 0.5f, (s0.y + s1.y) * 0.5f);
              d->AddCircleFilled(mc, 10.0f, C32(0, 0, 0, 96), 20);
              if (g_iconFont) DrawFontIcon(d, g_iconFont, (ImWchar)0xf53f, mc, 14.0f,
                                           C32(255, 255, 255, 215), 0.0f);
              else DrawIconThemeStudio(d, mc, 14.0f, C32(255, 255, 255, 215));
            }
            if (sel) {
              if (g_visualTheme.glow > 0.01f)
                Visual::OuterGlow(d, ImVec2(s0.x - 2.0f, s0.y - 2.0f), ImVec2(s1.x + 2.0f, s1.y + 2.0f),
                                  13.0f, Visual::Accent(g_visualTheme, 0.35f * g_visualTheme.glow), 1.0f, 4.0f);
              d->AddRect(ImVec2(s0.x - 2.0f, s0.y - 2.0f), ImVec2(s1.x + 2.0f, s1.y + 2.0f),
                         Visual::Accent(g_visualTheme, 1.0f), 12.0f, 1.8f, 0);
              d->AddCircleFilled(ImVec2(s1.x - 10.0f, s1.y - 10.0f), 6.0f, C32(16, 20, 26, 220), 18);
              d->AddCircleFilled(ImVec2(s1.x - 10.0f, s1.y - 10.0f), 4.0f,
                                 Visual::Accent(g_visualTheme, 1.0f), 16);
            }
          }
          ay += 2.0f * (swH + swGap) + 4.0f;
        }

        // Presets de acento: escriben el color personalizado del usuario.
        {
          const char* presetNames[6] = { "Menta", "Navbar", "Cian", "Violeta", "Ambar", "Blanco" };
          static const float presets[6][3] = {
            { 0.561f, 0.953f, 0.839f }, { 0.529f, 0.859f, 0.984f }, { 0.400f, 0.850f, 0.960f },
            { 0.600f, 0.480f, 0.980f }, { 0.980f, 0.720f, 0.320f }, { 0.945f, 0.957f, 0.961f }
          };
          chipRow(ax, ay, colW, "tsaccentpreset", tgtNav ? T("presets de accion") : T("presets de acento"),
                  presetNames, 6, [&](int i) {
            if (i == 1) {
              // "Navbar" = el color de ACCION VIVO, no un valor fijo: la barra
              // lleva el celeste de marca, asi que el chip tiene que darlo a el.
              tgtRGB[0] = g_visualTheme.nav.x;
              tgtRGB[1] = g_visualTheme.nav.y;
              tgtRGB[2] = g_visualTheme.nav.z;
            } else {
              tgtRGB[0] = presets[i][0];
              tgtRGB[1] = presets[i][1];
              tgtRGB[2] = presets[i][2];
            }
            tgtIdx = 8;
            s.uiRainbow = false;
            Sound::Play(Sound::Kind::Toggle);
          });
        }

        // Estado real del color objetivo (hex, canales y de donde sale).
        {
          char l1[48], l2[48], l3[48];
          // El hex sale del color VIVO que esta usando el render (con el arcoiris
          // y la paleta ya aplicados), no de un valor dormido.
          const ImU32 live = tgtNav ? Visual::Nav(g_visualTheme) : Visual::Accent(g_visualTheme);
          const int aR = (int)((live >> IM_COL32_R_SHIFT) & 0xFF);
          const int aG = (int)((live >> IM_COL32_G_SHIFT) & 0xFF);
          const int aB = (int)((live >> IM_COL32_B_SHIFT) & 0xFF);
          snprintf(l1, sizeof(l1), "hex      #%02X%02X%02X", aR, aG, aB);
          snprintf(l2, sizeof(l2), "rgb      %d / %d / %d", aR, aG, aB);
          // El origen se nombra por indice de paleta: sin datos inventados.
          if (tgtNav) {
            if (s.navFollowsAccent) snprintf(l3, sizeof(l3), T("origen   sigue al acento"));
            else if (s.navPreset == 8) snprintf(l3, sizeof(l3), "origen   personalizado");
            else snprintf(l3, sizeof(l3), T("origen   accion [%d]"), s.navPreset);
          } else {
            if (s.themeBaseColor == 8) snprintf(l3, sizeof(l3), "origen   personalizado");
            else snprintf(l3, sizeof(l3), "origen   paleta [%d]", s.themeBaseColor);
          }
          const char* lines[3] = { l1, l2, l3 };
          infoCard(ax, ay, colW, tgtNav ? T("accion en uso") : T("acento en uso"), lines, 3);
        }
        // (la columna derecha del acento sigue justo debajo; este bloque se
        // cierra al final de la pagina 0 para no dejar codigo suelto.)

// ---- Columna derecha: editor del acento con DOS modos ----
        int accMode = (s.accentEditMode == 1) ? 1 : 0;
        const char* accModes[2] = { T("Barras RGB"), "Color picker" };
        if (putSegment(bx, by, colW, "ts_accentmode", tgtNav ? T("Editor del color de accion") : T("Editor del acento"), &accMode, accModes, 2)) {
          s.accentEditMode = accMode;
          Sound::Play(Sound::Kind::Toggle);
        }
        secTitle(bx, by, accMode == 0 ? (tgtNav ? T("canales de la accion") : T("canales del acento")) : "matiz / saturacion / valor");

        // Editor unico (mismo dibujo que el de la pagina 6): barras RGB o color
        // picker propio. Al editar, el color objetivo pasa a "personalizado".
        putColorEditor(bx, by, colW, "tsAccent", accMode, tgtRGB, &tgtIdx);


        putSwitch(bx, by, colW, "rainbow", "Acento arcoiris",
                  T("rota el matiz de toda la interfaz"), &s.uiRainbow);
        {
          char l1[48], l2[48], l3[48];
          snprintf(l1, sizeof(l1), T("objetivo %s"), tgtNav ? T("barra de acciones") : "acento general");
          snprintf(l2, sizeof(l2), "editor   %s", accMode == 0 ? T("barras rgb") : "picker hsv");
          snprintf(l3, sizeof(l3), "rainbow  %s", s.uiRainbow ? "on" : "off");
          const char* lines[3] = { l1, l2, l3 };
          infoCard(bx, by, colW, T("editor de color"), lines, 3);
        }
        // Muestra en vivo de los DOS colores del cliente: el acento y la barra de
        // acciones, cada uno con su hex, para que se vea de un vistazo el reparto.
        {
          const float mx = (std::min)(colW * 0.5f - 8.0f, 210.0f);
          const float mh = 54.0f;
          const int tgtBox = tgtNav ? 1 : 0;
          // g_visualTheme guarda los colores VIVOS (con paleta y arcoiris ya
          // aplicados), asi que la muestra nunca miente.
          const ImVec4 pair[2] = { g_visualTheme.accent, g_visualTheme.nav };
          for (int i = 0; i < 2; i++) {
            const ImVec2 m0(bx + (float)i * (mx + 16.0f), by);
            const ImVec2 m1(m0.x + mx, m0.y + mh);
            d->AddRectFilled(m0, m1, SUB_CARD, 8.0f);
            d->AddRect(m0, m1, i == tgtBox ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
            const ImU32 c = U32(pair[i]);
            d->AddRectFilled(ImVec2(m0.x + 10.0f, m0.y + 14.0f), ImVec2(m0.x + 36.0f, m0.y + 40.0f), c, 6.0f);
            d->AddRect(ImVec2(m0.x + 10.0f, m0.y + 14.0f), ImVec2(m0.x + 36.0f, m0.y + 40.0f),
                       C32(255, 255, 255, 40), 6.0f, 1.0f, 0);
            if (g_monoFont) ImGui::PushFont(g_monoFont);
            d->AddText(ImVec2(m0.x + 44.0f, m0.y + 12.0f), SUB_LABEL,
                       i == 0 ? "acento general" : T("barra de acciones"));
            char hx[24];
            snprintf(hx, sizeof(hx), "#%02X%02X%02X",
                     (int)((c >> IM_COL32_R_SHIFT) & 0xFF), (int)((c >> IM_COL32_G_SHIFT) & 0xFF),
                     (int)((c >> IM_COL32_B_SHIFT) & 0xFF));
            d->AddText(ImVec2(m0.x + 44.0f, m0.y + 28.0f), DIM, hx);
            if (g_monoFont) ImGui::PopFont();
          }
          by += mh + 8.0f;
        }
      }

// ===================== PAGINA 1 · VENTANA =====================
      if (pg == 1) {
        secTitle(ax, ay, T("curvatura de ventanas"));
        int rnd = (s.windowRounding <= 3.5f) ? 0
                : (s.windowRounding <= 11.5f ? 1 : (s.windowRounding <= 19.5f ? 2 : 3));
        const char* rndNames[4] = { "Recta", "Media", T("Suave"), "Extra" };
        if (putSegment(ax, ay, colW, "ts_round", T("Curvatura de las listas"), &rnd, rndNames, 4)) {
          s.windowRounding = (rnd == 0) ? 4.0f : (rnd == 1 ? 8.0f : (rnd == 2 ? 16.0f : 24.0f));
          Sound::Play(Sound::Kind::Toggle);
        }
        // Radio exacto: manda sobre el grupo de botones y se refleja en el al
        // instante en todas las ventanas del ClickGUI (0 = esquinas rectas).
        putSlider(ax, ay, colW, "Radio exacto", &s.windowRounding, 0.0f, 24.0f, 1.0f, "px");

        // Vista previa REAL: una ventana en miniatura con el mismo radio, la
        // misma banda de cabecera y el mismo filo que las ventanas del menu.
        secTitle(ax, ay, T("vista previa del radio"));
        {
          const float pvH = 116.0f;
          const ImVec2 v0(ax, ay), v1(ax + colW, ay + pvH);
          d->AddRectFilled(v0, v1, C32(255, 255, 255, 7), 9.0f);
          d->AddRect(v0, v1, SUB_EDGE, 9.0f, 1.0f, 0);
          const float r = (std::max)(0.0f, (std::min)(40.0f, s.windowRounding));
          const ImVec2 w0(v0.x + 16.0f, v0.y + 14.0f), w1(v1.x - 16.0f, v1.y - 14.0f);
          d->AddRectFilled(w0, w1, C32(8, 8, 8, 214), r);
          d->AddRect(w0, w1, C32(255, 255, 255, 42), r, 1.0f, 0);
          {
            const float cut = (std::max)(0.0f, r - 11.0f);
            d->AddRectFilled(ImVec2(w0.x + cut, w0.y), ImVec2(w1.x - cut, w0.y + 22.0f),
                             C32(0, 0, 0, 44), r, ImDrawFlags_RoundCornersTop);
            d->AddLine(ImVec2(w0.x + cut, w0.y + 22.0f), ImVec2(w1.x - cut, w0.y + 22.0f),
                       C32(255, 255, 255, 18), 1.0f);
          }
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(w0.x + 10.0f, w0.y + 4.0f), SUB, "Combat");
          if (g_smallFont) ImGui::PopFont();
          // Fila de modulo (con el radio real de las filas = r - 1 clamps at 7).
          {
            const ImVec2 f0(w0.x + 8.0f, w0.y + 28.0f), f1(w1.x - 8.0f, w0.y + 50.0f);
            const float fr = (std::max)(0.0f, (std::min)(7.0f, r - 1.0f));
            d->AddRectFilled(f0, f1, SUB_CARD, fr);
            d->AddRect(f0, f1, SUB_EDGE, fr, 1.0f, 0);
            d->AddRectFilled(ImVec2(f0.x + 8.0f, f0.y + 6.0f), ImVec2(f0.x + 12.0f, f1.y - 6.0f),
                             Visual::Accent(g_visualTheme, 0.85f), 2.0f);
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            d->AddText(ImVec2(f0.x + 20.0f, f0.y + 5.0f), SUB_LABEL, "KillAura");
            if (g_smallFont) ImGui::PopFont();
          }
          // Boton rojo del navbar en miniatura (mismo radio).
          {
            const float br = (std::max)(0.0f, (std::min)(7.0f, r * 0.5f));
            const ImVec2 b0(w0.x + 8.0f, w0.y + 56.0f), b1(w0.x + 74.0f, w0.y + 56.0f + 22.0f);
            d->AddRectFilled(b0, b1, SUB_RED, br);
            d->AddRect(b0, b1, C32(0, 0, 0, 140), br, 1.0f, 0);
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            {
              const ImVec2 ts = ImGui::CalcTextSize(T("Aplicar"));
              d->AddText(ImVec2(b0.x + ((b1.x - b0.x) - ts.x) * 0.5f, b0.y + 4.0f),
                         Visual::OnNav(IM_COL32(255, 255, 255, 255)), T("Aplicar"));
            }
            if (g_smallFont) ImGui::PopFont();
          }
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          {
            char rl[32];
            snprintf(rl, sizeof(rl), "radio %.0f px", s.windowRounding);
            const ImVec2 ts = ImGui::CalcTextSize(rl);
            d->AddText(ImVec2(w1.x - 10.0f - ts.x, w1.y - 18.0f), DIM, rl);
          }
          if (g_monoFont) ImGui::PopFont();
          ay = v1.y + 10.0f;
        }

        {
          char l1[48], l2[48], l3[48];
          snprintf(l1, sizeof(l1), "radio    %.0f px", s.windowRounding);
          snprintf(l2, sizeof(l2), T("lista    %s"), rndNames[rnd]);
          snprintf(l3, sizeof(l3), T("afecta   las 6 listas del ClickGUI"));
          const char* lines[3] = { l1, l2, l3 };
          infoCard(ax, ay, colW, T("ventana del cliente"), lines, 3);
        }
        // (la columna derecha del acabado sigue justo debajo).

// ---- Columna derecha: acabado de las superficies del cliente ----
        secTitle(bx, by, T("acabado de las superficies"));
        putSlider(bx, by, colW, "Glow", &s.glowIntensity, 0.0f, 100.0f, 1.0f, "%");
        putSlider(bx, by, colW, "Desenfoque", &s.blurIntensity, 0.0f, 32.0f, 1.0f, "px");
        {
          float glassPct = (std::max)(12.0f, (std::min)(90.0f, s.glassOpacity * 100.0f));
          if (putSlider(bx, by, colW, "Opacidad", &glassPct, 12.0f, 90.0f, 1.0f, "%"))
            s.glassOpacity = glassPct / 100.0f;
          float shPct = cl(s.glassShadowIntensity) * 100.0f;
          if (putSlider(bx, by, colW, "Sombra", &shPct, 0.0f, 100.0f, 1.0f, "%"))
            s.glassShadowIntensity = shPct / 100.0f;
          float bdPct = (std::max)(3.0f, (std::min)(70.0f, s.glassBorderOpacity * 100.0f));
          if (putSlider(bx, by, colW, T("Borde"), &bdPct, 3.0f, 70.0f, 1.0f, "%"))
            s.glassBorderOpacity = bdPct / 100.0f;
          float satPct = (std::max)(50.0f, (std::min)(200.0f, s.glassSaturation * 100.0f));
          if (putSlider(bx, by, colW, "Saturacion", &satPct, 50.0f, 200.0f, 1.0f, "%"))
            s.glassSaturation = satPct / 100.0f;
        }

        // Presets de acabado: escriben el mismo grupo de ajustes reales.
        {
          const char* glassNames[3] = { "Sobrio", "Equilibrado", "Cristal" };
          chipRow(bx, by, colW, "tsglasspreset", T("presets de acabado"), glassNames, 3, [&](int i) {
            if (i == 0) {
              s.glassOpacity = 0.22f; s.glassShadowIntensity = 0.18f;
              s.glassBorderOpacity = 0.12f; s.glassSaturation = 1.00f; s.glowIntensity = 30.0f;
            } else if (i == 1) {
              s.glassOpacity = 0.34f; s.glassShadowIntensity = 0.30f;
              s.glassBorderOpacity = 0.16f; s.glassSaturation = 1.25f; s.glowIntensity = 55.0f;
            } else {
              s.glassOpacity = 0.48f; s.glassShadowIntensity = 0.45f;
              s.glassBorderOpacity = 0.26f; s.glassSaturation = 1.60f; s.glowIntensity = 80.0f;
            }
            Sound::Play(Sound::Kind::Toggle);
            HUD::Notify(T("Acabado aplicado"), glassNames[i], 2.0f, HUD::ToastKind::Success);
          });
        }

        {
          char l1[56], l2[56], l3[56];
          snprintf(l1, sizeof(l1), T("opacidad %.0f%%   sombra %.0f%%"),
                   s.glassOpacity * 100.0f, s.glassShadowIntensity * 100.0f);
          snprintf(l2, sizeof(l2), "borde    %.0f%%   sat %.2fx",
                   s.glassBorderOpacity * 100.0f, s.glassSaturation);
          snprintf(l3, sizeof(l3), "blur     %.0f px (%s)",
                   s.blurIntensity, s.backgroundBlur ? "visible" : T("oculto sin fondo blur"));
          const char* lines[3] = { l1, l2, l3 };
          infoCard(bx, by, colW, "superficies", lines, 3);
        }
      }

// ===================== PAGINA 2 · EFECTOS =====================
      // ===================== PAGINA 7 · APARIENCIA =====================
      // El Button Group del modo OSCURO / CLARO: el ajuste que manda en TODOS
      // los colores del cliente. Va el primero de la columna izquierda (es el
      // control principal de la pagina) y debajo lleva una MUESTRA de los dos
      // temas, dibujada con los literales de cada uno.
      if (pg == 7) {
        secTitle(ax, ay, T("modo de apariencia"));
        ImGui::SetCursorScreenPos(ImVec2(ax, ay));
        ImGui::PushItemWidth(colW);
        if (CustomAppearanceGroup("ts_appearance", &s.themeMode, &s.themeDarkMode)) {
          const char* modeMsg = (s.themeMode == 2) ? T("Modo negro") : (s.themeMode == 1 ? T("Modo oscuro") : T("Modo claro"));
          HUD::Notify(modeMsg, T("apariencia del cliente actualizada"), 1.6f, HUD::ToastKind::Info);
        }
        ImGui::PopItemWidth();
        ay = ImGui::GetCursorScreenPos().y + 2.0f;

        // Muestra de los TRES temas. Ojo: aqui NO se usa C32 a proposito -- las
        // tres partes tienen que verse igual en cualquier modo (la clara clara,
        // la oscura oscura y la negra negra), que es exactamente lo que enseña la eleccion.
        secTitle(ax, ay, T("muestra de los tres temas"));
        {
          const float pvH = 78.0f;
          const float pvW = (colW - 16.0f) / 3.0f;
          const ImU32 navCol = Visual::Nav(g_visualTheme);
          for (int i = 0; i < 3; i++) {
            const ImVec2 v0(ax + (float)i * (pvW + 8.0f), ay), v1(v0.x + pvW, ay + pvH);
            ImU32 mBg, mCard, mEdge, mText, mMuted;
            if (i == 0) { // Claro
              mBg    = IM_COL32(248, 249, 251, 255);
              mCard  = IM_COL32(255, 255, 255, 255);
              mEdge  = IM_COL32(90, 98, 112, 62);
              mText  = IM_COL32(24, 28, 34, 255);
              mMuted = IM_COL32(96, 104, 116, 255);
            } else if (i == 1) { // Oscuro
              mBg    = IM_COL32(12, 13, 16, 255);
              mCard  = IM_COL32(26, 28, 34, 255);
              mEdge  = IM_COL32(255, 255, 255, 26);
              mText  = IM_COL32(241, 244, 245, 255);
              mMuted = IM_COL32(148, 155, 165, 255);
            } else { // Negro OLED
              mBg    = IM_COL32(0, 0, 0, 255);
              mCard  = IM_COL32(8, 8, 10, 255);
              mEdge  = IM_COL32(255, 255, 255, 38);
              mText  = IM_COL32(255, 255, 255, 255);
              mMuted = IM_COL32(160, 165, 175, 255);
            }
            const bool act = (s.themeMode == i);
            d->AddRectFilled(v0, v1, mBg, 7.0f);
            d->AddRect(v0, v1, act ? Visual::ScaleAlpha(navCol, 0.95f) : mEdge, 7.0f,
                       act ? 1.6f : 1.0f, 0);
            // Barra de accion en miniatura + una fila de la lista.
            d->AddRectFilled(ImVec2(v0.x + 6.0f, v0.y + 8.0f), ImVec2(v1.x - 6.0f, v0.y + 20.0f),
                             navCol, 4.0f);
            const ImVec2 f0(v0.x + 6.0f, v0.y + 24.0f), f1(v1.x - 6.0f, v0.y + 38.0f);
            d->AddRectFilled(f0, f1, mCard, 4.0f);
            d->AddRect(f0, f1, mEdge, 4.0f, 1.0f, 0);
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            d->AddText(ImVec2(f0.x + 4.0f, f0.y + 2.0f), mText, "KillAura");
            const char* sampleLabel = (i == 0) ? T("Claro") : (i == 1 ? T("Oscuro") : T("Negro"));
            d->AddText(ImVec2(v0.x + 6.0f, v0.y + 46.0f), mMuted, sampleLabel);
            if (g_smallFont) ImGui::PopFont();
            if (act) d->AddCircleFilled(ImVec2(v1.x - 11.0f, v0.y + 14.0f), 3.0f, mText);

            if (ImGui::IsMouseHoveringRect(v0, v1) && ImGui::IsMouseClicked(0) && !act) {
              s.themeMode = i;
              s.themeDarkMode = (i != 0);
              Sound::Play(Sound::Kind::Toggle);
              const char* modeMsg = (i == 2) ? T("Modo negro") : (i == 1 ? T("Modo oscuro") : T("Modo claro"));
              HUD::Notify(modeMsg, T("apariencia del cliente actualizada"), 1.6f, HUD::ToastKind::Info);
            }
          }
          ay += pvH + 10.0f;
        }

        // ---- Columna derecha: estado REAL del tema + vuelta al modo de fabrica.
        secTitle(bx, by, T("estado del tema"));
        {
          const ImU32 acc = Visual::Accent(g_visualTheme);
          const ImU32 navc = Visual::Nav(g_visualTheme);
          char l1[72], l2[72], l3[72], l4[72];
          const char* modeName = (s.themeMode == 2) ? T("negro (oled)") : (s.themeMode == 1 ? T("oscuro (de fabrica)") : T("claro"));
          snprintf(l1, sizeof(l1), T("modo      %s"), modeName);
          snprintf(l2, sizeof(l2), "acento    #%02X%02X%02X",
                   (int)((acc >> IM_COL32_R_SHIFT) & 0xFF), (int)((acc >> IM_COL32_G_SHIFT) & 0xFF),
                   (int)((acc >> IM_COL32_B_SHIFT) & 0xFF));
          snprintf(l3, sizeof(l3), "accion    #%02X%02X%02X",
                   (int)((navc >> IM_COL32_R_SHIFT) & 0xFF), (int)((navc >> IM_COL32_G_SHIFT) & 0xFF),
                   (int)((navc >> IM_COL32_B_SHIFT) & 0xFF));
          snprintf(l4, sizeof(l4), T("el juego  colores intactos"));
          const char* lines[4] = { l1, l2, l3, l4 };
          infoCard(bx, by, colW, T("apariencia del cliente"), lines, 4);
        }
        putAction(bx, by, colW, "ts_appdark", T("Volver al modo oscuro"),
                  T("la apariencia de fabrica del cliente"), (ImWchar)0xf186, DrawIconThemeStudio,
                  false, [&]() {
                    s.themeMode = 1;
                    s.themeDarkMode = true;
                    HUD::Notify(T("Modo oscuro"), T("apariencia del cliente actualizada"),
                                1.6f, HUD::ToastKind::Info);
                  });
      }

// ===================== PAGINA 2 · EFECTOS =====================
      if (pg == 2) {
        // ---- Columna izquierda: que hace el telon ----
        secTitle(ax, ay, T("composicion del fondo"));
        putSwitch(ax, ay, colW, "bgblur", T("Desenfoque de fondo"),
                  T("muestra el frame del juego desenfocado"), &s.backgroundBlur);
        putSwitch(ax, ay, colW, "bgnoise", T("Ruido de fondo"),
                  T("grano fino determinista sobre el telon"), &s.backgroundNoise);
        putSwitch(ax, ay, colW, "bghaze", "Halo animado",
                  T("lavado de acento que respira en la mitad superior"), &s.animatedHaze);

        secTitle(ax, ay, T("intensidades"));
        putSlider(ax, ay, colW, "Grano", &s.noiseAmount, 0.0f, 100.0f, 1.0f, "%");
        putSlider(ax, ay, colW, T("Viñeta"), &s.vignette, 0.0f, 100.0f, 1.0f, "%");

        // Vista previa en miniatura del telon: aplica las MISMAS formulas que
        // DrawMenuBackdrop (halo, grano y viñeta) para que el efecto se entienda
        // antes de cerrar el modal.
        secTitle(ax, ay, T("muestra del telon"));
        {
          const float pvH = 104.0f;
          const ImVec2 v0(ax, ay), v1(ax + colW, ay + pvH);
          d->AddRectFilled(v0, v1, IM_COL32(4, 5, 8, 210), 9.0f);
          d->PushClipRect(v0, v1, true);
          // Halo de acento (misma alfa que el telon real, escalada a la muestra).
          if (s.animatedHaze) {
            const float tt = (float)ImGui::GetTime();
            const float breathe = 0.5f + 0.5f * sinf(tt * 0.55f);
            const float hz = (std::max)(0.0f, (std::min)(1.0f, s.glowIntensity / 100.0f));
            d->AddRectFilledMultiColor(
                v0, ImVec2(v1.x, v0.y + pvH * 0.55f),
                Visual::Accent(g_visualTheme, 0.20f * hz * breathe),
                Visual::Accent(g_visualTheme, 0.08f * hz * breathe),
                Visual::Accent(g_visualTheme, 0.0f), Visual::Accent(g_visualTheme, 0.0f));
          }
          // Grano (misma densidad que el ajuste).
          if (s.backgroundNoise) {
            const int pts = (int)(46.0f * (std::max)(0.0f, (std::min)(1.0f, s.noiseAmount / 100.0f)));
            for (int i = 0; i < pts; i++) {
              const float fx = fmodf(i * 0.137f, 1.0f), fy = fmodf(i * 0.271f, 1.0f);
              d->AddCircleFilled(ImVec2(v0.x + fx * (v1.x - v0.x), v0.y + fy * pvH), 1.0f,
                                 IM_COL32(255, 255, 255, 26), 4);
            }
          }
          // Viñeta (mismas 4 bandas).
          if (s.vignette > 0.5f) {
            const float vv = (std::max)(0.0f, (std::min)(1.0f, s.vignette / 100.0f));
            const ImU32 ve = IM_COL32(0, 0, 0, (int)(128.0f * vv));
            const ImU32 vz = C32(0, 0, 0, 0);
            const float bw = (v1.x - v0.x) * 0.30f, bh = pvH * 0.32f;
            d->AddRectFilledMultiColor(v0, ImVec2(v1.x, v0.y + bh), ve, ve, vz, vz);
            d->AddRectFilledMultiColor(ImVec2(v0.x, v1.y - bh), v1, vz, vz, ve, ve);
            d->AddRectFilledMultiColor(v0, ImVec2(v0.x + bw, v1.y), ve, vz, vz, ve);
            d->AddRectFilledMultiColor(ImVec2(v1.x - bw, v0.y), v1, vz, ve, ve, vz);
          }
          d->PopClipRect();
          d->AddRect(v0, v1, SUB_EDGE, 9.0f, 1.0f, 0);
          ay = v1.y + 10.0f;
        }
        // ---- Columna derecha: presets, informacion y restablecer ----
        {
          const char* bgNames[4] = { T("Limpio"), T("Estandar"), T("Cinematico"), T("Marca de agua") };
          chipRow(bx, by, colW, "tsbgpreset", T("presets de fondo"), bgNames, 4, [&](int i) {
            if (i == 0) {
              s.backgroundBlur = false; s.backgroundNoise = false;
              s.animatedHaze = false;   s.vignette = 0.0f;   s.noiseAmount = 100.0f;
            } else if (i == 1) {
              s.backgroundBlur = true;  s.backgroundNoise = true;
              s.animatedHaze = true;    s.vignette = 25.0f;  s.noiseAmount = 60.0f;
            } else if (i == 2) {
              s.backgroundBlur = true;  s.backgroundNoise = true;
              s.animatedHaze = true;    s.vignette = 70.0f;  s.noiseAmount = 100.0f;
            } else {
              // T("Marca de agua"): todo apagado salvo un halo suave.
              s.backgroundBlur = false; s.backgroundNoise = false;
              s.animatedHaze = true;    s.vignette = 0.0f;   s.noiseAmount = 100.0f;
            }
            Sound::Play(Sound::Kind::Toggle);
            HUD::Notify(T("Fondo aplicado"), bgNames[i], 2.0f, HUD::ToastKind::Success);
          });
        }

        putAction(bx, by, colW, "bgreset", T("Restablecer efectos"),
                  T("vuelve a los valores de fabrica del telon"),
                  (ImWchar)0xf0e2, DrawIconReset, false, [&]() {
          s.backgroundBlur = false;
          s.backgroundNoise = true;
          s.animatedHaze = true;
          s.noiseAmount = 100.0f;
          s.vignette = 0.0f;
          Sound::Play(Sound::Kind::Warn);
          HUD::Notify("Efectos", T("Valores por defecto del telon"), 2.0f);
        });

        {
          char l1[56], l2[56], l3[56], l4[56];
          snprintf(l1, sizeof(l1), "fondo    %s", s.backgroundBlur ? "desenfocado" : T("solo oscurecido"));
          snprintf(l2, sizeof(l2), "grano    %s (%.0f%%)", s.backgroundNoise ? "on" : "off", s.noiseAmount);
          snprintf(l3, sizeof(l3), T("halo     %s (sigue al glow)"), s.animatedHaze ? "on" : "off");
          snprintf(l4, sizeof(l4), "vineta   %.0f%%", s.vignette);
          const char* lines[4] = { l1, l2, l3, l4 };
          infoCard(bx, by, colW, T("telon del menu"), lines, 4);
        }
      }

// ===================== PAGINA 3 · MOVIMIENTO =====================
      if (pg == 3) {
        // ---- Columna izquierda ----
        secTitle(ax, ay, T("animaciones del cliente"));
        putSwitch(ax, ay, colW, "anim", T("Animaciones de la interfaz"),
                  T("transiciones, fundidos y cambios de pagina"), &s.uiAnimations);
        putSwitch(ax, ay, colW, "reduce", T("Reducir movimiento"),
                  T("sin animaciones: el HUD y el menu cambian al instante"), &s.reduceMotion);

        secTitle(ax, ay, T("velocidad global"));
        putSlider(ax, ay, colW, T("Velocidad"), &s.uiAnimSpeed, 0.5f, 2.0f, 0.05f, "x");

        {
          const char* spdNames[4] = { "Lenta", "Normal", "Rapida", T("Sin movimiento") };
          chipRow(ax, ay, colW, "tsspeed", T("presets de velocidad"), spdNames, 4, [&](int i) {
            if (i == 0) { s.uiAnimSpeed = 0.6f; s.uiAnimations = true; s.reduceMotion = false; }
            else if (i == 1) { s.uiAnimSpeed = 1.0f; s.uiAnimations = true; s.reduceMotion = false; }
            else if (i == 2) { s.uiAnimSpeed = 1.6f; s.uiAnimations = true; s.reduceMotion = false; }
            else { s.uiAnimations = false; s.reduceMotion = true; }
            Sound::Play(Sound::Kind::Toggle);
          });
        }

        // Demostracion viva: las cuatro pastillas usan el MISMO easing que el
        // navbar, asi que la velocidad del ajuste se ve sin cerrar el modal.
        secTitle(ax, ay, T("demostracion en vivo"));
        {
          const float rowH = 34.0f;
          const ImVec2 s0(ax, ay), s1(ax + colW, ay + rowH + 4.0f);
          const float pw = (colW - 3.0f * 6.0f) / 4.0f;
          for (int i = 0; i < 4; i++) {
            const ImVec2 r0(s0.x + (float)i * (pw + 6.0f), s0.y), r1(r0.x + pw, s0.y + rowH);
            const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
            char kid[24];
            snprintf(kid, sizeof(kid), "tslive%d", i);
            float& ph = HoverAnim(kid);
            EaseHover(ph, hov, dt);
            if (hov) Sound::Hover(kid);
            const float he = Smooth01(ph);
            DrawRedNavItem(d, r0, r1, he, 1.0f);
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            {
              char lbl[16];
              snprintf(lbl, sizeof(lbl), "hover %d", i + 1);
              const ImVec2 ts = ImGui::CalcTextSize(lbl);
              d->AddText(ImVec2(r0.x + (pw - ts.x) * 0.5f, r0.y + (rowH - ts.y) * 0.5f),
                         he > 0.5f ? Visual::OnNav(IM_COL32(255, 255, 255, 255))
                                   : Visual::OnNav(IM_COL32(255, 255, 255, 150)), lbl);
            }
            if (g_smallFont) ImGui::PopFont();
          }
          ay = s1.y + 8.0f;

          // Recorrido con el mismo easing: el punto viaja a la velocidad real.
          const float per = 2.6f / (std::max)(0.25f, s.uiAnimSpeed);
          const float ph01 = fmodf((float)ImGui::GetTime() / per, 1.0f);
          const float tri = ph01 < 0.5f ? ph01 * 2.0f : (1.0f - ph01) * 2.0f;
          const float e2 = g_visualTheme.motion ? Smooth01(tri) : tri;
          const ImVec2 t0(ax, ay), t1(ax + colW, ay + 26.0f);
          d->AddRectFilled(t0, t1, SUB_TRACK, 13.0f);
          d->AddRect(t0, t1, SUB_TRACK_EDGE, 13.0f, 1.0f, 0);
          const float dotX = t0.x + 13.0f + e2 * ((t1.x - t0.x) - 26.0f);
          d->AddRectFilled(ImVec2(dotX - 11.0f, t0.y + 2.0f), ImVec2(dotX + 11.0f, t1.y - 2.0f),
                           SUB_RED, 11.0f);
          d->AddRect(ImVec2(dotX - 11.0f, t0.y + 2.0f), ImVec2(dotX + 11.0f, t1.y - 2.0f),
                     C32(0, 0, 0, 140), 11.0f, 1.0f, 0);
          ay = t1.y + 10.0f;
        }

        // ---- Columna derecha: estado y alcance de la velocidad ----
        {
          char l1[56], l2[56], l3[56], l4[56];
          snprintf(l1, sizeof(l1), T("animaciones  %s"), s.uiAnimations ? "on" : "off");
          snprintf(l2, sizeof(l2), "motion       %s", g_visualTheme.motion ? T("activo") : T("desactivado"));
          snprintf(l3, sizeof(l3), T("velocidad    %.2fx"), s.uiAnimSpeed);
          snprintf(l4, sizeof(l4), T("reducir      %s"), s.reduceMotion ? "si" : "no");
          const char* lines[4] = { l1, l2, l3, l4 };
          infoCard(bx, by, colW, T("estado del movimiento"), lines, 4);
        }

        putAction(bx, by, colW, "animreset", T("Restablecer movimiento"),
                  T("animaciones on, velocidad 1.00x, sin reducir"),
                  (ImWchar)0xf0e2, DrawIconReset, false, [&]() {
          s.uiAnimations = true;
          s.reduceMotion = false;
          s.uiAnimSpeed = 1.0f;
          Sound::Play(Sound::Kind::Warn);
          HUD::Notify(T("Movimiento"), T("Ritmo de fabrica restaurado"), 2.0f);
        });

        {
          const char* lines[3] = { T("hover de botones y filas (navbar incluido)"),
                                   T("aparicion de listas, modales y dropdowns"),
                                   T("barrido de pagina del modal de Keybinds") };
          infoCard(bx, by, colW, T("que acelera"), lines, 3);
        }
      }

// ===================== PAGINA 4 · LAYOUTS =====================
      if (pg == 4) {
        // ---- Columna izquierda: acciones REALES sobre las posiciones ----
        secTitle(ax, ay, T("posiciones de las listas"));
        putAction(ax, ay, colW, "relayout", T("Reposicionar ventanas"),
                  T("recalcula la disposicion por defecto (fila o rejilla)"),
                  (ImWchar)0xf5fd, DrawIconGrid, false, [&]() {
          g_windowLayoutsLoaded = false;
          s.visualLayoutRevision = 0;
          Sound::Play(Sound::Kind::Toggle);
          HUD::Notify(T("Ventanas"), T("Disposicion por defecto aplicada"), 2.0f);
        });
        putAction(ax, ay, colW, "reloadlay", T("Restaurar posiciones guardadas"),
                  T("vuelve a las de cloudclient.cfg, sin recalcular"),
                  (ImWchar)0xf0e2, DrawIconReset, false, [&]() {
          g_windowLayoutsLoaded = false;
          s.visualLayoutRevision = (std::max)(8, s.visualLayoutRevision);
          Sound::Play(Sound::Kind::Toggle);
          HUD::Notify(T("Ventanas"), T("Posiciones de cloudclient.cfg"), 2.0f);
        });
        putAction(ax, ay, colW, "savelay", T("Guardar posiciones ahora"),
                  T("escribe las posiciones actuales en cloudclient.cfg"),
                  (ImWchar)0xf0c7, DrawIconCheck, false, [&]() {
          Config::Save(s);
          Sound::Play(Sound::Kind::Click);
          HUD::Notify("Layout guardado", "cloudclient.cfg", 2.0f, HUD::ToastKind::Success);
        });

        // Distribuciones rapidas: escriben las posiciones de las 6 listas del
        // ClickGUI de verdad (no son un mockup).
        {
          const char* layNames[4] = { T("6 columnas"), "Rejilla 3x2", T("Columna"), "Apiladas" };
          chipRow(ax, ay, colW, "tslaypreset", T("distribucion rapida"), layNames, 4, [&](int i) {
            const float cw2 = 310.0f, gap2 = 14.0f, top = 36.0f;
            Settings::WindowLayout* L[6] = { &s.clickGuiLayout, &s.movementLayout, &s.playerLayout,
                                             &s.renderLayout, &s.worldLayout, &s.miscLayout };
            for (int k = 0; k < 6; k++) {
              if (i == 0) {
                L[k]->x = 20.0f + (cw2 + gap2) * (float)k; L[k]->y = top;
                L[k]->width = cw2; L[k]->height = 240.0f;
              } else if (i == 1) {
                L[k]->x = 20.0f + (float)(k % 3) * (cw2 + gap2);
                L[k]->y = top + (float)(k / 3) * 260.0f;
                L[k]->width = cw2; L[k]->height = 240.0f;
              } else if (i == 2) {
                L[k]->x = 20.0f; L[k]->y = top + (float)k * 120.0f;
                L[k]->width = cw2; L[k]->height = 110.0f;
              } else {
                L[k]->x = 20.0f + (float)(k % 2) * (cw2 + gap2);
                L[k]->y = top + (float)(k / 2) * 150.0f;
                L[k]->width = cw2; L[k]->height = 140.0f;
              }
            }
            g_windowLayoutsLoaded = false;
            s.visualLayoutRevision = (std::max)(9, s.visualLayoutRevision);
            Sound::Play(Sound::Kind::Toggle);
            HUD::Notify("Layout aplicado", layNames[i], 2.0f, HUD::ToastKind::Success);
          });
        }

        // ---- Columna derecha: las posiciones REALES guardadas ----
        {
          char l[6][64];
          snprintf(l[0], sizeof(l[0]), "combat    %4.0f,%-4.0f %.0fx%.0f", s.clickGuiLayout.x,
                   s.clickGuiLayout.y, s.clickGuiLayout.width, s.clickGuiLayout.height);
          snprintf(l[1], sizeof(l[1]), "movement  %4.0f,%-4.0f %.0fx%.0f", s.movementLayout.x,
                   s.movementLayout.y, s.movementLayout.width, s.movementLayout.height);
          snprintf(l[2], sizeof(l[2]), "player    %4.0f,%-4.0f %.0fx%.0f", s.playerLayout.x,
                   s.playerLayout.y, s.playerLayout.width, s.playerLayout.height);
          snprintf(l[3], sizeof(l[3]), "render    %4.0f,%-4.0f %.0fx%.0f", s.renderLayout.x,
                   s.renderLayout.y, s.renderLayout.width, s.renderLayout.height);
          snprintf(l[4], sizeof(l[4]), "world     %4.0f,%-4.0f %.0fx%.0f", s.worldLayout.x,
                   s.worldLayout.y, s.worldLayout.width, s.worldLayout.height);
          snprintf(l[5], sizeof(l[5]), "misc      %4.0f,%-4.0f %.0fx%.0f", s.miscLayout.x,
                   s.miscLayout.y, s.miscLayout.width, s.miscLayout.height);
          const char* lines[6] = { l[0], l[1], l[2], l[3], l[4], l[5] };
          infoCard(bx, by, colW, T("guardado (x, y, w x h)"), lines, 6);
        }
        {
          char l1[56], l2[56], l3[56];
          snprintf(l1, sizeof(l1), "revision   %d", s.visualLayoutRevision);
          snprintf(l2, sizeof(l2), T("arrastrar  la cabecera de cada lista"));
          snprintf(l3, sizeof(l3), T("se guardan al escribir la config"));
          const char* lines[3] = { l1, l2, l3 };
          infoCard(bx, by, colW, T("como se guardan"), lines, 3);
        }
      }
      // ===================== PAGINA 6 · DEGRADADO =====================
      // El acento y/o el color de ACCION como RAMPA de dos colores con angulo.
      // Se ve al instante en todas las piezas reales: barras de accion (navbar,
      // encabezados de listas y modales, botones, notificaciones), el arraylist
      // del HUD y los chips. La previsualizacion usa las MISMAS funciones del
      // render, no una maqueta aparte.
      if (pg == 6) {
        putSwitch(ax, ay, colW, "grad_on", T("Degradado activo"),
                  T("pinta el tema como rampa de dos colores"), &s.themeGradient);

        const char* gradApplyNames[3] = { T("Accion"), T("Acento"), T("Ambos") };
        putSegment(ax, ay, colW, "grad_apply", T("Aplicar a"), &s.themeGradApply, gradApplyNames, 3);

        putSlider(ax, ay, colW, T("Angulo de la rampa"), &s.themeGradAngle, 0.0f, 360.0f, 5.0f, "deg");

        putSwitch(ax, ay, colW, "grad_chroma", T("Chroma en movimiento"),
                  T("la rampa fluye en el tiempo"), &s.themeGradChroma);
        putSlider(ax, ay, colW, T("Velocidad chroma"), &s.themeGradChromaSpeed, 0.1f, 2.0f, 0.1f, "x");

        // ---- Editor de la RAMPA: los DOS extremos con el MISMO editor que el
        //      acento (3 barras RGB o color picker propio). El "Inicio" es el
        //      color base que alimenta la rampa y el "Final" es themeGradB.
        secTitle(ax, ay, T("color de la rampa"));
        static int s_tsGradEnd = 1;     // 0 = inicio, 1 = final (arranca en el 2o)
        static int s_tsGradMode = 0;    // 0 = barras RGB, 1 = color picker
        const char* gradEndNames[2] = { T("Inicio"), "Final" };
        putSegment(ax, ay, colW, "grad_end", T("Extremo de la rampa"), &s_tsGradEnd, gradEndNames, 2);
        const char* gradEditNames[2] = { T("Barras RGB"), "Color picker" };
        putSegment(ax, ay, colW, "grad_mode", T("Editor de color"), &s_tsGradMode, gradEditNames, 2);

        const bool gradEndStart = (s_tsGradEnd == 0);
        const int  gradMode = (s_tsGradMode == 1) ? 1 : 0;
        const int  gradApplySel = (std::max)(0, (std::min)(2, s.themeGradApply));
        // El color de PARTIDA de la rampa es el de la barra de acciones si la
        // rampa va solo a ella... salvo que la barra siga al acento (editar su
        // color propio seria un cambio invisible). En el resto, el acento.
        const bool gradStartIsNav = (gradApplySel == 0) && !s.navFollowsAccent;
        float* gradRGB = gradEndStart ? (gradStartIsNav ? s.navColor : s.customAccentColor)
                                      : s.themeGradB;
        // El segundo extremo no tiene indice de paleta: nullptr = no lo toca.
        int* gradPal = gradEndStart ? (gradStartIsNav ? &s.navPreset : &s.themeBaseColor)
                                    : nullptr;
        putColorEditor(ax, ay, colW, "gradRamp", gradMode, gradRGB, gradPal);
        {
          char l1[64], l2[64], l3[64];
          const float* e0 = gradStartIsNav ? s.navColor : s.customAccentColor;
          const float* e1 = s.themeGradB;
          snprintf(l1, sizeof(l1), "inicio   #%02X%02X%02X",
                   (int)(cl(e0[0]) * 255.0f + 0.5f), (int)(cl(e0[1]) * 255.0f + 0.5f),
                   (int)(cl(e0[2]) * 255.0f + 0.5f));
          snprintf(l2, sizeof(l2), "final    #%02X%02X%02X",
                   (int)(cl(e1[0]) * 255.0f + 0.5f), (int)(cl(e1[1]) * 255.0f + 0.5f),
                   (int)(cl(e1[2]) * 255.0f + 0.5f));
          snprintf(l3, sizeof(l3), "editor   %s  -  %s",
                   gradMode == 0 ? T("barras rgb") : "picker hsv",
                   gradEndStart ? (gradStartIsNav ? T("editando inicio (accion)")
                                                  : T("editando inicio (acento)"))
                                : T("editando final"));
          const char* lines[3] = { l1, l2, l3 };
          infoCard(ax, ay, colW, T("extremos de la rampa"), lines, 3);
        }

        // Presets: fijan acento + segundo color + angulo de una vez (el acento
        // pasa a "Personalizado" con el color del preset). Cada chip lleva la
        // VISTA PREVIA de su rampa (los mismos dos colores y angulo): el color
        // se ve antes de aplicarlo, igual que los swatches del acento.
        struct GradPreset { const char* name; float a[3]; float b[3]; float ang; };
        static const GradPreset kGradPresets[6] = {
          { "Amanecer", { 1.000f, 0.420f, 0.420f }, { 1.000f, 0.702f, 0.278f }, 90.0f },
          { "Oceano",   { 0.290f, 0.565f, 0.886f }, { 0.314f, 0.890f, 0.761f }, 90.0f },
          { "Neon",     { 0.694f, 0.306f, 1.000f }, { 1.000f, 0.180f, 0.533f }, 45.0f },
          { T("Fuego"),    { 1.000f, 0.231f, 0.188f }, { 1.000f, 0.839f, 0.039f }, 90.0f },
          { "Hielo",    { 0.498f, 0.859f, 1.000f }, { 0.165f, 0.427f, 0.957f }, 90.0f },
          { "Bosque",   { 0.239f, 0.863f, 0.518f }, { 0.043f, 0.431f, 0.310f }, 45.0f },
        };
        {
          const float chH = 42.0f, chGap = 6.0f;
          const int perRow = 3, rows2 = 2;
          const float chW = (colW - 24.0f - (float)(perRow - 1) * chGap) / (float)perRow;
          const ImVec2 g0(bx, by), g1(bx + colW,
                                     by + 22.0f + (float)rows2 * chH + (float)(rows2 - 1) * chGap + 8.0f);
          d->AddRectFilled(g0, g1, SUB_CARD, 7.0f);
          d->AddRect(g0, g1, SUB_EDGE, 7.0f, 1.0f, 0);
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          d->AddText(ImVec2(g0.x + 12.0f, g0.y + 6.0f), SUB_MUTED, T("PRESETS DE DEGRADADO"));
          if (g_monoFont) ImGui::PopFont();
          for (int i = 0; i < 6; i++) {
            const int rr = i / perRow, cc = i % perRow;
            const ImVec2 b0(g0.x + 12.0f + (float)cc * (chW + chGap),
                            g0.y + 22.0f + (float)rr * (chH + chGap));
            const ImVec2 b1(b0.x + chW, b0.y + chH);
            char bid[40];
            snprintf(bid, sizeof(bid), "ts_gradpre_%d", i);
            float& ph = HoverAnim(bid);
            const bool hov = ImGui::IsMouseHoveringRect(b0, b1);
            EaseHover(ph, hov, dt);
            if (hov) Sound::Hover(bid);
            d->AddRectFilled(b0, b1, hov ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
            d->AddRect(b0, b1, hov ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            d->AddText(ImVec2(b0.x + 9.0f, b0.y + 5.0f), hov ? SUB_LABEL_HOV : SUB_LABEL,
                       kGradPresets[i].name);
            if (g_smallFont) ImGui::PopFont();
            // Vista previa: la rampa REAL del preset trazada con FillGradient.
            const GradPreset& gp = kGradPresets[i];
            const ImVec2 w0(b0.x + 9.0f, b0.y + 23.0f), w1(b1.x - 9.0f, b1.y - 8.0f);
            Visual::FillGradient(d, w0, w1, 4.0f,
                                 U32(ImVec4(gp.a[0], gp.a[1], gp.a[2], 1.0f)),
                                 U32(ImVec4(gp.b[0], gp.b[1], gp.b[2], 1.0f)), gp.ang);
            d->AddRect(w0, w1, C32(255, 255, 255, 46), 4.0f, 1.0f, 0);
            if (hov && ImGui::IsMouseClicked(0)) {
              s.themeGradient = true;
              s.themeBaseColor = 8;               // Personalizado (acento del preset)
              s.customAccentColor[0] = gp.a[0];
              s.customAccentColor[1] = gp.a[1];
              s.customAccentColor[2] = gp.a[2];
              s.themeGradB[0] = gp.b[0];
              s.themeGradB[1] = gp.b[1];
              s.themeGradB[2] = gp.b[2];
              s.themeGradAngle = gp.ang;
              s.themeGradApply = 2;               // accion + acento
              Sound::Play(Sound::Kind::Toggle);
            }
          }
          by = g1.y + 8.0f;
        }

        // Previsualizacion VIVA: barra de accion, chip y barra de acento del
        // arraylist, dibujadas con el tema tal y como esta ahora.
        {
          const ImVec2 pv0(bx, by), pv1(bx + colW, by + 132.0f);
          d->AddRectFilled(pv0, pv1, SUB_CARD, 7.0f);
          d->AddRect(pv0, pv1, SUB_EDGE, 7.0f, 1.0f, 0);
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          d->AddText(ImVec2(pv0.x + 12.0f, pv0.y + 6.0f), SUB_MUTED, T("previsualizacion en vivo"));
          if (g_monoFont) ImGui::PopFont();
          // Barra de accion (navbar / encabezados / botones): la pieza real.
          Visual::DrawActionBar(d, ImVec2(pv0.x + 12.0f, pv0.y + 24.0f),
                                ImVec2(pv1.x - 12.0f, pv0.y + 56.0f), g_visualTheme, 0.0f, 1.0f, 7.0f);
          // Muestra de los dos extremos de la rampa + barra de acento.
          const ImVec2 s0(pv0.x + 12.0f, pv0.y + 64.0f), s1(pv0.x + 132.0f, pv0.y + 84.0f);
          Visual::FillGradient(d, s0, s1, 5.0f, Visual::AccentAt(g_visualTheme, 0.0f),
                               Visual::AccentAt(g_visualTheme, 1.0f), s.themeGradAngle);
          d->AddRect(s0, s1, SUB_EDGE, 5.0f, 1.0f, 0);
          // Fila de arraylist (placa + barra de acento) a escala real.
          const ImVec2 a0(pv0.x + 144.0f, pv0.y + 64.0f), a1(pv1.x - 12.0f, pv0.y + 84.0f);
          d->AddRectFilled(a0, a1, C32(8, 8, 8, 214), 6.0f);
          d->AddRect(a0, a1, C32(58, 60, 66, 210), 6.0f, 1.0f, 0);
          d->AddRectFilledMultiColor(ImVec2(a1.x - 3.0f, a0.y), ImVec2(a1.x, a1.y),
                                     Visual::AccentAt(g_visualTheme, 0.0f, 0.95f),
                                     Visual::AccentAt(g_visualTheme, 0.0f, 0.95f),
                                     Visual::AccentAt(g_visualTheme, 1.0f, 0.30f),
                                     Visual::AccentAt(g_visualTheme, 1.0f, 0.30f));
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          const char* est = s.themeGradient ? T("rampa activa") : T("color plano");
          const char* apl[3] = { T("accion"), T("acento"), T("ambos") };
          char l1[64], l2[64], l3[64], l4[64];
          snprintf(l1, sizeof(l1), "estado    %s", est);
          snprintf(l2, sizeof(l2), T("aplicar   %s"), apl[(std::max)(0, (std::min)(2, s.themeGradApply))]);
          snprintf(l3, sizeof(l3), "angulo    %.0f deg", (double)s.themeGradAngle);
          snprintf(l4, sizeof(l4), "chroma    %s  %.1fx",
                   s.themeGradChroma ? T("fluyendo") : T("quieto"), (double)s.themeGradChromaSpeed);
          d->AddText(ImVec2(pv0.x + 12.0f, pv0.y + 90.0f), DIM, l1);
          d->AddText(ImVec2(pv0.x + 12.0f, pv0.y + 104.0f), DIM, l2);
          d->AddText(ImVec2(s0.x + 140.0f, pv0.y + 90.0f), DIM, l3);
          d->AddText(ImVec2(s0.x + 140.0f, pv0.y + 104.0f), DIM, l4);
          if (g_monoFont) ImGui::PopFont();
          by = pv1.y + 8.0f;
        }
      }



// ===================== PAGINA 5 · ACCESIBILIDAD =====================
      if (pg == 5) {
        // ---- Columna izquierda: audio de las interacciones ----
        putSwitch(ax, ay, colW, "sounds", T("Sonidos de interaccion"),
                  T("hover, clics, aperturas y avisos"), &s.uiSounds);

        {
          // Volumen real de Sound (0-1). Al arrastrar suena un tic de referencia
          // limitado a uno cada 60 ms para no ametrallar el altavoz.
          float volPct = cl(s.uiSoundVolume) * 100.0f;
          if (putSlider(ax, ay, colW, T("Volumen"), &volPct, 0.0f, 100.0f, 1.0f, "%")) {
            s.uiSoundVolume = volPct / 100.0f;
            Sound::SetVolume(s.uiSoundVolume);
            static double s_lastTick = 0.0;
            const double nowT = ImGui::GetTime();
            if (nowT - s_lastTick > 0.06) {
              s_lastTick = nowT;
              Sound::Play(Sound::Kind::Hover);
            }
          }
        }

        {
          const char* intNames[3] = { T("Bajo"), T("Medio"), T("Alto") };
          chipRow(ax, ay, colW, "tsvolchips", T("intensidad del audio"), intNames, 3, [&](int i) {
            s.uiSoundVolume = (i == 0) ? 0.35f : (i == 1 ? 0.75f : 1.0f);
            Sound::SetVolume(s.uiSoundVolume);
            Sound::Play(Sound::Kind::Toggle);
          });
        }

        {
          const char* testNames[6] = { "Hover", "Click", T("Abrir"), T("Cerrar"), "Toggle", "Aviso" };
          chipRow(ax, ay, colW, "tstest", T("probar efectos"), testNames, 6, [&](int i) {
            const Sound::Kind kinds[6] = { Sound::Kind::Hover, Sound::Kind::Click, Sound::Kind::Open,
                                           Sound::Kind::Close, Sound::Kind::Toggle, Sound::Kind::Warn };
            Sound::Play(kinds[i]);
          });
        }

        // ---- Columna derecha: ayudas visuales y confirmaciones ----
        putSwitch(bx, by, colW, "tooltips", T("Descripciones emergentes"),
                  T("tooltips del navbar y la linea de ayuda"), &s.uiTooltips);
        putSwitch(bx, by, colW, "confirm", T("Confirmar al restaurar"),
                  T("pide confirmacion antes de restaurar keybinds o tema"), &s.uiConfirmActions);
        putSwitch(bx, by, colW, "reduce2", T("Reducir movimiento"),
                  T("el HUD y el menu cambian al instante"), &s.reduceMotion);

        // ---- Idioma / Language: ingles por defecto, espanol opcional ----
        {
          const char* langNames[2] = { "English", T("Español") };
          chipRow(bx, by, colW, "langrow",
                  s.uiLanguage == 1 ? "Idioma (actual: Español)" : "Language (current: English)",
                  langNames, 2, [&](int i) {
            s.uiLanguage = i;
            i18n::Lang() = (i == 1) ? i18n::Language::Spanish : i18n::Language::English;
            Config::Save(s);
            Sound::Play(Sound::Kind::Toggle);
          });
        }

        // Medidor de volumen (12 segmentos): refleja el valor real en vivo.
        secTitle(bx, by, T("nivel de salida"));
        {
          const float mh = 26.0f;
          const ImVec2 m0(bx, by), m1(bx + colW, by + mh);
          d->AddRectFilled(m0, m1, SUB_TRACK, 7.0f);
          d->AddRect(m0, m1, SUB_TRACK_EDGE, 7.0f, 1.0f, 0);
          const int segs = 12;
          const int filled = (int)(cl(s.uiSoundVolume) * (float)segs + 0.5f);
          const float inset = 6.0f;
          const float segW2 = ((m1.x - m0.x) - inset * 2.0f - (float)(segs - 1) * 3.0f) / (float)segs;
          for (int i = 0; i < segs; i++) {
            const ImVec2 q0(m0.x + inset + (float)i * (segW2 + 3.0f), m0.y + 6.0f);
            const ImVec2 q1(q0.x + segW2, m1.y - 6.0f);
            d->AddRectFilled(q0, q1, i < filled ? SUB_RED : C32(255, 255, 255, 26), 3.0f);
          }
          by = m1.y + 8.0f;
        }

        {
          char l1[56], l2[56], l3[56];
          snprintf(l1, sizeof(l1), T("sonidos  %s   volumen %.0f%%"), s.uiSounds ? "on" : "off",
                   s.uiSoundVolume * 100.0f);
          snprintf(l2, sizeof(l2), T("tooltips %s   confirmar %s"), s.uiTooltips ? "on" : "off",
                   s.uiConfirmActions ? "on" : "off");
          snprintf(l3, sizeof(l3), T("el audio NO se toca al restaurar el tema"));
          const char* lines[3] = { l1, l2, l3 };
          infoCard(bx, by, colW, T("ayudas activas"), lines, 3);
        }

        // Restaurar todo el tema. Con "confirmar" activo (por defecto) se pide
        // una segunda pulsacion en linea: nada de dialogos externos.
        static bool s_tsRestoreAsk = false;
        auto applyThemeDefaults = [&]() {
          s.themeBaseColor = 6;
          s.customAccentColor[0] = 0.529f;
          s.customAccentColor[1] = 0.859f;
          s.customAccentColor[2] = 0.984f;
          // El color de ACCION vuelve al CELESTE de marca (y se desata del acento).
          s.navPreset = 0;
          s.navColor[0] = 0.529f;
          s.navColor[1] = 0.859f;
          s.navColor[2] = 0.984f;
          s.navFollowsAccent = false;
          s.uiRainbow = false;
          s.windowRounding = 8.0f;
          s.glowIntensity = 55.0f;
          s.blurIntensity = 22.0f;
          s.glassOpacity = 0.34f;
          s.glassSaturation = 1.25f;
          s.glassBorderOpacity = 0.16f;
          s.glassShadowIntensity = 0.30f;
          s.backgroundBlur = false;
          s.backgroundNoise = true;
          s.animatedHaze = true;
          s.noiseAmount = 100.0f;
          s.vignette = 0.0f;
          s.uiAnimations = true;
          s.reduceMotion = false;
          s.uiAnimSpeed = 1.0f;
          s.uiTooltips = true;
          s.uiConfirmActions = true;
          Config::Save(s);
          Sound::Play(Sound::Kind::Warn);
          HUD::Notify(T("Tema restaurado"), T("Valores de fabrica del Theme Studio"), 2.5f,
                      HUD::ToastKind::Success);
        };
        putAction(bx, by, colW, "restoretheme", T("Restaurar todo el tema"),
                  T("acento, vidrio, efectos, movimiento y ayudas"),
                  (ImWchar)0xf0e2, DrawIconReset, true, [&]() {
          if (s.uiConfirmActions) {
            s_tsRestoreAsk = true;
            Sound::Play(Sound::Kind::Warn);
          } else {
            applyThemeDefaults();
          }
        });
        if (s_tsRestoreAsk) {
          const char* askNames[2] = { T("Confirmar"), "Cancelar" };
          chipRow(bx, by, colW, "tsrestoreask", T("seguro? se pierde el tema actual"),
                  askNames, 2, [&](int i) {
            if (i == 0) applyThemeDefaults();
            s_tsRestoreAsk = false;
          });
        }
      }

      // Dummy final: garantiza que el rango de scroll cubra el contenido pintado
      // sin item (tarjetas, muestras, previsualizacion viva...).
      ImGui::SetCursorScreenPos(ImVec2(bo.x, (std::max)(ay, by) + 10.0f));
      ImGui::Dummy(ImVec2(1.0f, 1.0f));
      // Mismo fundido que el modal (ver Ajustes): el cuerpo va en su propia lista.
      if (te < 0.999f) FadeVertsFrom(d, 0, te * te);
      d = dModal;   // vuelve la lista del modal (pie y contorno)
      }   // fin del cuerpo con scroll
      ImGui::EndChild();
      ImGui::PopStyleVar();
      ImGui::PopStyleColor(4);

}   // cierra el bloque de contenido (cabecera de pagina + columnas)

      // ---------- 4. Pie ----------
      {
        const float footY = p1.y - 40.0f;
        d->AddLine(ImVec2(p0.x + kSideW, footY), ImVec2(p1.x, footY), LINE_COL, 1.0f);
        if (g_monoFont) ImGui::PushFont(g_monoFont);
        {
          char fl[112];
          snprintf(fl, sizeof(fl), T("los cambios se aplican al instante   ·   pagina %d/8   ·   ESC cierra"),
                   pg + 1);
          d->AddText(ImVec2(p0.x + kSideW + kPad, footY + (40.0f - ImGui::GetTextLineHeight()) * 0.5f),
                     DIM, fl);
        }
        if (g_monoFont) ImGui::PopFont();

        // Boton secundario del pie: el unico camino T("de raton") para cerrar, ya
        // que la cabecera no lleva equis (el primario rojo vive ahi arriba).
        const ImVec2 c0(p1.x - kPad - 92.0f, footY + 7.0f), c1(p1.x - kPad, footY + 33.0f);
        const bool chov = ImGui::IsMouseHoveringRect(c0, c1);
        float& cph = HoverAnim("tsclose");
        EaseHover(cph, chov, dt);
        if (chov) Sound::Hover("tsclose");
        d->AddRectFilled(c0, c1, chov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
        d->AddRect(c0, c1, chov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
        if (g_bodyFont) ImGui::PushFont(g_bodyFont);
        {
          const ImVec2 ts = ImGui::CalcTextSize(T("Cerrar"));
          d->AddText(ImVec2(c0.x + (c1.x - c0.x - ts.x) * 0.5f, c0.y + (c1.y - c0.y - ts.y) * 0.5f),
                     chov ? SUB_LABEL_HOV : SUB_LABEL, T("Cerrar"));
        }
        if (g_bodyFont) ImGui::PopFont();
        if (chov && ImGui::IsMouseClicked(0)) closeStudio();
      }

      // ---------- 5. Contorno del modal ----------
      // Mismo filo que el resto: blanco 22 (1px) + outline gris oscuro
      // 58,60,66,210 (1.5px), por encima de cabecera, sidebar y contenido.
      d->AddRect(p0, p1, C32(255, 255, 255, 22), round, 1.0f, 0);
      d->AddRect(p0, p1, C32(58, 60, 66, 210), round, 1.5f, 0);

      if (te < 0.999f) ImGui::EndDisabled();
      FadeVertsFrom(d, vtxStart, te);
    }
    ImGui::End();
    FadeWindowDrawList("##theme_studio", te);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

void DrawMenuBackdrop(Settings& s) {
  ImVec2 disp = ImGui::GetIO().DisplaySize;
  if (disp.x <= 100.0f || disp.y <= 100.0f) return;

  g_visualTheme = Visual::FromSettings(s);
  COL_SPECTRAL = Visual::Accent(g_visualTheme);
  COL_SPECTRAL_GLOW = Visual::Accent(g_visualTheme, .32f * g_visualTheme.glow);
  COL_SPECTRAL_DIM = Visual::Accent(g_visualTheme, .48f);
  RefreshNavFamily();   // familia del color de accion (navbar/botones/chips)

  ImDrawList* bgDraw = ImGui::GetBackgroundDrawList();

  // Fondo: si el blur de fondo esta activo se muestra el frame desenfocado
  // (una sola pasada, sin ghosting); si no, el telon SOLO oscurece: el gameplay
  // se ve nitido por debajo, muy atenuado.
  // Los dos velos son el FONDO del diseno, no una superficie del tema: se
  // escriben con IM_COL32 directo y en modo claro quedan EXACTAMENTE igual. Un
  // velo blanco aqui lavaba el gameplay de blanco al abrir el menu.
  if (s.backgroundBlur) {
    if (void* btex = BackdropTexId()) {
      AddFullscreenBlur(bgDraw, (ImTextureID)btex, disp, s_menuFade);
    }
    // Capa oscura neutra (no azulada): el gameplay queda apenas reconocible.
    bgDraw->AddRectFilled(ImVec2(0, 0), disp, FadeCol(IM_COL32(8, 10, 13, 92), s_menuFade));
  } else {
    // Solo oscurecimiento (sin vidrio esmerilado ni captura del frame).
    bgDraw->AddRectFilled(ImVec2(0, 0), disp, FadeCol(IM_COL32(4, 5, 8, 172), s_menuFade));
  }

  // "Halo animado" + "brillo": un lavado de acento que respira muy despacio
  // sobre la mitad superior. Aporta profundidad sin distraer del contenido.
  const float haze = s.animatedHaze ? (s.glowIntensity / 100.0f) : 0.0f;
  if (haze > 0.01f && g_visualTheme.motion) {
    const float tt = (float)ImGui::GetTime();
    const float breathe = 0.5f + 0.5f * sinf(tt * 0.55f);
    bgDraw->AddRectFilledMultiColor(
        ImVec2(0, 0), ImVec2(disp.x, disp.y * 0.55f),
        FadeCol(Visual::Accent(g_visualTheme, 0.055f * haze * breathe), s_menuFade),
        FadeCol(Visual::Accent(g_visualTheme, 0.022f * haze * breathe), s_menuFade),
        FadeCol(Visual::Accent(g_visualTheme, 0.0f), s_menuFade),
        FadeCol(Visual::Accent(g_visualTheme, 0.0f), s_menuFade));
  }

  // T("Ruido de fondo"): grano barato y determinista (sin textura extra). La
  // densidad la manda Settings::noiseAmount (Theme Studio > Efectos). El grano
  // es BLANCO en los dos modos: vive sobre el telon, que tampoco cambia.
  const int noisePts = (int)(46.0f * (std::max)(0.0f, (std::min)(1.0f, s.noiseAmount / 100.0f)));
  if (s.backgroundNoise && noisePts > 0 && s_menuFade > 0.2f) {
    const float tt = (float)ImGui::GetTime();
    const float jx = fmodf(tt * 41.0f, 13.0f), jy = fmodf(tt * 29.0f, 11.0f);
    for (int i = 0; i < noisePts; i++) {
      const float fx = fmodf(i * 0.137f + jx * 0.017f, 1.0f);
      const float fy = fmodf(i * 0.271f + jy * 0.023f, 1.0f);
      bgDraw->AddCircleFilled(ImVec2(fx * disp.x, fy * disp.y), 1.0f,
                              FadeCol(IM_COL32(255, 255, 255, 7), s_menuFade), 4);
    }
  }

  // T("Viñeta"): cierra las esquinas del telon para centrar la mirada en el menu.
  // Cuatro bandas con gradiente (AddRectFilledMultiColor): sin textura, sin
  // shader, 4 quads. La intensidad la manda Theme Studio > Efectos.
  if (s.vignette > 0.5f && s_menuFade > 0.01f) {
    const float vv = (std::max)(0.0f, (std::min)(1.0f, s.vignette / 100.0f));
    // La viñeta CIERRA el telon con negro en los DOS modos: el telon es la
    // misma captura del juego, no una superficie del tema, asi que aqui no hay
    // pareja clara que elegir (un gris en las esquinas solo ensuciaba).
    const ImU32 vEdge = FadeCol(IM_COL32(0, 0, 0, (int)(128.0f * vv)), s_menuFade);
    const ImU32 vZero = FadeCol(IM_COL32(0, 0, 0, 0), s_menuFade);
    const float bw = disp.x * 0.30f, bh = disp.y * 0.32f;
    bgDraw->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(disp.x, bh),
                                    vEdge, vEdge, vZero, vZero);
    bgDraw->AddRectFilledMultiColor(ImVec2(0, disp.y - bh), ImVec2(disp.x, disp.y),
                                    vZero, vZero, vEdge, vEdge);
    bgDraw->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(bw, disp.y),
                                    vEdge, vZero, vZero, vEdge);
    bgDraw->AddRectFilledMultiColor(ImVec2(disp.x - bw, 0), ImVec2(disp.x, disp.y),
                                    vZero, vEdge, vEdge, vZero);
  }
}

// ---------------------------------------------------------------------------
// PAGINACION DE LAS LISTAS DESPLEGABLES
//
// Las listas con mas de `kCatPageSize` modulos se CORTAN y aparece un pie con
// flechas: la misma pieza de la referencia (shell oscuro + dos botones cuadrados
// con outline + pill central "n/N"). Cambiar de pagina desliza la tanda nueva
// desde el lado por el que se ha venido. Es opcional por configuracion
// (Settings::catPagination, Ajustes > Interfaz).
// ---------------------------------------------------------------------------
static const int   kCatPageSize = 15;    // modulos por pagina antes de cortar
static const float kCatPagerH   = 42.0f; // alto reservado del pie (shell 36 + aire)

// Desplaza en X lo dibujado desde `firstVertex` (misma marca que FadeVertsFrom):
// asi la tanda de la pagina nueva ENTRA desde el lado del cambio en vez de
// aparecer de golpe.
static void SlideVertsFromX(ImDrawList* d, int firstVertex, float dx) {
  if (!d || fabsf(dx) < 0.01f) return;
  for (int i = firstVertex; i < d->VtxBuffer.Size; i++) d->VtxBuffer[i].pos.x += dx;
}

// Flecha del pie: glifo REAL de Font Awesome (f060/f061, horneados en la fuente
// de iconos por Hooks.cpp). Sin fuente de iconos queda un chevron de dos trazos:
// nunca un hueco.
static void DrawPagerArrow(ImDrawList* d, ImVec2 c, float sz, bool left, ImU32 col) {
  if (g_iconFont) {
    DrawFontIcon(d, g_iconFont, FaCodepoint(left ? ICON_FA_ARROW_LEFT : ICON_FA_ARROW_RIGHT),
                 c, sz, col, 0.0f);
    return;
  }
  const float h = sz * 0.30f, w = sz * 0.20f, th = (std::max)(1.4f, sz * 0.13f);
  const float sx = left ? w : -w;
  d->AddLine(ImVec2(c.x + sx, c.y - h), ImVec2(c.x - sx, c.y), col, th);
  d->AddLine(ImVec2(c.x - sx, c.y), ImVec2(c.x + sx, c.y + h), col, th);
}

// Pie de paginacion de una lista. Devuelve -1 (pagina anterior), +1 (pagina
// siguiente) o 0. `alpha` = rowsA, para que el pie se funda con las filas cuando
// otra lista arrastrada se posa encima y esta se pliega.
static int DrawCatPager(ImDrawList* d, int cat, const ImVec2& g0, const ImVec2& g1,
                        int page, int pages, float alpha) {
  const float dt = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
  const float pad = 5.0f;
  const float bh = g1.y - g0.y - pad * 2.0f;
  const float bw = bh;                                  // botones cuadrados
  const ImVec2 b0(g0.x + pad, g0.y + pad), b1(b0.x + bw, b0.y + bh);
  const ImVec2 n1(g1.x - pad, g1.y - pad), n0(n1.x - bw, n1.y - bh);

  // Shell: placa oscura dentro del panel con el mismo outline del desplegado.
  d->AddRectFilled(g0, g1, FadeCol(C32(13, 14, 18, 235), alpha), 10.0f);
  {
    const float cut = Visual::BevelCut(10.0f);
    d->AddLine(ImVec2(g0.x + cut, g0.y + 0.5f), ImVec2(g1.x - cut, g0.y + 0.5f),
               FadeCol(C32(255, 255, 255, 12), alpha), 1.0f);
  }
  d->AddRect(g0, g1, FadeCol(C32(58, 60, 66, 210), alpha), 10.0f, 1.0f, 0);

  int pressed = 0;
  for (int dir = 0; dir < 2; dir++) {
    const bool left = (dir == 0);
    const bool on = left ? (page > 0) : (page + 1 < pages);
    const ImVec2 r0 = left ? b0 : n0;
    const ImVec2 r1 = left ? b1 : n1;

    char id[48];
    snprintf(id, sizeof(id), "catpg_%d_%s", cat, left ? "prev" : "next");
    ImGui::SetCursorScreenPos(r0);
    ImGui::InvisibleButton(id, ImVec2(r1.x - r0.x, r1.y - r0.y));
    const bool hov = on && ImGui::IsItemHovered();
    if (hov) Sound::Hover(id);
    float& ha = HoverAnim(id);
    EaseHover(ha, hov, dt);

    if (ha > 0.01f) {
      Visual::OuterGlow(d, r0, r1, 7.0f,
                        FadeCol(C32(255, 255, 255, (int)(24.0f * ha)), alpha), 1.0f, 6.0f);
    }
    d->AddRectFilled(r0, r1,
                     FadeCol(on ? (hov ? C32(38, 41, 48, 255) : C32(26, 28, 34, 255))
                                : C32(19, 20, 24, 255), alpha), 8.0f);
    d->AddRect(r0, r1,
               FadeCol(on ? C32(255, 255, 255, (int)(30.0f + 45.0f * ha))
                          : C32(255, 255, 255, 14), alpha), 8.0f, 1.0f, 0);
    DrawPagerArrow(d, ImVec2((r0.x + r1.x) * 0.5f, (r0.y + r1.y) * 0.5f), 15.0f, left,
                   FadeCol(on ? C32(255, 255, 255, (int)(205.0f + 50.0f * ha))
                              : C32(150, 155, 164, 110), alpha));
    if (on && ImGui::IsItemClicked(0)) pressed = left ? -1 : 1;
  }

  // Pill central "n/N" (misma pieza que la referencia: relleno + outline + bold).
  {
    char cnt[16];
    snprintf(cnt, sizeof(cnt), "%d/%d", page + 1, pages);
    if (g_boldFont) ImGui::PushFont(g_boldFont);
    const ImVec2 ts = ImGui::CalcTextSize(cnt);
    const float pw = (std::max)(58.0f, ts.x + 28.0f);
    const float cx = (g0.x + g1.x) * 0.5f;
    const ImVec2 c0(cx - pw * 0.5f, b0.y), c1(cx + pw * 0.5f, b1.y);
    d->AddRectFilled(c0, c1, FadeCol(C32(24, 26, 31, 255), alpha), 8.0f);
    d->AddRect(c0, c1, FadeCol(C32(255, 255, 255, 34), alpha), 8.0f, 1.0f, 0);
    d->AddText(ImVec2(cx - ts.x * 0.5f, (c0.y + c1.y - ts.y) * 0.5f),
               FadeCol(C32(255, 255, 255, 235), alpha), cnt);
    if (g_boldFont) ImGui::PopFont();
  }
  return pressed;
}

// ---------------------------------------------------------------------------
// Renderizado Principal del Menú
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// MODULE MANAGER: GESTOR CENTRAL DE MODULOS (2026-09-20)
// ---------------------------------------------------------------------------
// Modal grande que sustituye a las 6 listas desplegables del ClickGUI cuando
// `Settings::moduleManager` esta activo (Ajustes > Interfaz). Absorbe tambien
// el buscador (CTRL+F) y el modal de Keybinds.
//
//  [cabecera]  glifo + MODULE MANAGER + contador vivo + buscador + cerrar
//  [sidebar]   una fila por seccion con EL MISMO ICONO QUE SU ENCABEZADO
//              (f54c skull · f70c run · f007 user · f06e eye · f0ac globe ·
//               f466 box) + contador "activos/total". SEIS secciones: solo
//               categorias (los keybinds viven en su propio modal).
//  [lista]     filas de tarjeta oscura: icono, nombre, descripcion, switch de
//              activacion. La fila SELECCIONA (no togglea): activar es del
//              switch, configurar es de la seleccion.
//  [panel]     la subconfig REAL del modulo (RenderModuleSubconfig), con sus
//              divisores de seccion, scroll propio y keybind incluida.
//
// El buscador usa ModSearch (Util/ModSearch.h): funcion pura y probada.
// ---------------------------------------------------------------------------
static int MmActiveIn(const std::vector<ModuleInfo>& mods, int cat) {
  int n = 0;
  for (const ModuleInfo& m : mods) {
    if (cat >= 0 && m.cat != cat) continue;
    if (m.pEnabled && *(m.pEnabled)) ++n;
  }
  return n;
}

// ---------------------------------------------------------------------------
// MODULE MANAGER: GESTOR CENTRAL DE MODULOS (2026-09-20, rediseno 2 vistas)
// ---------------------------------------------------------------------------
// Sustituye a las 6 listas desplegables del ClickGUI cuando
// `Settings::moduleManager` esta activo (Ajustes > Interfaz) y absorbe el
// buscador flotante (CTRL+F). Los KEYBINDS NO se absorben: siguen en su modal
// de siempre, que se abre desde el dock como hasta ahora.
//
//  DOS NIVELES (no tres columnas):
//   [sidebar]  secciones con EL ICONO DE SU ENCABEZADO como watermark girado
//              (mismo tratamiento que la cabecera de las listas: glifo grande
//              rotado 10%, blanco 100, recortado por la fila) + contador vivo.
//              SEIS secciones (las categorias del cliente).
//   [vista]    A) lista de modulos: AMPLIA (1 columna, nombre + descripcion +
//                 chip de keybind + switch) o COMPACTA (2 columnas, nombre +
//                 switch), conmutables desde la cabecera.
//              B) detalle: al pulsar un modulo se abre su pestana dentro del
//                 modal (Volver + nombre + switch + subconfig COMPLETA).
//
// Detalles de correccion (2026-09-20):
//   - La tarjeta de la fila se dibuja ANTES del switch: antes se pintaba
//     despues y lo tapaba ("los toggles se ven atras de los modulos").
//   - Las filas reservan el ancho de la SCROLLBAR a la derecha: antes el riel
//     recortaba el final de la fila.
//   - Scroll por ImGui: las filas se colocan desde el origen de contenido del
//     child y cada una es un InvisibleButton (recorte/hover/rueda correctos).
//   - Las subconfigs de modulo ocupan TODO el ancho/alto de su pestana (antes
//     una columna centrada de 540px que se quedaba corta).
//   - ESC no cierra el gestor: solo retrocede (subconfig -> lista). El rotulo
//     "Volver" es grande y en bold.
// ---------------------------------------------------------------------------
// MOTION DEL GESTOR: aritmetica por frame, cero texturas ni asignaciones. Vive
// aqui al lado porque nadie mas lo necesita; los flags de APERTURA siguen
// arriba, a nivel de archivo, para que CloseAllWindows pueda limpiarlos.
// ---------------------------------------------------------------------------
struct MmMotion {
  float pillX = -1.0f;       // x del segmento activo del button group (desliza)
  float sideHover[16] = {};  // hover por fila del sidebar (13 filas + aire)
  float sidePulse[16] = {};  // latido del dato de la fila al cambiar
  int   sidePrev[16] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
  int   lastPage = MmPageNone;  // cambia de pagina -> relanza la cascada
  float countPulse = 0.0f;   // latido del contador global del pie
  int   countPrev = -1;
  float searchFocus = 0.0f;  // halo del buscador cuando tiene el foco
  float backHover = 0.0f;    // hover del boton Volver del detalle
  float rowT = 1.0f;         // reloj de la entrada escalonada de las filas
  float tipT = 0.0f;         // etiqueta de la vista (aparece al pasar el raton)
  int   lastSection = -1;    // detectan cambios para relanzar las animaciones
  bool  lastDetail = false;
  int   lastView = -1;
};
static MmMotion s_mmMo;

// Aproximacion exponencial de un float para animaciones de POSICION (el pill
// del button group). Respeta "reducir movimiento": salta al objetivo.
static void MmApproach(float& v, float target, float dt, float speed) {
  if (!g_visualTheme.motion) { v = target; return; }
  const float k = (std::min)(1.0f, dt * g_animScale * speed);
  v += (target - v) * k;
  if (fabsf(target - v) < 0.02f) v = target;
}

// Latido 1 -> 0 en ~0.35 s: feedback de un contador que acaba de cambiar.
static float MmPulse(float& v, float dt) {
  if (!g_visualTheme.motion) { v = 0.0f; return 0.0f; }
  v -= dt * g_animScale * 2.8f;
  if (v < 0.0f) v = 0.0f;
  return v;
}

// Recorta midiendo con OTRA fuente y tamano: CfgTruncText mide siempre en bold
// 14 y no sirve para el rotulo del sidebar, que va en Changa One.
static std::string MmTruncFont(ImFont* f, float px, const std::string& txt, float maxW) {
  if (!f || px <= 0.0f) return txt;
  if (f->CalcTextSizeA(px, FLT_MAX, 0.0f, txt.c_str()).x <= maxW) return txt;
  std::string out = txt;
  while (out.size() > 1) {
    out.pop_back();
    const std::string t = out + "...";
    if (f->CalcTextSizeA(px, FLT_MAX, 0.0f, t.c_str()).x <= maxW) return t;
  }
  return out;
}

static float s_cloudMenuEdgeX = 0.0f;
static float s_cloudMenuY0 = 0.0f;
static float s_cloudMenuY1 = 0.0f;

static void DrawModuleManager(Settings& s, ImVec2 disp, ImDrawList* bgDraw, float dt,
                              std::vector<ModuleInfo>& mods) {
  const float e = Smooth01(EaseAppear("modmgr", g_showModuleManager, dt, 6.0f, 9.0f));
  if (e <= 0.002f) return;
  // dt saneado: las animaciones de este modal no deben depender del reloj de
  // ImGui (en el primer frame de una ventana recien creada puede venir 0).
  const float dtA = (dt > 0.0f) ? dt : 0.016f;

  // La medida del gestor la fija lo que ACOGE: la lista de modulos vive comoda
  // en 1120x650, pero Theme Studio pide 1000px de contenido + 232 del sidebar +
  // margenes. Se ANIMA con MmApproach para que cambiar de pagina no de un salto
  // brusco (se ve como el mueble crece para hacer sitio).
  const bool mmHasPage = (s_mmPage != MmPageNone);
  {
    const float wantW = mmHasPage ? 1260.0f : 1120.0f;
    const float wantH = mmHasPage ? 700.0f : 650.0f;
    float tw = (std::min)(disp.x - 100.0f, wantW);
    if (tw < 820.0f) tw = (std::min)(disp.x - 40.0f, 820.0f);
    float th = (std::min)(disp.y - 100.0f, wantH);
    if (th < 460.0f) th = (std::min)(disp.y - 40.0f, 460.0f);
    if (s_mmWinW <= 0.0f) { s_mmWinW = tw; s_mmWinH = th; }
    MmApproach(s_mmWinW, tw, dtA, 9.0f);
    MmApproach(s_mmWinH, th, dtA, 9.0f);
    s_mmWinW = (std::max)(320.0f, s_mmWinW);
    s_mmWinH = (std::max)(280.0f, s_mmWinH);
  }
  const float mw = s_mmWinW;
  const float mh = s_mmWinH;
  // Entrada: el modal sube 18px mientras se funde (antes entraba solo con
  // fundido) y de paso arrastra el telon, la placa y todo su contenido, porque
  // TODO lo que dibuja se mide desde la posicion de la ventana.
  const ImVec2 mPos(floorf(disp.x * 0.5f - mw * 0.5f),
                    floorf(disp.y * 0.5f - mh * 0.5f) + (1.0f - e) * 18.0f);
  const ImVec2 mMax(mPos.x + mw, mPos.y + mh);
  const float kHeadH = 56.0f, kSideW = 232.0f, kPad = 16.0f;
  const ImU32 TXT = C32(255, 255, 255, 255);
  const ImU32 DIM = C32(148, 155, 165, 255);
  const ImU32 MUTED = C32(126, 132, 142, 255);

  // ---- Relojes de las animaciones de entrada -------------------------------
  // Cambiar de seccion, de vista o volver del detalle relanza la cascada de las
  // filas (cada una entra 35 ms despues de la anterior).
  const bool mmDetailNow = (s_mmSelected >= 0);
  if (s_mmMo.lastSection != s_mmSection || s_mmMo.lastView != s.mmView ||
      s_mmMo.lastPage != s_mmPage || (s_mmMo.lastDetail && !mmDetailNow)) {
    s_mmMo.rowT = 0.0f;
  }
  s_mmMo.lastSection = s_mmSection;
  s_mmMo.lastView = s.mmView;
  s_mmMo.lastPage = s_mmPage;
  s_mmMo.lastDetail = mmDetailNow;
  // Reloj de la cascada: tiempo REAL acumulado (segundos). Antes se topaba en
  // 1.0, que es un valor de tiempo y no de progreso: las filas cuyo retardo
  // (25 ms por indice) no cabia en ese segundo se quedaban medio fundidas para
  // siempre. Ahora avanza hasta 4 s y el progreso de cada fila se calcula
  // aparte, asi que todas terminan de entrar.
  if (s_mmMo.rowT < 4.0f) s_mmMo.rowT += dtA * g_animScale;
  if (!g_visualTheme.motion) s_mmMo.rowT = 4.0f;
  // Progreso 0..1 de la vista activa (lista <-> detalle): fundido de entrada.
  const float listE = Smooth01(EaseAppear("mm_list", !mmDetailNow, dtA, 13.0f, 18.0f));
  const float detE = Smooth01(EaseAppear("mm_detail", mmDetailNow, dtA, 13.0f, 18.0f));
  // Los widgets de ImGui (InputText, switches, subconfigs) van dentro de un
  // BeginChild. Segun la version de ImGui el child comparte la lista de la
  // ventana o estrena la suya, asi que el fundido se aplica a LAS DOS cuando son
  // distintas (aplicarlo dos veces al mismo buffer lo apagaria de mas).
  auto FadeChildFrom = [](ImDrawList* parent, int parentVtx, ImDrawList* child, int childVtx,
                          float a) {
    FadeVertsFrom(parent, parentVtx, a);
    if (child && child != parent) FadeVertsFrom(child, childVtx, a);
  };

  // ---- Telon: clic fuera cierra (mismo criterio que Ajustes / Theme Studio).
  if (g_showModuleManager) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(disp);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    if (ImGui::Begin("##mm_scrim", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
      bgDraw->AddRectFilled(ImVec2(0, 0), disp, FadeCol(IM_COL32(6, 9, 13, 140), e));
      bgDraw->AddRectFilled(ImVec2(mPos.x, mPos.y + 3.0f), ImVec2(mMax.x, mMax.y + 6.0f),
                            FadeCol(C32(0, 0, 0, 45), e), 18.0f);
      if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered()) {
        ModuleManagerClose();
        Sound::Play(Sound::Kind::Close);
      }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
  }

  // ---- Ventana del modal ----
  ImGui::SetNextWindowPos(mPos);
  ImGui::SetNextWindowSize(ImVec2(mw, mh));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
  if (ImGui::Begin("##module_manager", nullptr,
                   ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                   ImGuiWindowFlags_NoBackground)) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const int vtxStart = d->VtxBuffer.Size;
    const ImVec2 p0 = ImGui::GetWindowPos();
    const ImVec2 p1(p0.x + mw, p0.y + mh);

    Visual::OuterGlow(bgDraw, p0, p1, 14.0f, FadeCol(C32(0, 0, 0, 158), e), 1.0f, 12.0f);
    d->AddRectFilled(p0, p1, FadeCol(C32(8, 8, 8, 214), e), 18.0f);
    {
      const float bc = Visual::BevelCut(18.0f);
      d->AddLine(ImVec2(p0.x + bc, p0.y + 0.5f), ImVec2(p1.x - bc, p0.y + 0.5f),
                 FadeCol(C32(255, 255, 255, 22), e), 1.0f);
    }
    // 1. Cabecera: glifo + titulo + contador + vista + buscador + cerrar.
    {
      const ImVec2 h0(p0.x, p0.y), h1(p1.x, p0.y + kHeadH);
      d->AddRectFilled(h0, h1, FadeCol(C32(8, 8, 8, 205), e), 18.0f,
                       ImDrawFlags_RoundCornersTop);
      d->AddLine(ImVec2(h0.x, h1.y - 0.5f), ImVec2(h1.x, h1.y - 0.5f),
                 FadeCol(C32(255, 255, 255, 16), e), 1.0f);
      {
        const ImVec2 wc(h1.x - 46.0f, (h0.y + h1.y) * 0.5f);
        d->PushClipRect(h0, h1, true);
        if (g_iconFont) {
          DrawFontIcon(d, g_iconFont, (ImWchar)0xf5fd, wc, 52.0f,
                       FadeCol(C32(255, 255, 255, 26), e), ICON_ROT_MARK);
        }
        d->PopClipRect();
      }
      {
        const ImVec2 gc(h0.x + 28.0f, (h0.y + h1.y) * 0.5f);
        d->AddCircleFilled(ImVec2(gc.x + 0.5f, gc.y + 1.0f), 13.0f,
                           FadeCol(C32(0, 0, 0, 120), e));
        if (g_iconFont) {
          DrawFontIcon(d, g_iconFont, (ImWchar)0xf5fd, gc, 21.0f,
                       FadeCol(SUB_RED, e), ICON_ROT_MARK * 0.6f);
        } else {
          DrawIconGrid(d, gc, 16.0f, FadeCol(SUB_RED, e));
        }
      }
      if (g_headFont) ImGui::PushFont(g_headFont);
      d->AddText(ImVec2(h0.x + 50.0f, h0.y + 11.0f), FadeCol(TXT, e), "MODULE MANAGER");
      if (g_headFont) ImGui::PopFont();
      if (g_smallFont) ImGui::PushFont(g_smallFont);
      {
        char sub[96];
        snprintf(sub, sizeof(sub), T("%d modulos   -   %d activos"),
                 (int)mods.size(), MmActiveIn(mods, -1));
        d->AddText(ImVec2(h0.x + 50.0f, h0.y + 34.0f), FadeCol(DIM, e), sub);
      }
      if (g_smallFont) ImGui::PopFont();

      // ---- Controles de la VISTA: conmutador amplia/compacta + buscador. Van en
      //      una lambda porque SOLO tienen sentido en la lista/detalle de
      //      modulos: con una herramienta acogida el header se queda limpio (la
      //      pagina trae su propia cabecera y su propio buscador).
      auto mmHeaderViewControls = [&]() {
      // Conmutador de VISTA (amplia / compacta / cuadricula) como BUTTON GROUP:
      // un unico mueble (pista hundida + filo comun), hairlines divisorias y el
      // segmento activo marcado por un PILL que se DESLIZA al cambiar de vista.
      // Los TRES iconos siguen dibujandose a mano (3 barras anchas / rejilla 2x2
      // / cuatro columnas) para no depender de glifos nuevos del atlas.
      const float segW = 38.0f, segH = 20.0f, segGap = 2.0f, grpPad = 3.0f;
      const float grpW = segW * 3.0f + segGap * 2.0f + grpPad * 2.0f;
      const float grpH = segH + grpPad * 2.0f;
      const ImVec2 g0(h1.x - 54.0f - 250.0f - 12.0f - grpW, h0.y + 15.0f);
      const ImVec2 g1(g0.x + grpW, g0.y + grpH);
      d->AddRectFilled(g0, g1, FadeCol(SUB_TRACK, e), 9.0f);
      d->AddRect(g0, g1, FadeCol(SUB_EDGE, e), 9.0f, 1.0f, 0);
      {
        // Hairlines entre segmentos: es lo que hace que se lea como UN control.
        for (int hs = 1; hs <= 2; ++hs) {
          const float dx = g0.x + grpPad + (segW + segGap) * (float)hs - segGap * 0.5f;
          d->AddLine(ImVec2(dx, g0.y + grpPad + 3.0f), ImVec2(dx, g1.y - grpPad - 3.0f),
                     FadeCol(C32(255, 255, 255, 22), e), 1.0f);
        }
      }
      // Vista activa saneada (la config la acota, pero un valor viejo no debe
      // sacar el pill fuera del mueble).
      const int mmView = (s.mmView < 0 || s.mmView > 2) ? 0 : s.mmView;
      const float segX[3] = { g0.x + grpPad,
                              g0.x + grpPad + (segW + segGap),
                              g0.x + grpPad + (segW + segGap) * 2.0f };
      const float pillTarget = segX[mmView];
      if (s_mmMo.pillX < 0.0f) s_mmMo.pillX = pillTarget;   // primer frame: sin desliz
      MmApproach(s_mmMo.pillX, pillTarget, dtA, 16.0f);
      const ImVec2 q0(s_mmMo.pillX, g0.y + grpPad);
      const ImVec2 q1(s_mmMo.pillX + segW, q0.y + segH);
      if (g_visualTheme.glow > 0.01f)
        Visual::OuterGlow(d, q0, q1, 8.0f, FadeCol(SUB_RED, e * 0.45f * g_visualTheme.glow), 1.0f, 4.0f);
      d->AddRectFilled(q0, q1, FadeCol(SUB_RED, e), 7.0f);
      d->AddRect(q0, q1, FadeCol(C32(255, 255, 255, 52), e), 7.0f, 1.0f, 0);
      float grpHover = 0.0f;
      for (int v = 0; v < 3; ++v) {
        const bool sel = (v == mmView);
        const ImVec2 b0(segX[v], g0.y + grpPad);
        const ImVec2 b1(b0.x + segW, b0.y + segH);
        const bool hov = ImGui::IsMouseHoveringRect(b0, b1) && e > 0.6f;
        char tid[32];
        snprintf(tid, sizeof(tid), "mmview%d", v);
        if (hov) { Sound::Hover(tid); grpHover = 1.0f; }
        if (hov && !sel && ImGui::IsMouseClicked(0)) {
          s.mmView = v;
          Sound::Play(Sound::Kind::Toggle);
        }
        // El icono se aclara tambien en el segmento inactivo (hover).
        const ImU32 ic = FadeCol(sel ? TXT : (hov ? SUB_LABEL_HOV : SUB_LABEL), e);
        const ImVec2 cc((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f);
        if (v == 0) {
          // Amplia: tres filas anchas (1 columna con descripcion).
          for (int r = 0; r < 3; ++r)
            d->AddRectFilled(ImVec2(cc.x - 7.0f, cc.y - 6.0f + (float)r * 5.0f),
                             ImVec2(cc.x + 7.0f, cc.y - 4.0f + (float)r * 5.0f), ic, 1.0f);
        } else if (v == 1) {
          // Compacta: rejilla 2x2 (dos columnas sin descripcion).
          for (int gy = 0; gy < 2; ++gy) {
            for (int gx = 0; gx < 2; ++gx) {
              d->AddRectFilled(ImVec2(cc.x - 7.0f + (float)gx * 8.0f, cc.y - 6.0f + (float)gy * 8.0f),
                               ImVec2(cc.x - 1.0f + (float)gx * 8.0f, cc.y + (float)gy * 8.0f), ic, 1.5f);
            }
          }
        } else {
          // Cuadricula: CUATRO columnas (cuatro modulos por fila).
          for (int c = 0; c < 4; ++c)
            d->AddRectFilled(ImVec2(cc.x - 7.6f + (float)c * 4.2f, cc.y - 6.0f),
                             ImVec2(cc.x - 5.0f + (float)c * 4.2f, cc.y + 6.0f), ic, 1.5f);
        }
      }
      // Etiqueta viva a la izquierda del grupo: aparece con el hover y dice QUE
      // es cada boton (antes eran dos iconos sin nombre que habia que adivinar).
      {
        const float tipE = EaseHover(s_mmMo.tipT, grpHover > 0.5f, dtA, 10.0f, 8.0f);
        if (tipE > 0.01f && g_boldFont) {
          const char* tl = (mmView == 2) ? T("vista cuadrícula")
                          : (mmView == 1) ? T("vista compacta") : T("vista amplia");
          const float tw = g_boldFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, tl).x;
          d->AddText(g_boldFont, 12.0f, ImVec2(g0.x - 10.0f - tw, (g0.y + g1.y) * 0.5f - 7.5f),
                     FadeCol(C32(226, 232, 238, 255), e * Smooth01(tipE)), tl);
        }
      }

      // Buscador (absorbe CTRL+F).
      const float seW = 250.0f;
      const ImVec2 sb0(h1.x - seW - 54.0f, h0.y + 15.0f);
      const ImVec2 sb1(h1.x - 54.0f, h0.y + 15.0f + 26.0f);
      d->AddRectFilled(sb0, sb1, FadeCol(SUB_CARD, e), 8.0f);
      d->AddRect(sb0, sb1, FadeCol(SUB_EDGE, e), 8.0f, 1.0f, 0);
      ImGui::SetCursorScreenPos(sb0);
      ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 5.0f));
      ImGui::PushStyleColor(ImGuiCol_FrameBg, C32(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_Border, C32(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_Text, TXT);
      ImGui::PushStyleColor(ImGuiCol_TextDisabled, SUB_MUTED);
      ImGui::PushItemWidth(seW);
      ImGui::InputTextWithHint("##mm_search", T("Buscar modulos..."), s_mmSearch,
                               sizeof(s_mmSearch));
      if (s_mmWantFocus) {
        ImGui::SetKeyboardFocusHere(-1);
        s_mmWantFocus = false;
      }
      // El campo enciende un halo cuando tiene el foco (antes no se sabia si el
      // teclado estaba en el buscador o en el juego).
      {
        const float sfe = EaseHover(s_mmMo.searchFocus,
                                    ImGui::IsItemActive() || ImGui::IsItemFocused(), dtA, 12.0f, 8.0f);
        const float sfeS = Smooth01(sfe);
        if (sfeS > 0.01f) {
          if (g_visualTheme.glow > 0.01f)
            Visual::OuterGlow(d, sb0, sb1, 7.0f,
                              FadeCol(SUB_RED, e * 0.40f * sfeS * g_visualTheme.glow), 1.0f, 8.0f);
          d->AddRect(sb0, sb1, FadeCol(SUB_RED, e * (0.35f + 0.55f * sfeS)), 8.0f, 1.0f, 0);
        }
      }
      ImGui::PopItemWidth();
      ImGui::PopStyleColor(4);
      ImGui::PopStyleVar(2);
      };
      // El conmutador de vista y el buscador SOLO existen en la lista/detalle de
      // modulos: con una herramienta acogida el header se queda limpio.
      if (s_mmPage == MmPageNone) mmHeaderViewControls();

      // Cerrar (X).
      {
        const ImVec2 c0(h1.x - 42.0f, h0.y + 16.0f), c1(h1.x - 16.0f, h0.y + 42.0f);
        const bool chov = ImGui::IsMouseHoveringRect(c0, c1) && e > 0.6f;
        if (chov) Sound::Hover("mmclose");
        d->AddRectFilled(c0, c1, FadeCol(chov ? SUB_CARD_HOV : SUB_CARD, e), 7.0f);
        d->AddRect(c0, c1, FadeCol(chov ? SUB_EDGE_HOV : SUB_EDGE, e), 7.0f, 1.0f, 0);
        DrawIconClose(d, ImVec2((c0.x + c1.x) * 0.5f, (c0.y + c1.y) * 0.5f), 11.0f,
                      FadeCol(chov ? TXT : SUB_LABEL, e));
        if (chov && ImGui::IsMouseClicked(0)) {
          ModuleManagerClose();
          Sound::Play(Sound::Kind::Close);
        }
      }
    }
    // 2. Sidebar: TRES SECCIONES CON DIVISOR (MODULOS / HERRAMIENTAS /
    //    CONFIGURACIONES). Cada fila lleva EL ICONO DE SU ENCABEZADO como
    //    watermark girado y recortado por la fila (mismo tratamiento que la
    //    cabecera de las listas) y un DATO VIVO a la derecha; la fila activa es
    //    un nav-item rojo y el resto tarjetas oscuras.
    //    El alto de fila se CALCULA para que todo quepa siempre: con 44px fijos
    //    las filas se comian el pie del gestor cuando el modal bajaba.
    const float sideTop = p0.y + kHeadH + 12.0f;
    const float sideBot = p1.y - 36.0f;
    // kind 0 = CATEGORIA del cliente (idx 0..5) · kind 1 = PAGINA acogida
    // (idx = MmPageId). Los glifos son LOS MISMOS que usaba el navbar para cada
    // funcion: cero vocabulario nuevo y el usuario ya los reconoce.
    struct MmSideRow {
      int kind, idx;
      const char* name;
      ImWchar fa;
      void (*fb)(ImDrawList*, ImVec2, float, ImU32);
    };
    const MmSideRow kMmCats[6] = {
      { 0, 0, T("Combate"),    (ImWchar)0xf54c, DrawIconGrid },
      { 0, 1, T("Movimiento"), (ImWchar)0xf70c, DrawIconSort },
      { 0, 2, "Player",        (ImWchar)0xf007, DrawIconPlayer },
      { 0, 3, T("Render"),     (ImWchar)0xf06e, DrawIconEye },
      { 0, 4, T("Mundo"),      (ImWchar)0xf0ac, DrawIconGlobe },
      { 0, 5, T("Misc"),          (ImWchar)0xf466, DrawIconPlus },
    };
    // HERRAMIENTAS: absorben sus modales.
    const MmSideRow kMmTools[3] = {
      { 1, MmPageKeybinds, "Keybinds",       (ImWchar)0xf084, DrawIconKey },
      { 1, MmPageConfigs,  "Config Manager", (ImWchar)0xf0c2, DrawIconCloud },
      { 1, MmPageTheme,    "Theme Studio",   (ImWchar)0xf53f, DrawIconThemeStudio },
    };
    // CONFIGURACIONES: el dia a dia del cliente.
    const MmSideRow kMmCfgs[1] = {
      { 1, MmPageSettings, T("Ajustes"),   (ImWchar)0xf013, DrawIconSettings },
    };
    struct MmSideItem { bool label; const char* text; MmSideRow row; };
    MmSideItem mmItems[16];
    int mmItemCount = 0, mmLabelCount = 0, mmRowCount = 0;
    auto mmLabel = [&](const char* l) {
      if (mmItemCount < 16) {
        mmItems[mmItemCount].label = true; mmItems[mmItemCount].text = l;
        ++mmItemCount; ++mmLabelCount;
      }
    };
    auto mmRowPush = [&](const MmSideRow& r) {
      if (mmItemCount < 16) {
        mmItems[mmItemCount].label = false; mmItems[mmItemCount].row = r;
        ++mmItemCount; ++mmRowCount;
      }
    };
    mmLabel(T("Módulos"));
    // Las categorias en MANTENIMIENTO no tienen fila: las siguientes suben solas.
    for (int i = 0; i < 6; ++i) if (!CatMaintenance(i)) mmRowPush(kMmCats[i]);
    mmLabel(T("Herramientas"));
    for (int i = 0; i < 3; ++i) mmRowPush(kMmTools[i]);
    mmLabel(T("Configuración"));
    mmRowPush(kMmCfgs[0]);
    // Reparto del alto: divisor de 19px + 3 de aire y filas de 24..44px con 3px
    // entre ellas, calculado del alto real del sidebar.
    const float mmLabelH = 19.0f, mmLabelGap = 3.0f, mmRowGap = 3.0f;
    float mmRowH = 44.0f;
    if (mmRowCount > 0) {
      const float avail = (sideBot - sideTop) - (float)mmLabelCount * (mmLabelH + mmLabelGap);
      mmRowH = (avail - (float)(mmRowCount - 1) * mmRowGap) / (float)mmRowCount;
      mmRowH = (std::max)(24.0f, (std::min)(44.0f, mmRowH));
    }
    // Por debajo de 38px el nombre y el dato comparten LINEA: el dato debajo no
    // cabria sin pisar la tipografia.
    const bool mmOneLine = (mmRowH < 38.0f);
    // Tipografia del sidebar: el rotulo en la FUENTE DE LOS ENCABEZADOS (Changa
    // One) y el dato en BOLD, que es el numero que se mira de reojo.
    const float kMmNamePx = mmOneLine ? 13.5f : 16.0f;
    const float kMmCntPx = mmOneLine ? 11.5f : 12.5f;
    const float mmWmPx = (std::max)(22.0f, mmRowH - 2.0f);   // watermark = la fila

    float mmY = sideTop;
    for (int i = 0; i < mmItemCount; ++i) {
      if (mmItems[i].label) {
        // ---- DIVISOR de seccion: el mismo mueble que los divisores de Ajustes
        //      (tick de accion 2x10 + rotulo con tracking + regla que se apaga).
        const float dy0 = mmY + (mmLabelH - 10.0f) * 0.5f;
        d->AddRectFilled(ImVec2(p0.x + kPad, dy0), ImVec2(p0.x + kPad + 2.0f, dy0 + 10.0f),
                         FadeCol(SUB_RED, e), 1.0f);
        char up[64];
        Utf8UpperCopy(up, sizeof(up), mmItems[i].text);
        if (g_boldFont) ImGui::PushFont(g_boldFont);
        float tx = p0.x + kPad + 11.0f;
        for (const char* q = up; *q;) {
          const unsigned char lb = (unsigned char)*q;
          int cl = 1;
          if ((lb & 0xE0) == 0xC0) cl = 2;
          else if ((lb & 0xF0) == 0xE0) cl = 3;
          else if ((lb & 0xF8) == 0xF0) cl = 4;
          if (cl > 1) {
            cl = 1;
            for (int k = 1; k < 4 && q[k]; k++) {
              if (((unsigned char)q[k] & 0xC0) != 0x80) break;
              cl++;
            }
          }
          char b[4] = { 0, 0, 0, 0 };
          for (int k = 0; k < cl; k++) b[k] = q[k];
          d->AddText(ImVec2(tx, mmY + 3.0f), FadeCol(C32(150, 156, 166, 255), e), b);
          tx += ImGui::CalcTextSize(b).x + 0.6f;
          q += cl;
        }
        if (g_boldFont) ImGui::PopFont();
        const float ruleX0 = tx + 8.0f, ruleX1 = p0.x + kSideW - 8.0f;
        if (ruleX1 - ruleX0 > 14.0f) {
          const float ry = mmY + mmLabelH * 0.5f;
          const float mid = ruleX0 + (ruleX1 - ruleX0) * 0.55f;
          d->AddRectFilledMultiColor(ImVec2(ruleX0, ry), ImVec2(mid, ry + 1.0f),
                                     FadeCol(SUB_SEC_RULE, e), FadeCol(SUB_SEC_RULE, e),
                                     IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
          d->AddRectFilledMultiColor(ImVec2(mid, ry), ImVec2(ruleX1, ry + 1.0f),
                                     FadeCol(SUB_SEC_RULE, e), FadeCol(SUB_SEC_RULE, e),
                                     IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
        }
        mmY += mmLabelH + mmLabelGap;
        continue;
      }
      const MmSideRow& row = mmItems[i].row;
      const ImVec2 r0(p0.x + kPad, mmY);
      const ImVec2 r1(p0.x + kSideW - 6.0f, mmY + mmRowH);
      mmY += mmRowH + mmRowGap;
      if (r1.y > sideBot) break;
      // La fila activa: la categoria (solo cuando NO hay pagina abierta) o la
      // pagina acogida que se esta viendo.
      const bool sel = (row.kind == 0) ? (s_mmPage == MmPageNone && s_mmSection == row.idx)
                                       : (s_mmPage == row.idx);
      const bool hov = ImGui::IsMouseHoveringRect(r0, r1) && e > 0.6f;
      char hid[32];
      snprintf(hid, sizeof(hid), "mmside%d", i);
      if (hov) Sound::Hover(hid);

      // Hover con easing propio por fila: el tinte y el filo se FUNDEN en vez de
      // encenderse de golpe, y la marca lateral crece con el.
      const float hv = EaseHover(s_mmMo.sideHover[i], hov, dtA, 14.0f, 9.0f);
      const float hve = Smooth01(hv);
      if (sel) {
        DrawRedNavItem(d, r0, r1, 1.0f, e);
      } else {
        d->AddRectFilled(r0, r1, FadeCol(SUB_CARD, e), 8.0f);
        if (hve > 0.01f) {
          d->AddRectFilled(r0, r1, FadeCol(SUB_CARD_HOV, e * hve), 8.0f);
          d->AddRect(r0, r1, FadeCol(SUB_EDGE_HOV, e * hve), 8.0f, 1.0f, 0);
          const float cy = (r0.y + r1.y) * 0.5f;
          const float bh = (8.0f + 14.0f * hve) * 0.5f;
          d->AddRectFilled(ImVec2(r0.x + 2.0f, cy - bh), ImVec2(r0.x + 4.0f, cy + bh),
                           FadeCol(SUB_RED, e * (0.35f + 0.6f * hve)), 1.0f);
        }
        d->AddRect(r0, r1, FadeCol(SUB_EDGE, e), 8.0f, 1.0f, 0);
      }
      // Watermark: el glifo de la fila (categoria o herramienta), grande, girado
      // a la derecha y RECORTADO por la fila (desborda por arriba y por abajo,
      // como en la cabecera de las listas). Con el hover crece y se corre 2px a
      // la izquierda: la fila respira sin mover el mueble.
      const ImU32 wmCol = FadeCol(sel ? C32(255, 255, 255, 150)
                                      : (hov ? C32(255, 255, 255, 124)
                                             : C32(255, 255, 255, 92)), e);
      const float wmCy = (r0.y + r1.y) * 0.5f;
      if (g_iconFont) {
        const ImVec2 wc(r1.x - 24.0f - 2.0f * hve, wmCy);
        d->PushClipRect(r0, r1, true);
        DrawFontIcon(d, g_iconFont, row.fa, wc, mmWmPx + 3.0f * hve, wmCol, ICON_ROT_MARK);
        d->PopClipRect();
      } else if (row.fb) {
        row.fb(d, ImVec2(r1.x - 22.0f - 2.0f * hve, wmCy), mmWmPx * 0.45f, wmCol);
      }
      // Nombre (con el hueco del watermark a la derecha y del dato a la
      // izquierda si comparten linea).
      const float nameW = (r1.x - 26.0f) - (r0.x + 16.0f) - (mmOneLine ? 54.0f : 0.0f);
      const ImU32 nameCol = FadeCol(sel ? TXT : (hov ? SUB_VALUE : SUB_LABEL), e);
      const float nameY = mmOneLine ? (r0.y + (mmRowH - kMmNamePx * 1.25f) * 0.5f) : (r0.y + 5.0f);
      if (g_headFont) {
        // Medido con Changa One: CfgTruncText mide en bold 14 y aqui recortaria
        // de mas (o de menos) segun la palabra.
        const std::string nm = MmTruncFont(g_headFont, kMmNamePx, row.name, nameW);
        d->AddText(g_headFont, kMmNamePx, ImVec2(r0.x + 16.0f, nameY), nameCol, nm.c_str());
      } else if (g_boldFont) {
        ImGui::PushFont(g_boldFont);
        const std::string nm = CfgTruncText(row.name, nameW, false);
        d->AddText(ImVec2(r0.x + 16.0f, nameY + 1.0f), nameCol, nm.c_str());
        ImGui::PopFont();
      }
      // Dato VIVO de la fila: en las categorias es "activos / total"; en las
      // paginas, un dato real de la herramienta (binds, perfil activo, acento,
      // modo claro/oscuro, overlays encendidos, tecla de apertura...).
      int actN = 0, totN = 0;
      char meta[48] = "";
      if (row.kind == 0) {
        actN = MmActiveIn(mods, row.idx);
        for (const ModuleInfo& m : mods) if (m.cat == row.idx) ++totN;
        if (s_mmMo.sidePrev[i] != actN) {
          if (s_mmMo.sidePrev[i] >= 0) s_mmMo.sidePulse[i] = 1.0f;
          s_mmMo.sidePrev[i] = actN;
        }
        snprintf(meta, sizeof(meta), "%d / %d", actN, totN);
      } else {
        switch (row.idx) {
          case MmPageKeybinds: {
            int bound = 0;
            for (const ModuleInfo& m : mods) if (m.pKey && *m.pKey) ++bound;
            snprintf(meta, sizeof(meta), "%d / %d", bound, (int)mods.size());
            break;
          }
          case MmPageConfigs:
            snprintf(meta, sizeof(meta), "%s",
                     s.activeProfile.empty() ? "local" : s.activeProfile.c_str());
            break;
          case MmPageTheme: {
            const ImVec4 ac = ImGui::ColorConvertU32ToFloat4(Visual::Accent(g_visualTheme, 1.0f));
            snprintf(meta, sizeof(meta), "#%02X%02X%02X", (int)(ac.x * 255.0f + 0.5f),
                     (int)(ac.y * 255.0f + 0.5f), (int)(ac.z * 255.0f + 0.5f));
            break;
          }
          case MmPageSettings:
            snprintf(meta, sizeof(meta), "%s", (s.themeMode == 2) ? "BLACK" : (s.themeDarkMode ? "DARK" : "LIGHT"));
            break;
          default: break;
        }
      }
      // El dato va en BOLD: el numero que cambia se lee de reojo y LATE cuando
      // cambia (en las categorias) para que se note lo que acaba de pasar.
      ImFont* cf = g_boldFont ? g_boldFont : g_bodyFont;
      if (cf && meta[0]) {
        const float pu = (row.kind == 0) ? MmPulse(s_mmMo.sidePulse[i], dtA) : 0.0f;
        const ImU32 ca = FadeCol(C32(255, 255, 255, (int)(188.0f + 67.0f * pu)), e);
        const ImU32 cb = FadeCol(sel ? C32(196, 203, 212, 255) : C32(142, 149, 159, 255), e);
        if (mmOneLine) {
          const float mw2 = cf->CalcTextSizeA(kMmCntPx, FLT_MAX, 0.0f, meta).x;
          d->AddText(cf, kMmCntPx, ImVec2(r1.x - 26.0f - mw2, r0.y + (mmRowH - kMmCntPx * 1.35f) * 0.5f),
                     cb, meta);
        } else {
          const float cy = r0.y + mmRowH - 19.0f;
          if (row.kind == 0) {
            // "activos / total": el vivo en blanco y el total en gris.
            char cntA[16], cntB[16];
            snprintf(cntA, sizeof(cntA), "%d", actN);
            snprintf(cntB, sizeof(cntB), "/ %d", totN);
            d->AddText(cf, kMmCntPx, ImVec2(r0.x + 16.0f, cy), ca, cntA);
            const float wa = cf->CalcTextSizeA(kMmCntPx, FLT_MAX, 0.0f, cntA).x;
            d->AddText(cf, kMmCntPx, ImVec2(r0.x + 16.0f + wa + 5.0f, cy), cb, cntB);
          } else {
            d->AddText(cf, kMmCntPx, ImVec2(r0.x + 16.0f, cy), cb, meta);
          }
        }
      }
      if (hov && ImGui::IsMouseClicked(0)) {
        if (row.kind == 0) {
          // CATEGORIA: vuelve a la lista de esa seccion (si estabas en una
          // herramienta, sales de ella).
          if (s_mmSection != row.idx || s_mmPage != MmPageNone) s_mmMo.rowT = 0.0f;
          s_mmSection = row.idx;
          s_mmPage = MmPageNone;
        } else {
          // HERRAMIENTA/CONFIGURACION: el contenido pasa a ser esa pagina.
          if (s_mmPage != row.idx) s_mmMo.rowT = 0.0f;
          s_mmPage = row.idx;
        }
        s_mmSelected = -1;   // al cambiar de seccion no se arrastra la seleccion
        Sound::Play(Sound::Kind::Click);
      }
    }
    // 3. Contenido. Dos estados excluyentes: detalle de un modulo o lista.
    const float contLeft = p0.x + kSideW + 2.0f;
    const float contRight = p1.x - kPad;
    const float contTop = p0.y + kHeadH + 12.0f;
    const float contBot = p1.y - 34.0f;
    const float contW = contRight - contLeft;
    const bool mmSearching = ModSearch::Trim(s_mmSearch).size() > 0;
    const bool mmSelOk = (s_mmSelected >= 0 && s_mmSelected < (int)mods.size());
    const bool mmDetail = mmSelOk;
    // Reserva a la derecha = scrollbar + aire: sin esto el riel recortaba el
    // final de la fila (el switch y el chip quedaban debajo del scroll).
    const float mmSb = ImGui::GetStyle().ScrollbarSize + 6.0f;

    // (A/B) LA vista: tarjeta grande del contenido. Dentro vive la LISTA de la
    // seccion activa o el DETALLE del modulo seleccionado. Los keybinds NO: se
    // gestionan en su propio modal (dock KEYBINDS), no aqui.
    {
      const ImVec2 a0(contLeft, contTop), a1(contRight, contBot);
      d->AddRectFilled(a0, a1, FadeCol(C32(12, 13, 16, 240), e), 10.0f);
      d->AddRect(a0, a1, FadeCol(C32(58, 60, 66, 205), e), 10.0f, 1.0f, 0);
      const float barH = 50.0f;
      if (s_mmPage != MmPageNone) {
        // ---- PAGINA ACOGIDA: la tarjeta es la superficie de la herramienta. El
        //      rect se PUBLICA (s_mmHostPos/Size) para que las cuatro grandes
        //      (Keybinds, Config Manager, Theme Studio y Ajustes) se dibujen
        //      DENTRO de ella mas abajo en DrawMenu, sin telon, sin placa y sin
        //      sombra propias.
        s_mmHostPos = a0;
        s_mmHostSize = ImVec2(a1.x - a0.x, a1.y - a0.y);
        s_mmHostReady = true;
      } else if (mmDetail) {
        // (B) DETALLE: la subconfig ocupa TODO el ancho y alto de la pestana.
        ModuleInfo& m = mods[s_mmSelected];
        // Fundido + deslizamiento corto al entrar: la pestana no aparece de golpe.
        const float de = detE;
        const ImVec2 vb0(a0.x + 12.0f, a0.y + 9.0f), vb1(a0.x + 128.0f, a0.y + 9.0f + 34.0f);
        const bool vhov = ImGui::IsMouseHoveringRect(vb0, vb1) && e > 0.6f;
        if (vhov) Sound::Hover("mmback");
        const float vhe = Smooth01(EaseHover(s_mmMo.backHover, vhov, dtA, 14.0f, 9.0f));
        d->AddRectFilled(vb0, vb1, FadeCol(SUB_CARD, e * de), 9.0f);
        if (vhe > 0.01f) d->AddRectFilled(vb0, vb1, FadeCol(SUB_CARD_HOV, e * de * vhe), 9.0f);
        d->AddRect(vb0, vb1, FadeCol(SUB_EDGE, e * de), 9.0f, 1.0f, 0);
        if (vhe > 0.01f) d->AddRect(vb0, vb1, FadeCol(SUB_EDGE_HOV, e * de * vhe), 9.0f, 1.0f, 0);
        {
          // Flecha "<" dibujada a mano (no depende de glifos horneados): se
          // desplaza 2px a la izquierda al pasar el raton.
          const ImVec2 ac(vb0.x + 18.0f - 2.0f * vhe, (vb0.y + vb1.y) * 0.5f);
          const ImU32 acol = FadeCol(vhov ? TXT : SUB_LABEL_HOV, e * de);
          d->AddLine(ImVec2(ac.x + 3.5f, ac.y - 6.0f), ImVec2(ac.x - 2.5f, ac.y), acol, 2.0f);
          d->AddLine(ImVec2(ac.x - 2.5f, ac.y), ImVec2(ac.x + 3.5f, ac.y + 6.0f), acol, 2.0f);
        }
        // "Volver" GRANDE y en BOLD: antes iba en small 11px y se perdia.
        if (g_boldFont) {
          d->AddText(g_boldFont, 14.0f, ImVec2(vb0.x + 36.0f, (vb0.y + vb1.y) * 0.5f - 8.0f),
                     FadeCol(vhov ? TXT : C32(226, 232, 238, 255), e * de), T("Volver"));
        }
        if (vhov && ImGui::IsMouseClicked(0)) {
          s_mmSelected = -1;
          Sound::Play(Sound::Kind::Click);
        }
        // Nombre + descripcion + watermark de su categoria + switch.
        const int mcat = (m.cat >= 0 && m.cat < 6) ? m.cat : 5;
        // El watermark entra corriendo 6px a la izquierda (dial de "acabas de
        // entrar en este modulo").
        const ImU32 wmCol2 = FadeCol(C32(255, 255, 255, 30), e * de);
        if (g_iconFont) {
          const ImVec2 wc(a1.x - 40.0f + (1.0f - de) * 10.0f, a0.y + 24.0f);
          d->PushClipRect(ImVec2(a0.x + 136.0f, a0.y), ImVec2(a1.x, a0.y + barH), true);
          DrawFontIcon(d, g_iconFont, kMmCats[mcat].fa, wc, 52.0f, wmCol2, ICON_ROT_MARK);
          d->PopClipRect();
        }
        if (g_headFont) ImGui::PushFont(g_headFont);
        d->AddText(ImVec2(vb1.x + 16.0f, a0.y + 10.0f), FadeCol(TXT, e * de), m.name.c_str());
        if (g_headFont) ImGui::PopFont();
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        {
          const std::string dsc = CfgTruncText(m.desc, (a1.x - 100.0f) - (vb1.x + 16.0f), false);
          d->AddText(ImVec2(vb1.x + 16.0f, a0.y + 33.0f), FadeCol(MUTED, e * de), dsc.c_str());
        }
        if (g_smallFont) ImGui::PopFont();
        {
          // El switch es un widget de ImGui: no pasa por FadeCol, asi que se
          // funde a mano con el progreso de entrada para que no aparezca antes
          // que la barra y que la subconfig.
          const float swW2 = 34.0f;
          const int vtxSw = d->VtxBuffer.Size;
          ImGui::SetCursorScreenPos(ImVec2(a1.x - swW2 - 16.0f, a0.y + 15.0f));
          char swId2[64];
          snprintf(swId2, sizeof(swId2), "mmdsw_%s", m.id.c_str());
          if (CustomSwitchSmall(swId2, m.pEnabled)) {
            const bool nowOn = *(m.pEnabled);
            HUD::Notify(m.name, nowOn ? T("Módulo activado") : T("Módulo desactivado"), 2.0f,
                        nowOn ? HUD::ToastKind::Success : HUD::ToastKind::Disabled);
          }
          FadeVertsFrom(d, vtxSw, de);
        }
        d->AddLine(ImVec2(a0.x + 12.0f, a0.y + barH - 1.0f), ImVec2(a1.x - 12.0f, a0.y + barH - 1.0f),
                   FadeCol(C32(255, 255, 255, 14), e * de), 1.0f);
        // La subconfig REAL abarca todo el ancho util de la pestana (antes era
        // una columna centrada de 540px que dejaba dos franjas muertas). El
        // child tambien se lleva el alto restante completo.
        const float cfgInset = 12.0f;
        const float cfgW = contW - cfgInset * 2.0f - mmSb;
        const ImVec2 c0d(a0.x + cfgInset, a0.y + barH + 4.0f + (1.0f - de) * 14.0f);
        const int vtxCfg = d->VtxBuffer.Size;
        ImGui::SetCursorScreenPos(c0d);
        ImGui::BeginChild("##mm_cfg", ImVec2(cfgW + mmSb, (contBot - c0d.y) - 6.0f), false,
                          ImGuiWindowFlags_NoBackground);
        ImDrawList* dlCfg = ImGui::GetWindowDrawList();
        const int vtxCfgChild = dlCfg->VtxBuffer.Size;
        ImGui::PushItemWidth(cfgW);
        RenderModuleSubconfig(m, s, s_mmSelected);
        ImGui::PopItemWidth();
        ImGui::EndChild();
        FadeChildFrom(d, vtxCfg, dlCfg, vtxCfgChild, e * de);
      } else {
        // (A) LISTA. Filas visibles: la categoria activa o los resultados.
        std::vector<int> vis;
        vis.reserve(mods.size());
        for (int i = 0; i < (int)mods.size(); ++i) {
          const ModuleInfo& m = mods[i];
          // Categorias en mantenimiento: fuera tambien de los RESULTADOS de
          // busqueda (el usuario pidio que no se vean en el Module Manager).
          if (CatMaintenance(m.cat)) continue;
          if (mmSearching) {
            if (ModSearch::MatchHay(s_mmSearch, ModSearch::Hay(m.name.c_str(), m.id.c_str(),
                                                              m.desc.c_str())))
              vis.push_back(i);
          } else if (m.cat == s_mmSection) {
            vis.push_back(i);
          }
        }
        // Cabecera del area: seccion activa (o RESULTADOS) + cuantos modulos.
        if (g_headFont) ImGui::PushFont(g_headFont);
        d->AddText(ImVec2(a0.x + 16.0f, a0.y + 10.0f), FadeCol(TXT, e),
                   mmSearching ? T("Resultados") : kMmCats[s_mmSection].name);
        if (g_headFont) ImGui::PopFont();
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        {
          char hint[96];
          const char* vname = (s.mmView == 2) ? T("vista cuadrícula")
                            : (s.mmView == 1) ? T("vista compacta") : T("vista amplia");
          snprintf(hint, sizeof(hint), "%d %s   -   %s", (int)vis.size(), T("modulos"), vname);
          d->AddText(ImVec2(a0.x + 16.0f, a0.y + 33.0f), FadeCol(MUTED, e), hint);
        }
        if (g_smallFont) ImGui::PopFont();
        d->AddLine(ImVec2(a0.x + 12.0f, a0.y + barH - 1.0f), ImVec2(a1.x - 12.0f, a0.y + barH - 1.0f),
                   FadeCol(C32(255, 255, 255, 14), e), 1.0f);

        ImGui::SetCursorScreenPos(ImVec2(a0.x + 1.0f, a0.y + barH));
        ImGui::BeginChild("##mm_body", ImVec2(contW - 2.0f, (contBot - contTop) - barH - 2.0f), false,
                          ImGuiWindowFlags_NoBackground);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 c0 = ImGui::GetCursorScreenPos();
        const float innerL = c0.x + 10.0f;
        const float innerR = a1.x - 10.0f - mmSb;   // scrollbar reservada
        const float swW = 34.0f;
        // TRES VISTAS: amplia (1 columna con descripcion), compacta (2 columnas,
        // nombre + switch) y CUADRICULA (4 modulos por fila: tarjeta con el icono
        // de su categoria y el nombre en la banda inferior).
        const bool mmGrid = (s.mmView == 2);
        const bool mmTwo = (s.mmView == 1);
        const float gapY = mmGrid ? 8.0f : 6.0f;
        const float rowH = mmGrid ? 106.0f : (mmTwo ? 36.0f : 48.0f);
        const int cols = mmGrid ? 4 : (mmTwo ? 2 : 1);
        const float gapX = (cols > 1) ? 8.0f : 0.0f;
        const float cellW = ((innerR - innerL) - gapX * (float)(cols - 1)) / (float)cols;
        const int rows = (cols > 0) ? ((int)vis.size() + cols - 1) / cols : 0;

        if (vis.empty()) {
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          const char* msg = mmSearching ? T("Sin resultados para tu busqueda.")
                                        : T("Esta categoria no tiene modulos.");
          const ImVec2 ms = ImGui::CalcTextSize(msg);
          dl->AddText(ImVec2(innerL + ((innerR - innerL) - ms.x) * 0.5f, c0.y + 44.0f),
                      FadeCol(MUTED, e), msg);
          if (g_smallFont) ImGui::PopFont();
        }
        for (int vi = 0; vi < (int)vis.size(); ++vi) {
          ModuleInfo& m = mods[vis[vi]];
          const int modIdx = vis[vi];
          const int col = (cols > 0) ? (vi % cols) : 0;
          const int row = (cols > 0) ? (vi / cols) : 0;
          // Entrada ESCALONADA: cada fila entra 25 ms despues de la anterior y
          // sube 7px mientras se funde. El reloj (rowT) se reinicia al cambiar de
          // seccion, de vista o al volver del detalle, y su progreso se acota a
          // 0..1 para que TODAS las filas lleguen a opacidad plena.
          const float ra = (std::max)(0.0f, (std::min)(1.0f, (s_mmMo.rowT - (float)vi * 0.025f) * 5.5f));
          const float re = e * listE * ra;
          const ImVec2 r0(innerL + (float)col * (cellW + gapX),
                          c0.y + (float)row * (rowH + gapY) + (1.0f - ra) * 7.0f);
          const ImVec2 r1(r0.x + cellW, r0.y + rowH);
          // 1) Zona de clic: la fila excluye el ancho del switch (sin solapes) y
          //    la tarjeta de la CUADRICULA es la zona entera (no lleva switch).
          ImGui::SetCursorScreenPos(r0);
          char rowId[64];
          snprintf(rowId, sizeof(rowId), "mmrow_%s", m.id.c_str());
          if (mmGrid) ImGui::InvisibleButton(rowId, ImVec2(r1.x - r0.x, rowH));
          else ImGui::InvisibleButton(rowId, ImVec2((r1.x - r0.x) - swW - 18.0f, rowH));
          const bool hov = ImGui::IsItemHovered() && e > 0.6f;
          const bool clicked = ImGui::IsItemClicked(0);
          const bool on = m.pEnabled && *(m.pEnabled);
          const bool sel = (s_mmSelected == modIdx);
          // Hover con easing por fila (entra rapido, sale suave) + halo rojo.
          const float rhe = Smooth01(EaseHover(HoverAnim(std::string("mmrh_") + m.id), hov, dtA, 16.0f, 10.0f));
          // ---- VISTA CUADRICULA: tarjeta de 4 por fila con el icono de la
          // CATEGORIA del modulo centrado y el nombre en una BANDA INFERIOR que
          // se enciende con el color de accion cuando el modulo esta activo
          // (mismo relleno que las barras de accion del cliente) y queda hundida
          // cuando no. Solo eso: sin descripcion, sin chip de keybind y sin
          // switch. El clic IZQUIERDO activa/desactiva (la banda es el estado) y
          // el DERECHO abre la ficha del modulo para configurarlo.
          if (mmGrid) {
            const float rad = 10.0f, bandH = 30.0f;
            const ImVec2 t0(r0.x, r0.y - 2.0f * rhe), t1(r1.x, r1.y - 2.0f * rhe);
            if (rhe > 0.01f && g_visualTheme.glow > 0.01f)
              Visual::OuterGlow(dl, t0, t1, rad,
                                FadeCol(SUB_RED, re * 0.20f * rhe * g_visualTheme.glow), 1.0f, 7.0f);
            dl->AddRectFilled(t0, t1, FadeCol(SUB_CARD, re), rad);
            if (rhe > 0.01f) dl->AddRectFilled(t0, t1, FadeCol(SUB_CARD_HOV, re * rhe), rad);
            // Icono de la categoria (el mismo del sidebar y de las otras vistas).
            const int gcat = (m.cat >= 0 && m.cat < 6) ? m.cat : 5;
            const ImVec2 gc((t0.x + t1.x) * 0.5f, t0.y + (rowH - bandH) * 0.5f + 1.0f);
            const ImU32 gcol = FadeCol(on ? C32(255, 255, 255, 210)
                                         : C32(150, 156, 166, 190), re);
            if (g_iconFont) {
              DrawFontIcon(dl, g_iconFont, kMmCats[gcat].fa, gc, 34.0f, gcol, 0.0f);
            } else if (kMmCats[gcat].fb) {
              kMmCats[gcat].fb(dl, gc, 30.0f, gcol);
            }
            // Banda del nombre (esquinas de abajo redondeadas: cierra la tarjeta).
            const ImVec2 b0(t0.x, t1.y - bandH), b1(t1.x, t1.y);
            dl->AddRectFilled(b0, b1, FadeCol(on ? SUB_RED : SUB_TRACK, re), rad,
                              ImDrawFlags_RoundCornersBottom);
            ImFont* nf = g_boldFont ? g_boldFont : g_bodyFont;
            if (nf) {
              const std::string gnm = MmTruncFont(nf, 13.0f, m.name, (b1.x - b0.x) - 16.0f);
              const float gnw = nf->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, gnm.c_str()).x;
              const ImU32 gink = on ? FadeCol(NAV_INK_REST, re)
                                    : FadeCol(hov ? SUB_LABEL_HOV : SUB_LABEL, re);
              dl->AddText(nf, 13.0f,
                          ImVec2((b0.x + b1.x) * 0.5f - gnw * 0.5f, b0.y + (bandH - 17.0f) * 0.5f),
                          gink, gnm.c_str());
            }
            // Filo de la tarjeta (se aclara con el hover, como las filas).
            dl->AddRect(t0, t1, FadeCol(SUB_EDGE, re), rad, 1.0f, 0);
            if (rhe > 0.01f) dl->AddRect(t0, t1, FadeCol(SUB_EDGE_HOV, re * rhe), rad, 1.0f, 0);
            if (hov) Sound::Hover(m.id.c_str());
            if (hov && ImGui::IsMouseClicked(0)) {
              if (m.pEnabled) {
                *m.pEnabled = !on;
                const bool nowOn = *m.pEnabled;
                HUD::Notify(m.name, nowOn ? T("Módulo activado") : T("Módulo desactivado"), 2.0f,
                            nowOn ? HUD::ToastKind::Success : HUD::ToastKind::Disabled);
              }
              Sound::Play(Sound::Kind::Toggle);
            } else if (hov && ImGui::IsMouseClicked(1)) {
              s_mmSelected = modIdx;   // clic derecho: la ficha del modulo
              Sound::Play(Sound::Kind::Click);
            }
            continue;
          }
          // 2) TARJETA + contenido. Va DESPUES del item de clic y ANTES del
          //    switch: asi el switch queda dibujado POR ENCIMA de la tarjeta
          //    (antes era al reves y los toggles quedaban tapados).
          if (rhe > 0.01f && g_visualTheme.glow > 0.01f)
            Visual::OuterGlow(dl, r0, r1, 8.0f, FadeCol(SUB_RED, re * 0.16f * rhe * g_visualTheme.glow),
                              1.0f, 7.0f);
          dl->AddRectFilled(r0, r1, FadeCol(SUB_CARD, re), 7.0f);
          if (!sel && rhe > 0.01f) dl->AddRectFilled(r0, r1, FadeCol(SUB_CARD_HOV, re * rhe), 7.0f);
          if (sel) dl->AddRectFilled(r0, r1, FadeCol(SUB_CARD_HOV, re), 7.0f);
          dl->AddRect(r0, r1, FadeCol(sel ? C32(255, 255, 255, 56) : SUB_EDGE, re), 7.0f, 1.0f, 0);
          if (!sel && rhe > 0.01f) dl->AddRect(r0, r1, FadeCol(SUB_EDGE_HOV, re * rhe), 7.0f, 1.0f, 0);
          if (sel) {
            dl->AddRectFilled(ImVec2(r0.x + 1.0f, r0.y + 7.0f), ImVec2(r0.x + 3.0f, r1.y - 7.0f),
                              FadeCol(SUB_RED, re), 1.0f);
          }
          // Icono de la categoria del modulo (identifica el resultado buscado):
          // se corre 2px a la derecha con el hover.
          const int mcat = (m.cat >= 0 && m.cat < 6) ? m.cat : 5;
          const ImU32 micol = FadeCol(on ? C32(255, 255, 255, 200)
                                         : C32(150, 156, 166, 190), re);
          if (g_iconFont) {
            DrawFontIcon(dl, g_iconFont, kMmCats[mcat].fa,
                         ImVec2(r0.x + 21.0f + 2.0f * rhe, r0.y + rowH * 0.5f), 15.0f, micol, 0.0f);
          } else if (kMmCats[mcat].fb) {
            kMmCats[mcat].fb(dl, ImVec2(r0.x + 21.0f + 2.0f * rhe, r0.y + rowH * 0.5f), 13.0f, micol);
          }
          const float textX = r0.x + 40.0f + 2.0f * rhe;
          const float textW = (r1.x - swW - 20.0f) - textX - 8.0f;
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          const std::string nm = CfgTruncText(m.name, textW, false);
          dl->AddText(ImVec2(textX, r0.y + (mmTwo ? 9.0f : 7.0f)),
                      FadeCol(on ? TXT : SUB_LABEL, re), nm.c_str());
          if (g_bodyFont) ImGui::PopFont();
          if (!mmTwo) {
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            const std::string dsc = CfgTruncText(m.desc, textW, false);
            dl->AddText(ImVec2(textX, r0.y + 27.0f), FadeCol(MUTED, re), dsc.c_str());
            // Chip de keybind (solo lectura): la captura vive en Keybinds y en
            // la pestana de detalle del modulo.
            if (m.pKey && *(m.pKey) != 0) {
              const std::string ks = KeyToStr(*(m.pKey), m.id);
              const ImVec2 kw = ImGui::CalcTextSize(ks.c_str());
              const ImVec2 k0(r1.x - swW - 24.0f - kw.x - 12.0f, r0.y + (rowH - 18.0f) * 0.5f);
              const ImVec2 k1(k0.x + kw.x + 12.0f, k0.y + 18.0f);
              dl->AddRectFilled(k0, k1, FadeCol(SUB_TRACK, re), 6.0f);
              dl->AddRect(k0, k1, FadeCol(SUB_TRACK_EDGE, re), 6.0f, 1.0f, 0);
              dl->AddText(ImVec2(k0.x + 6.0f, k0.y + 2.0f), FadeCol(SUB_LABEL, re), ks.c_str());
            }
            if (g_smallFont) ImGui::PopFont();
          }
          // 3) Switch (activar). Al final: por encima de la tarjeta.
          ImGui::SetCursorScreenPos(ImVec2(r1.x - swW - 12.0f, r0.y + (rowH - 17.0f) * 0.5f));
          char swId[64];
          snprintf(swId, sizeof(swId), "mmsw_%s", m.id.c_str());
          if (CustomSwitchSmall(swId, m.pEnabled)) {
            const bool nowOn = *(m.pEnabled);
            HUD::Notify(m.name, nowOn ? T("Módulo activado") : T("Módulo desactivado"), 2.0f,
                        nowOn ? HUD::ToastKind::Success : HUD::ToastKind::Disabled);
          }
          if (hov) Sound::Hover(m.id.c_str());
          if (clicked) {
            // La fila abre la PESTANA de detalle del modulo.
            s_mmSelected = modIdx;
            Sound::Play(Sound::Kind::Click);
          }
        }
        // Alto de contenido = alto real de la rejilla (las filas son draw list).
        ImGui::SetCursorScreenPos(ImVec2(c0.x, c0.y + (float)rows * (rowH + gapY)));
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        ImGui::EndChild();
      }
    }

    // 4. Pie: pistas de uso + contador global.
    {
      const float fy = p1.y - 26.0f;
      d->AddLine(ImVec2(p0.x + 12.0f, fy), ImVec2(p1.x - 12.0f, fy),
                 FadeCol(C32(255, 255, 255, 14), e), 1.0f);
      if (g_smallFont) ImGui::PushFont(g_smallFont);
      char foot[192];
      // La pista de ESC es VIVA: con una herramienta acogida dice que vuelve a
      // la lista; con una subconfig abierta, tambien; y en la lista, que cierra
      // el menu (que es lo que hace de verdad).
      if (s_mmPage != MmPageNone) {
        snprintf(foot, sizeof(foot), "%s   -   ESC %s",
                 T("la barra de la izquierda cambia de herramienta"), T("vuelve a la lista"));
      } else if (s.mmView == 2) {
        // La cuadricula no tiene switch ni chip de keybind: el clic ACTIVA y el
        // clic derecho abre la ficha, asi que la pista cambia con la vista.
        snprintf(foot, sizeof(foot), "%s   -   %s   -   ESC %s",
                 T("clic: activar"), T("clic derecho: configurar"),
                 mmDetail ? T("vuelve a la lista") : T("cierra el menu"));
      } else {
        snprintf(foot, sizeof(foot), "%s   -   %s   -   %s   -   ESC %s",
                 T("activar: switch"), T("configurar: clic en la fila"),
                 T("cambiar vista: botones de la cabecera"),
                 mmDetail ? T("vuelve a la lista") : T("cierra el menu"));
      }
      d->AddText(ImVec2(p0.x + kPad, fy + 6.0f), FadeCol(MUTED, e), foot);
      // Contador global en BOLD y con LATIDO cada vez que cambia el total de
      // activos: el resumen de todo lo que hace el gestor.
      const float exitW = 86.0f, exitH = 24.0f;
      const ImVec2 eb0(p1.x - kPad - exitW, fy + 4.0f);
      const ImVec2 eb1(p1.x - kPad, fy + 4.0f + exitH);
      {
        const int actNow = MmActiveIn(mods, -1);
        if (s_mmMo.countPrev != actNow) {
          if (s_mmMo.countPrev >= 0) s_mmMo.countPulse = 1.0f;
          s_mmMo.countPrev = actNow;
        }
        const float cp = MmPulse(s_mmMo.countPulse, dtA);
        char act[64];
        snprintf(act, sizeof(act), "%d / %d %s", actNow, (int)mods.size(), T("activos"));
        ImFont* pf = g_boldFont ? g_boldFont : g_smallFont;
        if (pf) {
          const float px = 12.5f + 0.8f * cp;
          const float aw = pf->CalcTextSizeA(px, FLT_MAX, 0.0f, act).x;
          d->AddText(pf, px, ImVec2(eb0.x - 14.0f - aw, fy + 6.0f),
                     FadeCol(C32(255, 255, 255, (int)(186.0f + 69.0f * cp)), e), act);
        }
      }
      // SALIR (absorbe el boton del navbar): describe la descarga limpia de la
      // DLL. NO cierra Minecraft: el juego sigue vivo, el cliente se va.
      {
        const bool ehov = ImGui::IsMouseHoveringRect(eb0, eb1) && e > 0.6f;
        if (ehov) Sound::Hover("mmexit");
        d->AddRectFilled(eb0, eb1, FadeCol(ehov ? SUB_CARD_HOV : SUB_CARD, e), 7.0f);
        d->AddRect(eb0, eb1, FadeCol(ehov ? SUB_EDGE_HOV : SUB_EDGE, e), 7.0f, 1.0f, 0);
        const ImVec2 ec(eb0.x + 17.0f, (eb0.y + eb1.y) * 0.5f);
        if (g_iconFont) {
          DrawFontIcon(d, g_iconFont, (ImWchar)0xf011, ec, 13.0f,
                       FadeCol(ehov ? SUB_RED : SUB_LABEL, e), 0.0f);
        } else {
          DrawIconPower(d, ec, 11.0f, FadeCol(ehov ? SUB_RED : SUB_LABEL, e));
        }
        if (g_boldFont) {
          char up[24];
          Utf8UpperCopy(up, sizeof(up), T("Salir"));
          d->AddText(g_boldFont, 11.5f, ImVec2(eb0.x + 30.0f, (eb0.y + eb1.y) * 0.5f - 7.0f),
                     FadeCol(ehov ? C32(255, 122, 122, 255) : SUB_LABEL, e), up);
        }
        if (ehov && ImGui::IsMouseClicked(0)) {
          Sound::Play(Sound::Kind::Warn);
          HUD::Notify("Cloud Client", T("Descargando cliente... hasta pronto."), 3.0f);
          s.selfDestruct = true;
        }
      }
      if (g_smallFont) ImGui::PopFont();
    }

    FadeVertsFrom(d, vtxStart, e);
  }
  ImGui::End();
  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
}

// ---------------------------------------------------------------------------
// POPOVER DE PERFIL (2026-09-21) — la primera entrada del navbar
// ---------------------------------------------------------------------------
// Se despliega ENCIMA de la barra, en la misma franja que la barra de categorias
// del ClickGUI: placa solida 8,8,8,214 r14 + filo blanco 22 + hairline cenital.
//
//   [cabecera] PERFIL + pastilla de estado + cerrar
//   [hero]     avatar (textura GL real) + nombre visible + @usuario + id + copiar
//   [izq]      CUENTA (id, alta en Discord, antiguedad) y SESION (estado,
//              caducidad, token enmascarado, origen del dato)
//   [der]      CLIENTE (DLL, juego, FPS/ping, uptime) y AJUSTES (4 interruptores)
//   [pie]      Refrescar · Copiar resumen · Abrir Discord · Cerrar sesion
//
// Sin sesion, el cuerpo se sustituye por un estado vacio que explica de donde
// sale el acceso (la web) y ofrece abrirla o buscar la cuenta en el navegador.

void DrawMenu(Settings& s) {
  ImVec2 disp = ImGui::GetIO().DisplaySize;
  if (disp.x <= 100.0f || disp.y <= 100.0f) return;

  // Los IDs de los sliders llevan un sufijo por frame (ver CustomSliderCompact).
  // Se reinicia aqui, una sola vez por frame, para que el orden de llamadas sea
  // el mismo y el widget conservado por ImGui sea estable al arrastrar.
  g_widgetSeq = 0;

  float dt = ImGui::GetIO().DeltaTime;
  float t = (float)ImGui::GetTime();
  Sound::SetEnabled(s.uiSounds);   // sonidos de interaccion (Theme Studio)
  Sound::SetVolume(s.uiSoundVolume); // volumen de las interacciones
  Sound::SetPack(s.soundPack);     // pack de sintesis (Clasico/Cristal/Profundo)

  g_animScale = (std::max)(0.5f, (std::min)(2.0f, s.uiAnimSpeed)); // velocidad global
  g_visualTheme = Visual::FromSettings(s);
  COL_SPECTRAL = Visual::Accent(g_visualTheme);
  COL_SPECTRAL_GLOW = Visual::Accent(g_visualTheme, .32f * g_visualTheme.glow);
  COL_SPECTRAL_DIM = Visual::Accent(g_visualTheme, .48f);
  // Familia del color de ACCION (Theme Studio > Acento > Barra de acciones). Sus
  // variantes salen del HSV del color elegido, asi que el lenguaje de estados
  // (hover luminoso, pulsado profundo, filo claro) se mantiene con cualquier
  // matiz: el rojo ya no es fijo.
  RefreshNavFamily();

  // -------------------------------------------------------------------------
  // SESION / LICENCIA: el archivo que comparte CloudLoader.exe (DPAPI). `Init` lo lee
  // una vez y `Tick` bombea lo que este en vuelo; los dos son no-ops si no hay
  // nada que hacer. La vista PERFIL se retiro (2026-09-21): aqui solo queda la
  // revalidacion del ACCESO en partida.
  // -------------------------------------------------------------------------
  Profile::Init();
  Profile::Tick();
  // Revalidacion periodica del ACCESO mientras se juega: si al usuario le quitan
  // el rol o sale del servidor, el cliente se entera solo (y lo dice una vez).
  // Cada 10 min, y sin bloquear: va por el mismo canal HTTP del perfil.
  {
    static float s_accessAt = 0.0f;
    static bool s_hadAccess = false;      // alguna vez se comprobo y se concedio
    static bool s_accessLostSaid = false;
    const float nowT = (float)ImGui::GetTime();
    if (s_accessAt <= 0.0f) s_accessAt = nowT + 25.0f;      // primera: a los 25 s
    if (nowT >= s_accessAt) {
      s_accessAt = nowT + 600.0f;
      Profile::Refresh(true);
      Profile::RefreshGate(false);
    }
    // Solo se avisa de ACCESO RETIRADO (se tenia y ya no): sin token propio el
    // gate no puede opinar, y eso no es un aviso para el usuario.
    if (Profile::GetGate() == Profile::Gate::Allowed) {
      s_hadAccess = true;
      s_accessLostSaid = false;                             // (se recupero)
    } else if (Profile::GetGate() == Profile::Gate::Denied && s_hadAccess && !s_accessLostSaid) {
      s_accessLostSaid = true;
      HUD::Notify(T("Sin acceso"), T("tu cuenta ya no tiene licencia: revisa tu cuenta en Cloud Client"), 5.0f,
                  HUD::ToastKind::Error);
    }
  }

  if (!g_windowLayoutsLoaded) {
    if (s.visualLayoutRevision < 8) {
      const float top = 36.0f;
      const float cw = 310.0f, gap = 14.0f;
      if (disp.x >= 1800.0f) {
        // Pantallas amplias (1080p+): distribución horizontal en 6 columnas ordenadas
        s.clickGuiLayout = { 20.0f, top, cw, 240.0f };                      // Combat
        s.movementLayout = { 20.0f + (cw + gap), top, cw, 240.0f };          // Movement
        s.playerLayout   = { 20.0f + (cw + gap) * 2.0f, top, cw, 240.0f };   // Player
        s.renderLayout   = { 20.0f + (cw + gap) * 3.0f, top, cw, 240.0f };   // Render
        s.worldLayout    = { 20.0f + (cw + gap) * 4.0f, top, cw, 240.0f };   // World
        s.miscLayout     = { 20.0f + (cw + gap) * 5.0f, top, cw, 240.0f };   // Misc
      } else {
        // Cuadrícula 3x2 espaciada
        const float c0 = 20.0f, c1 = c0 + cw + gap, c2 = c1 + cw + gap;
        const float r1 = top + 260.0f;
        s.clickGuiLayout = { c0, top, cw, 240.0f };
        s.movementLayout = { c1, top, cw, 240.0f };
        s.playerLayout   = { c2, top, cw, 240.0f };
        s.renderLayout   = { c0, r1, cw, 240.0f };
        s.worldLayout    = { c1, r1, cw, 240.0f };
        s.miscLayout     = { c2, r1, cw, 240.0f };
      }
      s.keybindLayout  = { 20.0f, 560.0f, 360.0f, 440.0f };
      s.profileLayout  = { 400.0f, 560.0f, 300.0f, 390.0f };
      s.themeLayout    = { 720.0f, 560.0f, 300.0f, 440.0f };

      s.glassOpacity = 0.34f;
      s.glassBorderOpacity = 0.16f;
      s.glassShadowIntensity = 0.30f;
      s.windowRounding = 8.0f;
      if (s.themeBaseColor < 0 || s.themeBaseColor > 8) s.themeBaseColor = 6;
      s.visualLayoutRevision = 8;
    }
    auto loadLayout = [](const Settings::WindowLayout& from, WindowState& to) {
      to.pos = ImVec2(from.x, from.y);
      to.size = ImVec2(from.width, from.height);
    };
    loadLayout(s.clickGuiLayout, g_winClickGUI);
    loadLayout(s.keybindLayout, g_winKeybinds);
    loadLayout(s.themeLayout, g_winTheme);
    loadLayout(s.movementLayout, g_winMovement);
    loadLayout(s.playerLayout, g_winPlayer);
    loadLayout(s.renderLayout, g_winRender);
    loadLayout(s.worldLayout, g_winWorld);
    loadLayout(s.miscLayout, g_winMisc);
    g_windowLayoutsLoaded = true;
  }

  ImDrawList* bgDraw = ImGui::GetBackgroundDrawList();

  // Entrada del menu: la announce bar cae desde arriba y el dock sube desde
  // abajo. El gap >0.5s entre llamadas a DrawMenu delata la reapertura.
  static double s_lastMenuFrame = -1.0;
  static float s_entrance = 0.0f;
  {
    const double nowT = ImGui::GetTime();
    if (s_lastMenuFrame < 0.0 || nowT - s_lastMenuFrame > 0.5) {
      s_entrance = 0.0f;
      // Reabrir el menú parte limpio: sin modal de configs de la sesión anterior.
      g_showConfigManager = false;
      g_showSpotlight = false;
      // El buscador arranca SIN filtros (el termino escrito se conserva en la
      // sesion): si el usuario los quiere, los despliega con su boton.
      s_spFiltersOpen = false;
      s_spCat = 0;
      s_spState = 0;
      s_cfgOpenT = 0.0f;
    }
    s_lastMenuFrame = nowT;
    const float dtE = dt > 0.0f ? dt : 0.016f;
    s_entrance = (std::min)(1.0f, s_entrance + dtE * 3.2f);
  }
  const float entrance = g_visualTheme.motion ? Smooth01(s_entrance) : 1.0f;

  // Cierre del menú: al dejar de estar "abierto" el hook sigue mandando frames,
  // así que basta con bajar este progreso para que TODO se desvanezca junto.
  {
    const bool open = Client::Get().settings.menuOpen;
    // Idioma de la UI: se sincroniza cada frame desde la config (el selector
    // vive en Ajustes > Accesibilidad y la config se carga al inyectar).
    i18n::Lang() =
        (Client::Get().settings.uiLanguage == 1) ? i18n::Language::Spanish : i18n::Language::English;
    const float dtF = dt > 0.0f ? dt : 0.016f;
    if (!g_visualTheme.motion) s_menuFade = open ? 1.0f : 0.0f;
    else if (open) s_menuFade = 1.0f;
    else {
      s_menuFade -= dtF * 7.5f;
      if (s_menuFade < 0.0f) s_menuFade = 0.0f;
    }
  }
  const float menuFade = s_menuFade;

  // Atajo global de Spotlight / Command Palette (Ctrl+F). Con el GESTOR CENTRAL
  // activo (Ajustes > Interfaz) el buscador del ClickGUI no existe: CTRL+F abre
  // el gestor con el foco en su campo de busqueda.
  if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F)) {
    if (s.moduleManager) {
      ModuleManagerToggle(-1, true);
      if (!g_showModuleManager) s_mmWantFocus = false;
    } else {
      g_showSpotlight = !g_showSpotlight;
      if (g_showSpotlight) {
        // Los submenus del dock viven en la MISMA franja (justo encima del
        // navbar) que el buscador: si quedaran abiertos taparian la barra y se
        // comerian los clics del campo de texto.
        g_clickSubmenuOpen = false;
        g_kbSubmenuOpen = false;
        g_diSubmenuOpen = false;
        g_musicSubmenuOpen = false;
        // Estado natural del buscador: SIN filtros. El usuario los despliega
        // con el boton de filtros si los quiere.
        s_spFiltersOpen = false;
        s_spCat = 0;
        s_spState = 0;
        s_spotlightFocusInput = true;
        s_spotlightSelectedIndex = 0;
      }
    }
  }

  // -------------------------------------------------------------------------
  // GESTOR CENTRAL DE MODULOS: con `Settings::moduleManager` activo, las 6
  // listas desplegables del ClickGUI y el buscador flotante (CTRL+F) NO existen:
  // toda la gestion de modulos pasa por el modal. Los KEYBINDS no: siguen en su
  // modal de siempre, que se abre desde el dock igual que antes.
  // Se limpian aqui los flags una vez por frame para que activar el modo con
  // ventanas abiertas no deje nada vivo detras del gestor.
  // -------------------------------------------------------------------------
  if (s.moduleManager) {
    g_clickSubmenuOpen = false;
    g_diSubmenuOpen = false;
    g_musicSubmenuOpen = false;
    if (g_showSpotlight) g_showSpotlight = false;
    g_winClickGUI.open = g_winMovement.open = g_winPlayer.open = false;
    g_winRender.open = g_winWorld.open = g_winMisc.open = false;
  }

  // -------------------------------------------------------------------------
  // 2. STICKY ANNOUNCE BAR (.announce de preview.html)
  // -------------------------------------------------------------------------
  // Aparicion/cierre con fundido: la pill entra desde arriba al abrir el menu y
  // se desvanece al cerrarla, en lugar de desaparecer de golpe.
  const float announceA = EaseAppear("announce", true, dt);
  const float announceFade = announceA * entrance * menuFade;
  if (announceA > 0.001f) {
    // ---- Contenido: 5 datos vivos (NAME, FPS, BPS, PING y VERSION)
    struct StatItem {
      ImWchar fa;
      const char* label;
      char value[40];
    };
    char pingBuf[16];
    if (Stats::Ping() >= 0) snprintf(pingBuf, sizeof(pingBuf), "%d ms", Stats::Ping());
    else snprintf(pingBuf, sizeof(pingBuf), "-");

    StatItem items[5] = {
      { FaCodepoint(ICON_FA_USER),           "NAME",    {} },
      { FaCodepoint(ICON_FA_GAUGE_HIGH),     "FPS",     {} },
      { FaCodepoint(ICON_FA_PERSON_RUNNING), "BPS",     {} },
      { FaCodepoint(ICON_FA_WIFI),           "PING",    {} },
      { FaCodepoint(ICON_FA_CUBE),           "VERSION", {} },
    };
    snprintf(items[0].value, sizeof(items[0].value), "%s", Stats::Username());
    snprintf(items[1].value, sizeof(items[1].value), "%d", (int)(Stats::Fps() + 0.5f));
    snprintf(items[2].value, sizeof(items[2].value), "%.1f", Stats::Bps());
    snprintf(items[3].value, sizeof(items[3].value), "%s", pingBuf);
    snprintf(items[4].value, sizeof(items[4].value), "%s", Stats::kVersion);

    // Tipografía unificada: títulos bold centrados, datos e iconos de mayor escala
    const float labelPx = 11.5f, valuePx = 15.0f, glyphPx = 17.5f, itemGap = 24.0f;
    char labelBuf[5][16];
    ImVec2 labelDim[5], valueDim[5];
    float itemW[5];
    float contentW = 0.0f;
    for (int i = 0; i < 5; i++) {
      snprintf(labelBuf[i], sizeof(labelBuf[i]), "%s:", items[i].label);
      labelDim[i] = g_boldFont
          ? g_boldFont->CalcTextSizeA(labelPx, FLT_MAX, 0.0f, labelBuf[i])
          : ImGui::CalcTextSize(labelBuf[i]);
      valueDim[i] = g_boldFont
          ? g_boldFont->CalcTextSizeA(valuePx, FLT_MAX, 0.0f, items[i].value)
          : ImGui::CalcTextSize(items[i].value);
      itemW[i] = glyphPx + 9.0f + labelDim[i].x + 6.0f + valueDim[i].x;
      contentW += itemW[i];
      if (i) contentW += itemGap;
    }

    // ---- Integración Dynamic Island: Reproducción de Música al lado derecho
    const bool musicActive = Render::MusicPlayer::IsLive(s);
    const bool musicPlaying = Render::MusicPlayer::IsPlayingNow(s);
    static float s_barMusicAnim = 0.0f;
    s_barMusicAnim += ((musicActive ? 1.0f : 0.0f) - s_barMusicAnim) * (std::min)(1.0f, dt * 10.0f);
    const float musicAnimE = Smooth01(s_barMusicAnim);

    float musicBlockW = 0.0f;
    std::string elidedTitle;
    ImVec2 songDim(0.0f, 0.0f);
    const float covSize = 20.0f;
    const float eqWavesW = 16.0f;
    const float musicDivGap = 16.0f;

    if (musicAnimE > 0.001f) {
      std::string songTitle = Render::MusicPlayer::CurrentTitle(s);
      if (songTitle.empty()) songTitle = "Cloud Music";
      elidedTitle = songTitle;
      const float maxSongW = 135.0f;
      songDim = g_boldFont
          ? g_boldFont->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, elidedTitle.c_str())
          : ImGui::CalcTextSize(elidedTitle.c_str());
      if (songDim.x > maxSongW && g_boldFont) {
        while (elidedTitle.length() > 3 && g_boldFont->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, (elidedTitle + "...").c_str()).x > maxSongW) {
          elidedTitle.pop_back();
        }
        elidedTitle += "...";
        songDim = g_boldFont->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, elidedTitle.c_str());
      }
      musicBlockW = musicDivGap + 1.0f + 14.0f + covSize + 8.0f + songDim.x + 10.0f + eqWavesW;
    }

    const float statsPadX = 22.0f;
    const float totalContentW = contentW + musicBlockW * musicAnimE;
    float barW = (std::min)(disp.x * 0.94f, totalContentW + statsPadX * 2.0f);
    float barH = 42.0f;
    ImVec2 barPos((disp.x - barW) * 0.5f,
                  14.0f - (1.0f - entrance) * 30.0f - (1.0f - announceA) * 10.0f);

    // Halo tenue detrás de la placa adaptado al acento
    if (g_visualTheme.glow > 0.01f) {
      const ImU32 barGlowCol = Visual::Accent(g_visualTheme, 0.08f * g_visualTheme.glow * announceFade);
      Visual::OuterGlow(bgDraw, barPos, ImVec2(barPos.x + barW, barPos.y + barH), 26.0f,
                        barGlowCol, 1.0f, 6.0f);
    }

    ImGui::SetNextWindowPos(barPos);
    ImGui::SetNextWindowSize(ImVec2(barW, barH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));

    ImGuiWindowFlags aFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoBackground;

    if (ImGui::Begin("##announce_bar", nullptr, aFlags)) {
      ImDrawList* ad = ImGui::GetWindowDrawList();
      const int vertexStart = ad->VtxBuffer.Size;
      ImVec2 p0 = ImGui::GetWindowPos();
      ImVec2 p1(p0.x + barW, p0.y + barH);

      // Placa base con soporte completo para modo Negro (OLED / Pitch Black), Oscuro y Claro
      const float plateR = 10.0f;
      {
        ImDrawList* bgad = ImGui::GetBackgroundDrawList();
        Visual::OuterGlow(bgad, p0, p1, 11.0f, FadeCol(C32(0, 0, 0, 158), entrance * menuFade), 1.0f, 10.0f);
        if (void* btex = BackdropTexId()) {
          if (BackdropSize().x > 8.0f) {
            const float u0 = (std::max)(0.0f, (std::min)(1.0f, p0.x / disp.x));
            const float u1 = (std::max)(0.0f, (std::min)(1.0f, p1.x / disp.x));
            const float vTop = (std::max)(0.0f, (std::min)(1.0f, 1.0f - p0.y / disp.y));
            const float vBot = (std::max)(0.0f, (std::min)(1.0f, 1.0f - p1.y / disp.y));
            ad->AddImageRounded((ImTextureID)btex, p0, p1, ImVec2(u0, vTop), ImVec2(u1, vBot),
                                FadeCol(IM_COL32(255, 255, 255, 170), entrance * menuFade), plateR,
                                ImDrawFlags_RoundCornersAll);
          }
        }
        const ImU32 plateBg = Visual::BlackMode() ? C32(0, 0, 0, 240) : Visual::Pick(C32(8, 8, 8, 189), C32(245, 247, 250, 225));
        const ImU32 plateEdge = Visual::BlackMode() ? C32(255, 255, 255, 30) : Visual::Pick(C32(255, 255, 255, 18), C32(90, 98, 112, 50));
        ad->AddRectFilled(p0, p1, FadeCol(plateBg, entrance * menuFade), plateR);
        ad->AddRect(p0, p1, FadeCol(plateEdge, entrance * menuFade), plateR, 1.0f, 0);
        const float plateCut = Visual::BevelCut(plateR);
        ad->AddLine(ImVec2(p0.x + plateCut, p0.y + 0.5f), ImVec2(p1.x - plateCut, p0.y + 0.5f),
                    FadeCol(C32(255, 255, 255, Visual::BlackMode() ? 16 : 6), entrance * menuFade), 1.0f);
      }

      // 1. DIBUJADO DE ESTADÍSTICAS VIVAS
      const ImU32 iconBase = Visual::Accent(g_visualTheme, 1.0f);
      const ImU32 iconGlowBig = Visual::Accent(g_visualTheme, 0.12f * g_visualTheme.glow);
      const ImU32 iconGlowSm = Visual::Accent(g_visualTheme, 0.19f * g_visualTheme.glow);
      const ImU32 labelCol = Visual::Pick(C32(255, 255, 255, 215), C32(88, 96, 108, 240));
      const ImU32 valCol = Visual::Pick(C32(255, 255, 255, 255), C32(24, 28, 34, 255));
      const float midY = p0.y + barH * 0.5f;
      float sx = p0.x + (barW - totalContentW) * 0.5f;

      for (int i = 0; i < 5; i++) {
        if (g_iconFont) {
          const ImVec2 gc(sx + glyphPx * 0.5f, midY);
          const float rot = ICON_ROT_MARK;
          DrawFontIcon(ad, g_iconFont, items[i].fa, gc, glyphPx + 8.0f, iconGlowBig, rot);
          DrawFontIcon(ad, g_iconFont, items[i].fa, gc, glyphPx + 4.0f, iconGlowSm, rot);
          DrawFontIcon(ad, g_iconFont, items[i].fa, ImVec2(gc.x, gc.y + 1.0f), glyphPx,
                       C32(0, 0, 0, 65), rot);
          DrawFontIcon(ad, g_iconFont, items[i].fa, gc, glyphPx, iconBase, rot);
        }
        const float lx = sx + glyphPx + 9.0f;
        if (g_boldFont) {
          ad->AddText(g_boldFont, labelPx, ImVec2(lx, midY - labelDim[i].y * 0.5f - 0.5f),
                      labelCol, labelBuf[i]);
        }
        const float vx = lx + labelDim[i].x + 6.0f;
        if (g_boldFont) {
          ad->AddText(g_boldFont, valuePx, ImVec2(vx, midY - valueDim[i].y * 0.5f),
                      valCol, items[i].value);
        }
        sx += itemW[i] + itemGap;
      }

      // 2. INTEGRACIÓN CON DYNAMIC ISLAND: MÚSICA AL LADO DERECHO
      if (musicAnimE > 0.001f) {
        float mx = sx - itemGap + musicDivGap * 0.5f;
        // Divisor vertical sutil
        const ImU32 divCol = Visual::BlackMode() ? C32(255, 255, 255, 24) : Visual::Pick(C32(255, 255, 255, 20), C32(90, 98, 112, 45));
        ad->AddLine(ImVec2(mx, p0.y + 11.0f), ImVec2(mx, p1.y - 11.0f),
                    FadeCol(divCol, entrance * menuFade * musicAnimE), 1.0f);
        mx += 14.0f;

        // Portada o icono nota
        const ImVec2 c0(mx, midY - covSize * 0.5f);
        const ImVec2 c1(c0.x + covSize, c0.y + covSize);
        bool drewCover = false;
        const Render::MusicPlayer::CoverDisplay cdsp = Render::MusicPlayer::GetCoverDisplay();
        if (cdsp.tex != 0 || cdsp.oldTex != 0) {
          unsigned int tex = (cdsp.fadeT < 1.0f && cdsp.oldTex != 0) ? cdsp.oldTex : cdsp.tex;
          if (tex != 0) {
            ad->AddImageRounded((ImTextureID)(intptr_t)tex, c0, c1, ImVec2(0, 0), ImVec2(1, 1),
                                FadeCol(IM_COL32(255, 255, 255, 255), entrance * menuFade * musicAnimE), 4.5f,
                                ImDrawFlags_RoundCornersAll);
            ad->AddRect(c0, c1, FadeCol(C32(255, 255, 255, 45), entrance * menuFade * musicAnimE), 4.5f, 0, 1.0f);
            drewCover = true;
          }
        }
        if (!drewCover && g_iconFont) {
          const ImU32 noteCol = Visual::Accent(g_visualTheme, musicAnimE);
          DrawFontIcon(ad, g_iconFont, (ImWchar)0xf001, ImVec2(c0.x + covSize * 0.5f, midY), 13.0f, noteCol, 0.0f);
        }
        mx += covSize + 8.0f;

        // Título de la pista
        const ImU32 songCol = Visual::Pick(C32(255, 255, 255, (int)((musicPlaying ? 245 : 180) * musicAnimE)),
                                           C32(24, 28, 34, (int)((musicPlaying ? 245 : 180) * musicAnimE)));
        if (g_boldFont) {
          ad->AddText(g_boldFont, 12.5f, ImVec2(mx, midY - songDim.y * 0.5f),
                      songCol, elidedTitle.c_str());
        }
        mx += songDim.x + 10.0f;

        // Barras de ecualizador animadas (firma de Dynamic Island)
        const float barW_eq = 2.2f;
        const float gap_eq = 1.8f;
        const float maxH_eq = 12.0f;
        const float curT = (float)ImGui::GetTime();
        static const float kPhase[4] = { 0.0f, 1.7f, 0.9f, 2.4f };
        static const float kStill[4] = { 0.40f, 0.70f, 0.50f, 0.85f };
        const ImU32 eqCol = Visual::Accent(g_visualTheme, musicAnimE);
        for (int b = 0; b < 4; ++b) {
          float frac = kStill[b];
          if (musicPlaying) frac = 0.28f + 0.72f * (0.5f + 0.5f * sinf(curT * 5.2f + kPhase[b]));
          const float bh = maxH_eq * frac;
          const float bx = mx + (float)b * (barW_eq + gap_eq);
          ad->AddRectFilled(ImVec2(bx, midY + maxH_eq * 0.5f - bh),
                            ImVec2(bx + barW_eq, midY + maxH_eq * 0.5f),
                            eqCol, barW_eq * 0.5f);
        }
      }

      // Fundido de toda la placa
      FadeVertsFrom(ad, vertexStart, announceFade);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
  }

  // -------------------------------------------------------------------------
  // Con el GESTOR DE MODULOS abierto el NAVBAR no existe: sus funciones viven
  // dentro del gestor (buscar, keybinds, configs, theme, ajustes, HUD, mover
  // HUD, teclado y salir), asi que se ocultan la barra, el boton del teclado
  // —el de los atajos y el tiempo de accionado— y sus submenus. Los flags de
  // los submenus se limpian aqui para que no quede nada vivo al cerrar.
  // -------------------------------------------------------------------------
  const bool mmSoloChrome = (s.moduleManager && g_showModuleManager);
  if (mmSoloChrome) {
    g_kbSubmenuOpen = false;
    g_clickSubmenuOpen = false;
    g_diSubmenuOpen = false;
    g_musicSubmenuOpen = false;
  }

  // -------------------------------------------------------------------------
  // 3. TASKBAR / DOCK (.taskbar de preview.html) — 7 acciones con glow
  // -------------------------------------------------------------------------
  if (!mmSoloChrome) {
    // 4 ventanas + separador + Configuracion, HUD y Descargar (los ghost
    // clients centralizan acciones rapidas en el dock sin abrir ventanas).
    // Replica exacta de cloudclient_navbar_v8_standalone.html con 8 acciones de Cloud Client:
    // shell 58px r11 pad 5, botones 45px r7 gap 7, tooltip 26px r5, help 10px bold.
    // (El v8 usa 11 botones RP en 590px; aqui el ancho se recalcula para 11:
    //  CLICKGUI + BUSCAR + KEYBINDS + CONFIGS + THEME + AJUSTES + DYNAMIC
    //  ISLAND + CLOUD MUSIC + HUD + MOVER HUD + SALIR.)
    const int dockCount = 12;
    float btnSz0 = 45.0f;
    float dockGap0 = 7.0f;
    float dockPad0 = 5.0f;
    float dockW = dockPad0 * 2.0f + (float)dockCount * btnSz0 + (float)(dockCount - 1) * dockGap0;
    float dockH = 58.0f;
    // Pixel-snap: la pill vive en pixeles enteros para que los bordes de 1px
    // no caigan a medio pixel y se vean borrosos/dentados.
    ImVec2 dockPos(floorf((disp.x - dockW) * 0.5f), floorf(disp.y - 104.0f + (1.0f - entrance) * 36.0f));

    ImGui::SetNextWindowPos(dockPos);
    ImGui::SetNextWindowSize(ImVec2(dockW, dockH + 30.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 11.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));

    ImGuiWindowFlags dFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoBackground;

    if (ImGui::Begin("##dock_window", nullptr, dFlags)) {
      ImDrawList* dd = ImGui::GetWindowDrawList();
      const int vertexStart = dd->VtxBuffer.Size;   // marca para el fundido
      // La lista de fondo no sufre el clipping del rect del dock: la sombra y
      // los tooltips sobresalen sin cortarse.
      ImDrawList* bgd = ImGui::GetBackgroundDrawList();
      ImVec2 dp0 = ImGui::GetWindowPos();
      ImVec2 dp1(dp0.x + dockW, dp0.y + dockH);

      // .nav-shell del v8: rgba(8,8,8,.74) + borde blanco .07 + sombra
      // 0 7px 15px black .62 + inset sup .025 + blur 8px del gameplay.
      dp1 = ImVec2(dp0.x + dockW, dp0.y + dockH);
      Visual::OuterGlow(bgd, dp0, dp1, 11.0f, FadeCol(C32(0, 0, 0, 158), entrance * menuFade), 1.0f, 10.0f);
      if (void* btex = BackdropTexId()) {
        if (BackdropSize().x > 8.0f) {
          float u0 = (std::max)(0.0f, (std::min)(1.0f, dp0.x / disp.x));
          float u1 = (std::max)(0.0f, (std::min)(1.0f, dp1.x / disp.x));
          float vTop = (std::max)(0.0f, (std::min)(1.0f, 1.0f - dp0.y / disp.y));
          float vBot = (std::max)(0.0f, (std::min)(1.0f, 1.0f - dp1.y / disp.y));
          dd->AddImageRounded((ImTextureID)btex, dp0, dp1, ImVec2(u0, vTop), ImVec2(u1, vBot),
                             FadeCol(IM_COL32(255, 255, 255, 170), entrance * menuFade), 11.0f,
                             ImDrawFlags_RoundCornersAll);
        }
      }
      dd->AddRectFilled(dp0, dp1, FadeCol(C32(8, 8, 8, 189), entrance * menuFade), 11.0f);
      dd->AddRect(dp0, dp1, FadeCol(C32(255, 255, 255, 18), entrance * menuFade), 11.0f, 1.0f, 0);
      {
        const float bc = Visual::BevelCut(11.0f);
        dd->AddLine(ImVec2(dp0.x + bc, dp0.y + 0.5f), ImVec2(dp1.x - bc, dp0.y + 0.5f),
                    FadeCol(C32(255, 255, 255, 6), entrance * menuFade), 1.0f);
      }

      enum DockAction { DockClickGui, DockWin, DockSearch, DockSettings, DockToggleHud, DockUnload, DockConfigs, DockThemeStudio, DockKeybinds, DockHudMove, DockDynamicIsland, DockCloudMusic, DockCloudRewind };
      struct DockItem {
        const char* tip;   // data-label del v8 (tooltip, mayusculas)
        WindowState* pWin;
        DockAction action;
        void (*drawIcon)(ImDrawList*, ImVec2, float, ImU32); // fallback si no hay fuente FA
        const char* help;  // data-help del v8 (linea inferior)
        ImWchar faIcon;    // glifo Font Awesome Solid (IconsFontAwesome6)
      };
      DockItem items[dockCount] = {
        { "CLICKGUI", &g_winClickGUI, DockClickGui,   DrawIconGrid,         T("RSHIFT | CLICK EN CLICKGUI PARA ABRIR MENÚ"),  (ImWchar)0xf5fd },
        { T("BUSCAR"),   nullptr,        DockSearch,      DrawIconSearch,       T("CTRL+F | BUSCAR MODULOS"),                     (ImWchar)0xf002 },
        { "KEYBINDS", nullptr,        DockKeybinds,    DrawIconKey,          T("RSHIFT | CLICK EN KEYBINDS PARA ABRIR MENÚ"),  (ImWchar)0xf084 },
        { "CONFIGS",  nullptr,        DockConfigs,     DrawIconCloud,        T("RSHIFT | CLICK EN CONFIGS PARA ABRIR MENÚ"),  (ImWchar)0xf0c2 },
        { "THEME",    &g_winTheme,    DockThemeStudio, DrawIconThemeStudio,  T("RSHIFT | CLICK EN THEME PARA ABRIR MENÚ"),     (ImWchar)0xf53f },
        { T("AJUSTES"),  nullptr,        DockSettings,    DrawIconSettings,     T("RSHIFT | CLICK EN AJUSTES PARA ABRIR MENÚ"),  (ImWchar)0xf013 },
        { "DYNAMIC ISLAND", nullptr,  DockDynamicIsland, DrawIconLucideOrbit, T("RSHIFT | CLICK EN DYNAMIC ISLAND PARA SELECCIONAR MODO"), 0 },
        { "CLOUD MUSIC", nullptr,    DockCloudMusic,  DrawIconHeadphones,   T("RSHIFT | CLICK EN CLOUD MUSIC PARA REPRODUCTOR Y AJUSTES"), FaCodepoint(ICON_FA_HEADPHONES) },
        { "CLOUD REWIND", nullptr,      DockCloudRewind, DrawIconRewind,       T("EN MANTENIMIENTO · no disponible por ahora"), (ImWchar)0xf03d },
        { "HUD",      nullptr,        DockToggleHud,   DrawIconEye,          T("RSHIFT | CLICK EN HUD PARA MOSTRAR / OCULTAR"), (ImWchar)0xf06e },
        { T("MOVER HUD"), nullptr,       DockHudMove,     DrawIconGrid,         T("RSHIFT | CLICK EN MOVER HUD PARA ARRASTRAR EL HUD"), FaCodepoint(ICON_FA_UP_DOWN_LEFT_RIGHT) },
        { "SALIR",    nullptr,        DockUnload,      DrawIconPower,        T("RSHIFT | CLICK EN SALIR PARA DESCARGAR"),      (ImWchar)0xf011 },
      };

      // Texto de ayuda por defecto (sin hover). NO se toma de items[0]: eso ataba
      // el dock a que la primera entrada fuera una concreta (al mover o quitar una
      // fila, la ayuda cambiaba sola).
      const char* kDockHelp = T("RSHIFT ABRE ESTE MENU | CLICK EN UN BOTON PARA SU ACCION");

      float btnSz = 45.0f;
      float dockGap = 7.0f;
      float startX = floorf(dp0.x + 5.0f);
      float startY = floorf(dp0.y + 5.0f + (48.0f - 45.0f) * 0.5f);
      static float s_dockHover[dockCount] = {};
      int dockHoverIdx = -1;

      // Estado conjunto del HUD para el boton ojo.
      const bool anyHud = s.hudWatermark || s.hudArrayList || s.hudKeystrokes || s.hudInfo;
      const float dtDock = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;

      for (int i = 0; i < dockCount; i++) {
        float bx = startX + (float)i * (btnSz + dockGap);

        ImVec2 bMin(bx, startY);
        ImVec2 bMax(bx + btnSz, startY + btnSz);

        bool active = items[i].pWin ? items[i].pWin->open : false;
        bool minimized = items[i].pWin ? items[i].pWin->minimized : false;
        // El dock sigue usable con la barra de busqueda abierta (la barra vive
        // ENCIMA del dock, nunca lo tapa): solo los modales lo bloquean.
        bool hovered = ImGui::IsMouseHoveringRect(bMin, bMax) && !g_showConfigManager && !g_showKeybindsModal && !g_showSettingsModal && !g_showRewindModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen() && !Render::DynamicIsland::IsConfigOpen();

        // El boton ClickGUI marca activo si vive alguna de las 6 listas (o el gestor).
        // POR ACCION, no por posicion: meter PERFIL delante desplazo los indices y
        // este `i == 0` acababa apuntando al boton equivocado.
        if (items[i].action == DockClickGui) {
          active = s.moduleManager
                       ? g_showModuleManager
                       : (g_winClickGUI.open || g_winMovement.open || g_winPlayer.open ||
                          g_winRender.open || g_winWorld.open || g_winMisc.open);
        }
        // Buscar refleja si Spotlight está abierto
        if (items[i].action == DockSearch) active = s.moduleManager ? (g_showModuleManager && s_mmWantFocus) : g_showSpotlight;
        // El boton ojo refleja si hay algun overlay del HUD visible.
        if (items[i].action == DockToggleHud) active = anyHud;
        // El Config Manager marca su boton como activo mientras el modal vive.
        if (items[i].action == DockConfigs) active = g_showConfigManager;
        // Keybinds marca su boton como activo mientras vive su modal (los binds
        // NO los absorbe el gestor: siguen en el modal clasico).
        if (items[i].action == DockKeybinds) active = g_showKeybindsModal;
        // Cloud Rewind: activo con el modal abierto o grabando (punto REC).
        if (items[i].action == DockCloudRewind) active = g_showRewindModal || Rewind::IsRecording();
        if (items[i].action == DockDynamicIsland) {
          g_diDockPos = bMin;
          g_diDockSize = ImVec2(btnSz, btnSz);
          active = (s.notificationMode == 1) || g_diSubmenuOpen || Render::DynamicIsland::IsConfigOpen();
        }
        if (items[i].action == DockCloudMusic) {
          g_musicDockPos = bMin;
          g_musicDockSize = ImVec2(btnSz, btnSz);
          const bool trackLive = Render::MusicPlayer::IsLive(s);
          active = trackLive || g_musicSubmenuOpen || Render::MusicPlayer::IsModalOpen() ||
                   Render::MusicPlayer::IsSheetOpen();
        }

        // Hover con easing por boton: lift + glow, estilo dock de macOS.
        // MOVER HUD (y el modo mover de CLOUD MUSIC) quedan con el hover
        // ACTIVADO mientras su modo vive.
        const bool pinned = (items[i].action == DockHudMove && s.hudMovable) ||
                            (items[i].action == DockCloudMusic && s.musicMovable);
        {
          const float want = (hovered || pinned) ? 1.0f : 0.0f;
          const float sp = (want > s_dockHover[i]) ? dtDock * 12.0f : dtDock * 8.0f;
          s_dockHover[i] += (std::max)(-sp, (std::min)(sp, want - s_dockHover[i]));
        }
        const float he = Smooth01(s_dockHover[i]);
        if (hovered) {
          char dockHid[24];
          snprintf(dockHid, sizeof(dockHid), "dock%d", i);
          Sound::Hover(dockHid);
        }

        if (hovered && ImGui::IsMouseClicked(0)) {
          switch (items[i].action) {
          case DockSearch:
            if (s.moduleManager) {
              // GESTOR CENTRAL: BUSCAR abre el gestor con el foco en su campo.
              ModuleManagerToggle(-1, true);
              Sound::Play(g_showModuleManager ? Sound::Kind::Open : Sound::Kind::Close);
              break;
            }
            if (g_showSpotlight) {
              g_showSpotlight = false;
              Sound::Play(Sound::Kind::Close);
            } else {
              // Igual que Ctrl+F: los submenus del dock ocupan la franja del
              // buscador, asi que se cierran al abrirlo. La fila de filtros
              // arranca plegada y sin filtrar (estado natural del buscador).
              g_clickSubmenuOpen = false;
              g_kbSubmenuOpen = false;
              g_diSubmenuOpen = false;
              s_spFiltersOpen = false;
              s_spCat = 0;
              s_spState = 0;
              g_showSpotlight = true;
              s_spotlightFocusInput = true;
              s_spotlightSelectedIndex = 0;
              Sound::Play(Sound::Kind::Open);
            }
            break;
          case DockSettings:
            // Ajustes en solitario: igual que Keybinds y Config Manager, al
            // abrirse se cierran todas las listas y solo queda este modal; al
            // cerrarse se restauran las ventanas que hubiera antes.
            if (g_showSettingsModal) {
              g_showSettingsModal = false;
              RestoreSavedOpenState();
              Sound::Play(Sound::Kind::Close);
            } else {
              SaveOpenStateAndCloseAll();
              g_showSettingsModal = true;
              Sound::Play(Sound::Kind::Open);
            }
            break;
          case DockToggleHud: {
            const bool turnOn = !anyHud;
            s.hudWatermark = s.hudArrayList = s.hudKeystrokes = s.hudInfo = turnOn;
            Sound::Play(Sound::Kind::Toggle);
            HUD::Notify(turnOn ? T("HUD activado") : T("HUD oculto"),
                        turnOn ? T("watermark · arraylist · keystrokes · info")
                               : T("overlay limpio en pantalla"), 2.0f);
            break;
          }
          case DockHudMove: {
            // Modo arrastrar HUD: con el menu abierto, las placas (watermark,
            // info, keystrokes y arraylist) se pueden mover con el raton y la
            // posicion queda guardada en la config.
            s.hudMovable = !s.hudMovable;
            Sound::Play(Sound::Kind::Toggle);
            HUD::Notify(s.hudMovable ? T("Modo mover HUD") : "HUD fijado",
                        s.hudMovable ? T("arrastra las placas con el ratón")
                                     : T("las placas vuelven a su sitio"), 2.0f);
            break;
          }
          case DockUnload:
            // Descarga limpia (self-destruct): guarda config, quita hooks y
            // libera la DLL sin cerrar el juego.
            Sound::Play(Sound::Kind::Warn);
            HUD::Notify("Cloud Client", T("Descargando cliente... hasta pronto."), 3.0f);
            s.selfDestruct = true;
            break;
          case DockKeybinds:
            // KEYBINDS tiene su propio modal SIEMPRE (tambien con el gestor
            // central activo): los binds no viven en el gestor de modulos.
            if (g_showKeybindsModal) {
              g_showKeybindsModal = false;
              RestoreSavedOpenState();
              Sound::Play(Sound::Kind::Close);
            } else {
              SaveOpenStateAndCloseAll();
              g_showKeybindsModal = true;
              s_keybindsOpenT = 0.0f;
              Sound::Play(Sound::Kind::Open);
            }
            break;
          case DockCloudRewind:
            // CLOUD REWIND: EN MANTENIMIENTO. La opcion se ve en el dock pero no
            // se puede abrir ni utilizar (captura, clips y screenshots apagados).
            if (Rewind::IsInMaintenance()) {
              Sound::Play(Sound::Kind::Warn);
              HUD::Notify("Cloud Rewind", T("en mantenimiento · no disponible por ahora"),
                          3.0f, HUD::ToastKind::Warning);
              break;
            }
            // CLOUD REWIND: modal propio (grabacion, clips, screenshots).
            if (g_showRewindModal) {
              g_showRewindModal = false;
              RewindClosePlayer();
              RestoreSavedOpenState();
              Sound::Play(Sound::Kind::Close);
            } else {
              SaveOpenStateAndCloseAll();
              g_showRewindModal = true;
              s_rewindOpenT = 0.0f;
              Sound::Play(Sound::Kind::Open);
            }
            break;
          case DockConfigs:
            // Entrar al gestor: se cierran TODAS las listas/ventanas y queda
            // un unico modal de configs en pantalla (estilo Prestige).
            if (g_showConfigManager) {
              g_showConfigManager = false;
              RestoreSavedOpenState();
              Sound::Play(Sound::Kind::Close);
            } else {
              SaveOpenStateAndCloseAll();
              g_showConfigManager = true;
              s_cfgOpenT = 0.0f;
              Sound::Play(Sound::Kind::Open);
            }
            break;
          case DockThemeStudio:
            // Theme Studio: ahora es un MODAL (mesa de trabajo a pantalla
            // completa). Al abrirlo se cierran todas las listas/ventanas y queda
            // solo el; se cierra con ESC, clic fuera o el boton T("Cerrar") del pie.
            {
              if (g_winTheme.open) {
                g_winTheme.open = false;
                RestoreSavedOpenState();
                Sound::Play(Sound::Kind::Close);
              } else {
                SaveOpenStateAndCloseAll();
                g_winTheme.open = true;
                g_winTheme.minimized = false;
                Sound::Play(Sound::Kind::Open);
              }
            }
            break;

          case DockClickGui:
            // Boton CLICKGUI (identificado por ACCION: antes se usaba `i == 0`,
            // que se rompio al poner PERFIL como primera entrada del navbar —
            // pulsarlo activaba la lista Combate en vez de esta barra).
            //  · con el GESTOR activo: abre/cierra el modal (las 6 listas estan
            //    deshabilitadas, el gestor las sustituye);
            //  · sin el: despliega la barra horizontal de 6 categorias.
            if (s.moduleManager) {
              if (g_showModuleManager) {
                ModuleManagerClose();
                Sound::Play(Sound::Kind::Close);
              } else {
                ModuleManagerOpen(0, false);
                Sound::Play(Sound::Kind::Open);
              }
            } else {
              g_kbSubmenuOpen = false;
              g_diSubmenuOpen = false;
              g_musicSubmenuOpen = false;
              g_clickSubmenuOpen = !g_clickSubmenuOpen;
              Sound::Play(g_clickSubmenuOpen ? Sound::Kind::Open : Sound::Kind::Close);
            }
            break;

          case DockDynamicIsland:
            g_clickSubmenuOpen = false;
            g_kbSubmenuOpen = false;
            g_musicSubmenuOpen = false;
            g_diSubmenuOpen = !g_diSubmenuOpen;
            Sound::Play(g_diSubmenuOpen ? Sound::Kind::Open : Sound::Kind::Close);
            break;

          case DockCloudMusic:
            // Despliega el submenu de 2 opciones (Music Player / Visual
            // Settings) sobre el dock, cerrando los demas submenus.
            g_clickSubmenuOpen = false;
            g_kbSubmenuOpen = false;
            g_diSubmenuOpen = false;
            g_musicSubmenuOpen = !g_musicSubmenuOpen;
            Sound::Play(g_musicSubmenuOpen ? Sound::Kind::Open : Sound::Kind::Close);
            break;

          case DockWin:
          default:
            if (items[i].pWin) {
              if (items[i].pWin->minimized) {
                items[i].pWin->minimized = false;
                items[i].pWin->open = true;
                BringWindowToFront(*items[i].pWin);
                Sound::Play(Sound::Kind::Open);
              } else {
                items[i].pWin->open = !items[i].pWin->open;
                if (items[i].pWin->open) {
                  BringWindowToFront(*items[i].pWin);
                  Sound::Play(Sound::Kind::Open);
                } else {
                  Sound::Play(Sound::Kind::Close);
                }
              }
            }
            break;
          }
        }

        // .nav-item del v8: gradiente vertical #f30910 -> #e3040b (mid
        // #eb060d al 58%), borde negro .55, sombra 0 2px 4px black .48,
        // inset sup blanco .06. Hover: brightness 1.035 + lift -1px.
        // Active: neutro (igual que reposo). Press: scale .985.
        const bool pressed = ImGui::IsMouseDown(0) && hovered;
        const float liftY = -1.0f * he;
        const float pressPad = pressed ? (btnSz * (1.0f - 0.985f)) * 0.5f : 0.0f;
        ImVec2 q0(bMin.x + pressPad, bMin.y + pressPad + liftY);
        ImVec2 q1(bMax.x - pressPad, bMax.y - pressPad + liftY);
        if (hovered) dockHoverIdx = i;
        // .nav-item del v8 con hover rojo luminoso (ver DrawRedNavItem).
        DrawRedNavItem(dd, q0, q1, he, entrance * menuFade);

        // Glifo Font Awesome 25px (23px el 2o, como el v8): blanco en
        // reposo, rojo oscuro en hover + drop-shadow + GIRO 14->0 a la
        // derecha + scale 1.045 + halo. Sin fuente FA se usa el dibujo manual.
        {
          const float baseSz = (i == 1) ? 23.0f : 25.0f;
          const float isz = baseSz * (1.0f + 0.045f * he);
          const float rot = ICON_ROT_NAV * (1.0f - he);
          ImVec2 iconC(bx + btnSz * 0.5f, startY + btnSz * 0.5f + liftY);
          if (g_iconFont && items[i].faIcon != 0) {
            if (he > 0.01f) {
              DrawFontIcon(dd, g_iconFont, items[i].faIcon, iconC, isz + 7.0f,
                           FadeCol(C32(255, 255, 255, (int)(24 * he)), entrance * menuFade), rot);
              DrawFontIcon(dd, g_iconFont, items[i].faIcon, iconC, isz + 3.5f,
                           FadeCol(C32(255, 255, 255, (int)(38 * he)), entrance * menuFade), rot);
            }
            DrawFontIcon(dd, g_iconFont, items[i].faIcon, ImVec2(iconC.x, iconC.y + 1.0f), isz,
                         FadeCol(C32(0, 0, 0, 46), entrance * menuFade), rot);
            DrawFontIcon(dd, g_iconFont, items[i].faIcon, iconC, isz,
                         HoverIconCol(he, entrance * menuFade), rot);
          } else if (items[i].action == DockDynamicIsland) {
            if (he > 0.01f) {
              DrawIconLucideOrbitRot(dd, iconC, isz,
                                     FadeCol(C32(255, 255, 255, (int)(24 * he)), entrance * menuFade), rot, 3.0f);
              DrawIconLucideOrbitRot(dd, iconC, isz,
                                     FadeCol(C32(255, 255, 255, (int)(38 * he)), entrance * menuFade), rot, 1.5f);
            }
            DrawIconLucideOrbitRot(dd, ImVec2(iconC.x, iconC.y + 1.0f), isz,
                                   FadeCol(C32(0, 0, 0, 46), entrance * menuFade), rot);
            DrawIconLucideOrbitRot(dd, iconC, isz,
                                   HoverIconCol(he, entrance * menuFade), rot);
          } else if (items[i].drawIcon) {
            if (he > 0.01f) {
              items[i].drawIcon(dd, iconC, isz + 5.0f,
                                FadeCol(C32(255, 255, 255, (int)(30 * he)), entrance * menuFade));
            }
            items[i].drawIcon(dd, ImVec2(iconC.x, iconC.y + 1.0f), isz,
                              FadeCol(C32(0, 0, 0, 46), entrance * menuFade));
            items[i].drawIcon(dd, iconC, isz, HoverIconCol(he, entrance * menuFade));
          }
        }

        // Cloud Rewind en MANTENIMIENTO: el boton se muestra atenuado (no se
        // puede abrir ni utilizar; el clic solo avisa).
        if (items[i].action == DockCloudRewind && Rewind::IsInMaintenance()) {
          dd->AddRectFilled(q0, q1, FadeCol(C32(6, 7, 9, 158), entrance * menuFade), 9.0f);
        }

        // .nav-tooltip del v8 sobre el boton. Se puede apagar en Theme Studio >
        // Accesibilidad (T("Descripciones emergentes")). Con la barra de busqueda
        // abierta se oculta: la barra vive justo encima del dock y el tooltip
        // quedaria tapado por ella.
        if (hovered && s.uiTooltips && !g_showSpotlight) {
          DrawV8Tooltip(bgd, bx + btnSz * 0.5f, dp0.y, items[i].tip, he, entrance * menuFade);
        }
        (void)minimized;
      }

      // .help del v8: margin-top 9px, blanco .52, 10px bold, fade 100ms al cambiar.
      {
        const char* wantHelp = s.uiTooltips
            ? ((dockHoverIdx >= 0) ? items[dockHoverIdx].help : kDockHelp) : "";
        static std::string s_dockHelpCur;
        static float s_dockHelpA = 1.0f;
        if (s_dockHelpCur != wantHelp) {
          s_dockHelpCur = wantHelp;
          s_dockHelpA = 0.0f;
        }
        {
          const float dtH = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
          s_dockHelpA = (std::min)(1.0f, s_dockHelpA + dtH * 10.0f);
        }
        if (g_boldFont) ImGui::PushFont(g_boldFont);
        ImVec2 hSz = ImGui::CalcTextSize(s_dockHelpCur.c_str());
        const float hx = dp0.x + (dockW - hSz.x) * 0.5f;
        const float hy = dp1.y + 9.0f + (1.0f - Smooth01(s_dockHelpA)) * 2.0f;
        dd->AddText(ImVec2(hx + 1.0f, hy + 1.0f),
                    FadeCol(C32(0, 0, 0, (int)(217 * Smooth01(s_dockHelpA))), entrance * menuFade),
                    s_dockHelpCur.c_str());
        dd->AddText(ImVec2(hx, hy),
                    FadeCol(C32(255, 255, 255, (int)(133 * Smooth01(s_dockHelpA))), entrance * menuFade),
                    s_dockHelpCur.c_str());
        if (g_boldFont) ImGui::PopFont();
      }

      // La pill (fondo, botones, tooltip y help) entra y sale con el
      // mismo fundido que el resto de superficies del menu.
      FadeVertsFrom(dd, vertexStart, entrance * menuFade);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
  }

  // -------------------------------------------------------------------------
  // 3b. BOTON TECLADO (.keyboard del v8): nav-item rojo 46px r7 con
  // fa-keyboard 22px dentro de una mini-shell con el contorno del navbar,
  // a 73px tras la pill (gap del v8) y al mismo nivel exacto (misma altura
  // 58 y mismo top). Da acceso a los ATAJOS (RSHIFT/INSERT) y al TIEMPO de
  // accionado; con el gestor de modulos abierto no se dibuja (esos ajustes
  // viven en su pagina Teclado).
  // -------------------------------------------------------------------------
  if (!mmSoloChrome) {
    const float kbSz = 46.0f;
    const float kbShellW = kbSz + 10.0f; // mini-shell con pad 5 como el dock
    const float kbShellH = 58.0f;
    const float dockShellW = 5.0f * 2.0f + 12.0f * 45.0f + 11.0f * 7.0f; // ancho pill dock (12 botones)
    const float shellY = disp.y - 104.0f + (1.0f - entrance) * 36.0f;
    const float shellX = (disp.x - dockShellW) * 0.5f;
    float kx = floorf(shellX + dockShellW + 73.0f); // gap v8
    if (kx + kbShellW > disp.x - 8.0f) kx = floorf(disp.x - 8.0f - kbShellW);
    float ky = floorf(shellY);

    ImGui::SetNextWindowPos(ImVec2(kx, ky));
    ImGui::SetNextWindowSize(ImVec2(kbShellW, kbShellH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 7.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));

    ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                              ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                              ImGuiWindowFlags_NoBackground;

    if (ImGui::Begin("##keyboard_btn", nullptr, kFlags)) {
      ImDrawList* kd = ImGui::GetWindowDrawList();
      const int kbStart = kd->VtxBuffer.Size;
      ImDrawList* bgd = ImGui::GetBackgroundDrawList();
      ImVec2 kp0 = ImGui::GetWindowPos();
      ImVec2 kp1(kp0.x + kbShellW, kp0.y + kbShellH);

      // Mini-shell con el contorno del navbar: blur + 8,8,8,.74 + borde + inset.
      Visual::OuterGlow(bgd, kp0, kp1, 11.0f, FadeCol(C32(0, 0, 0, 158), entrance * menuFade), 1.0f, 10.0f);
      if (void* btex = BackdropTexId()) {
        if (BackdropSize().x > 8.0f) {
          float u0 = (std::max)(0.0f, (std::min)(1.0f, kp0.x / disp.x));
          float u1 = (std::max)(0.0f, (std::min)(1.0f, kp1.x / disp.x));
          float vTop = (std::max)(0.0f, (std::min)(1.0f, 1.0f - kp0.y / disp.y));
          float vBot = (std::max)(0.0f, (std::min)(1.0f, 1.0f - kp1.y / disp.y));
          kd->AddImageRounded((ImTextureID)btex, kp0, kp1, ImVec2(u0, vTop), ImVec2(u1, vBot),
                             FadeCol(IM_COL32(255, 255, 255, 170), entrance * menuFade), 11.0f,
                             ImDrawFlags_RoundCornersAll);
        }
      }
      kd->AddRectFilled(kp0, kp1, FadeCol(C32(8, 8, 8, 189), entrance * menuFade), 11.0f);
      kd->AddRect(kp0, kp1, FadeCol(C32(255, 255, 255, 18), entrance * menuFade), 11.0f, 1.0f, 0);
      {
        const float kbc0 = Visual::BevelCut(11.0f);
        kd->AddLine(ImVec2(kp0.x + kbc0, kp0.y + 0.5f), ImVec2(kp1.x - kbc0, kp0.y + 0.5f),
                    FadeCol(C32(255, 255, 255, 6), entrance * menuFade), 1.0f);
      }

      // Boton rojo 46px centrado en la mini-shell (pad 5 + 1px optico).
      ImVec2 bs0(kp0.x + 5.0f, kp0.y + 6.0f);
      ImVec2 bs1(bs0.x + kbSz, bs0.y + kbSz);

      bool kbHovered = ImGui::IsMouseHoveringRect(bs0, bs1) &&
                       !g_showConfigManager && !g_showKeybindsModal && !g_showSpotlight && !g_showSettingsModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen();
      static float s_kbHover = 0.0f;
      {
        const float dtKb = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
        const float want = kbHovered ? 1.0f : 0.0f;
        const float sp = (want > s_kbHover) ? dtKb * 12.0f : dtKb * 8.0f;
        s_kbHover += (std::max)(-sp, (std::min)(sp, want - s_kbHover));
      }
      const float khe = Smooth01(s_kbHover);

      const bool kbPressed = ImGui::IsMouseDown(0) && kbHovered;
      const float kPad = kbPressed ? kbSz * (1.0f - 0.985f) * 0.5f : 0.0f;
      const float klift = -1.0f * khe;
      ImVec2 kb0(bs0.x + kPad, bs0.y + kPad + klift);
      ImVec2 kb1(bs1.x - kPad, bs1.y - kPad + klift);

      // .nav-item del v8 con hover rojo luminoso (ver DrawRedNavItem).
      DrawRedNavItem(kd, kb0, kb1, khe, entrance * menuFade);

      // fa-keyboard 22px: blanco en reposo, rojo oscuro en hover.
      {
        const float kisz = 22.0f * (1.0f + 0.045f * khe);
        const float krot = ICON_ROT_NAV * (1.0f - khe);
        ImVec2 kic((kb0.x + kb1.x) * 0.5f, (kb0.y + kb1.y) * 0.5f);
        if (g_iconFont) {
          if (khe > 0.01f) {
            DrawFontIcon(kd, g_iconFont, (ImWchar)0xf11c, kic, kisz + 7.0f,
                         FadeCol(C32(255, 255, 255, (int)(24 * khe)), entrance * menuFade), krot);
            DrawFontIcon(kd, g_iconFont, (ImWchar)0xf11c, kic, kisz + 3.5f,
                         FadeCol(C32(255, 255, 255, (int)(38 * khe)), entrance * menuFade), krot);
          }
          DrawFontIcon(kd, g_iconFont, (ImWchar)0xf11c, ImVec2(kic.x, kic.y + 1.0f), kisz,
                       FadeCol(C32(0, 0, 0, 46), entrance * menuFade), krot);
          DrawFontIcon(kd, g_iconFont, (ImWchar)0xf11c, kic, kisz,
                       HoverIconCol(khe, entrance * menuFade), krot);
        } else {
          DrawIconKeyboard(kd, ImVec2(kic.x, kic.y + 1.0f), kisz,
                           FadeCol(C32(0, 0, 0, 46), entrance * menuFade));
          DrawIconKeyboard(kd, kic, kisz, HoverIconCol(khe, entrance * menuFade));
        }
      }

      if (kbHovered) {
        Sound::Hover("kbd_btn");
      }

      if (kbHovered && ImGui::IsMouseClicked(0)) {
        g_diSubmenuOpen = false;
        g_clickSubmenuOpen = false;
        g_musicSubmenuOpen = false;
        g_kbSubmenuOpen = !g_kbSubmenuOpen;
        Sound::Play(g_kbSubmenuOpen ? Sound::Kind::Open : Sound::Kind::Close);
      }

      if (kbHovered && s.uiTooltips) {
        DrawV8Tooltip(bgd, kp0.x + kbShellW * 0.5f, kp0.y, T("TECLADO"), khe, entrance * menuFade);
      }

      FadeVertsFrom(kd, kbStart, entrance * menuFade);
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
  }

  // -------------------------------------------------------------------------
  // 3c. SUBMENU TECLADO: 4 opciones exclusivas (tecla RSHIFT/INSERT + modo
  // toggle/mantener-3s) en columna sobre la mini-shell, con su contorno.
  // -------------------------------------------------------------------------
  {
    const float subBtn = 46.0f, subGap = 7.0f, subPad = 5.0f;
    const int subCount = 4;
    const float subW = subBtn + subPad * 2.0f;
    const float subH = subPad * 2.0f + (float)subCount * subBtn + (float)(subCount - 1) * subGap;
    const float dockShellW2 = 5.0f * 2.0f + 11.0f * 45.0f + 10.0f * 7.0f;
    const float shellY2 = disp.y - 104.0f + (1.0f - entrance) * 36.0f;
    const float shellX2 = (disp.x - dockShellW2) * 0.5f;
    float subX = floorf(shellX2 + dockShellW2 + 73.0f);
    if (subX + subW > disp.x - 8.0f) subX = floorf(disp.x - 8.0f - subW);
    const float subA = EaseAppear("kbsub", g_kbSubmenuOpen, dt);
    const float subE = Smooth01(subA);
    const float subFade = subE * menuFade;
    float subY = floorf(shellY2 - 9.0f - subH + (1.0f - subE) * 10.0f);

    if (subA > 0.002f) {
      ImGui::SetNextWindowPos(ImVec2(subX, subY));
      ImGui::SetNextWindowSize(ImVec2(subW, subH));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 11.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
      ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));

      ImGuiWindowFlags sFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                ImGuiWindowFlags_NoBackground;

      if (ImGui::Begin("##kb_submenu", nullptr, sFlags)) {
        ImDrawList* sd = ImGui::GetWindowDrawList();
        const int subStart = sd->VtxBuffer.Size;
        ImDrawList* sbgd = ImGui::GetBackgroundDrawList();
        ImVec2 sp0 = ImGui::GetWindowPos();
        ImVec2 sp1(sp0.x + subW, sp0.y + subH);

        // Contorno de shell como el navbar.
        Visual::OuterGlow(sbgd, sp0, sp1, 11.0f, FadeCol(C32(0, 0, 0, 158), subFade), 1.0f, 10.0f);
        if (void* btex = BackdropTexId()) {
          if (BackdropSize().x > 8.0f) {
            float u0 = (std::max)(0.0f, (std::min)(1.0f, sp0.x / disp.x));
            float u1 = (std::max)(0.0f, (std::min)(1.0f, sp1.x / disp.x));
            float vTop = (std::max)(0.0f, (std::min)(1.0f, 1.0f - sp0.y / disp.y));
            float vBot = (std::max)(0.0f, (std::min)(1.0f, 1.0f - sp1.y / disp.y));
            sd->AddImageRounded((ImTextureID)btex, sp0, sp1, ImVec2(u0, vTop), ImVec2(u1, vBot),
                               FadeCol(IM_COL32(255, 255, 255, 170), subFade), 11.0f,
                               ImDrawFlags_RoundCornersAll);
          }
        }
        sd->AddRectFilled(sp0, sp1, FadeCol(C32(8, 8, 8, 189), subFade), 11.0f);
        sd->AddRect(sp0, sp1, FadeCol(C32(255, 255, 255, 18), subFade), 11.0f, 1.0f, 0);
        {
          const float sbc = Visual::BevelCut(11.0f);
          sd->AddLine(ImVec2(sp0.x + sbc, sp0.y + 0.5f), ImVec2(sp1.x - sbc, sp0.y + 0.5f),
                      FadeCol(C32(255, 255, 255, 6), subFade), 1.0f);
        }

        struct KbOpt {
          const char* tip;
          ImWchar fa;
          void (*fb)(ImDrawList*, ImVec2, float, ImU32);
          int kind; // 0=RSHIFT 1=INSERT 2=toggle 3=hold-3s
        };
        KbOpt kbOpts[4] = {
          { T("ABRIR CON RSHIFT"),    (ImWchar)0xf30c, DrawIconKeyboard, 0 },
          { T("ABRIR CON INSERT"),    (ImWchar)0xf120, DrawIconPlus,      1 },
          { T("MODO: UNA PULSACION"), (ImWchar)0xf25a, DrawIconPower,     2 },
          { T("MODO: MANTENER 3S"),   (ImWchar)0xf252, DrawIconSearch,    3 },
        };
        static float s_kbSubHover[4] = {};
        const float dtSub = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;

        for (int i = 0; i < subCount; i++) {
          float bx = sp0.x + subPad;
          float by = sp0.y + subPad + (float)i * (subBtn + subGap);
          ImVec2 bMin(bx, by);
          ImVec2 bMax(bx + subBtn, by + subBtn);

          bool selected = false;
          if (kbOpts[i].kind == 0) selected = (s.menuKey == VK_RSHIFT || s.menuKey == 0);
          else if (kbOpts[i].kind == 1) selected = (s.menuKey == VK_INSERT);
          else if (kbOpts[i].kind == 2) selected = (s.menuOpenMode == 0);
          else selected = (s.menuOpenMode == 1);

          bool hovered = ImGui::IsMouseHoveringRect(bMin, bMax) &&
                         !g_showConfigManager && !g_showKeybindsModal && !g_showSpotlight && !g_showSettingsModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen();
          {
            const float want = hovered ? 1.0f : 0.0f;
            const float sp = (want > s_kbSubHover[i]) ? dtSub * 12.0f : dtSub * 8.0f;
            s_kbSubHover[i] += (std::max)(-sp, (std::min)(sp, want - s_kbSubHover[i]));
          }
          const float he = Smooth01(s_kbSubHover[i]);

          // Sonidos de interaccion (antes la barra no sonaba).
          if (hovered) {
            char hid[16];
            snprintf(hid, sizeof(hid), "kbsub%d", i);
            Sound::Hover(hid);
          }

          if (hovered && ImGui::IsMouseClicked(0)) {
            if (kbOpts[i].kind == 0) {
              s.menuKey = VK_RSHIFT;
              HUD::Notify(T("Tecla de menú"), "RSHIFT", 2.0f);
            } else if (kbOpts[i].kind == 1) {
              s.menuKey = VK_INSERT;
              HUD::Notify(T("Tecla de menú"), "INSERT", 2.0f);
            } else if (kbOpts[i].kind == 2) {
              s.menuOpenMode = 0;
              HUD::Notify(T("Modo de apertura"), T("Una pulsación"), 2.0f);
            } else {
              s.menuOpenMode = 1;
              HUD::Notify(T("Modo de apertura"), T("Mantener 3 segundos"), 2.0f);
            }
            Sound::Play(Sound::Kind::Toggle);
          }

          const bool pressed = ImGui::IsMouseDown(0) && hovered;
          const float pp = pressed ? subBtn * (1.0f - 0.985f) * 0.5f : 0.0f;
          ImVec2 q0(bMin.x + pp, bMin.y + pp - 1.0f * he);
          ImVec2 q1(bMax.x - pp, bMax.y - pp - 1.0f * he);

          // La opcion elegida vive siempre con el look de hover completo
          // (brillo + filo rojo + icono rojo oscuro + halo rojo).
          const float dhe = selected ? 1.0f : he;
          DrawRedNavItem(sd, q0, q1, dhe, subFade);

          ImVec2 iconC((q0.x + q1.x) * 0.5f, (q0.y + q1.y) * 0.5f);
          DrawDockGlyph(sd, kbOpts[i].fa, kbOpts[i].fb, iconC,
                        22.0f * (1.0f + 0.045f * dhe), dhe, dhe, subFade);

          if (hovered && s.uiTooltips) {
            DrawV8Tooltip(sbgd, bx + subBtn * 0.5f, sp0.y, kbOpts[i].tip, he, subFade);
          }
        }

        FadeVertsFrom(sd, subStart, subFade);
      }
      ImGui::End();
      ImGui::PopStyleColor();
      ImGui::PopStyleVar(3);
    }
  }

  // -------------------------------------------------------------------------
  // 3d. SUBMENU CLICKGUI: barra horizontal con las 6 categorias sobre la
  // pill (misma altura 58 y contorno). Cada opcion despliega su lista;
  // ESC cierra la barra pero deja las listas abiertas.
  // -------------------------------------------------------------------------
  {
    const float cBtn = 46.0f, cGap = 7.0f, cPad = 5.0f;
    const int cCount = 7;   // 6 categorias + el toggle de abrir/cerrar TODAS
    const float cW = cPad * 2.0f + (float)cCount * cBtn + (float)(cCount - 1) * cGap;
    const float cH = 58.0f;
    const float cX = floorf(disp.x * 0.5f - cW * 0.5f);
    const float cA = EaseAppear("clicksub", g_clickSubmenuOpen, dt);
    const float cE = Smooth01(cA);
    const float cFade = cE * menuFade;
    const float cY = floorf(disp.y - 104.0f + (1.0f - entrance) * 36.0f - 9.0f - cH + (1.0f - cE) * 10.0f);

    if (cA > 0.002f) {
      ImGui::SetNextWindowPos(ImVec2(cX, cY));
      ImGui::SetNextWindowSize(ImVec2(cW, cH));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 11.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
      ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));

      ImGuiWindowFlags cFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                ImGuiWindowFlags_NoBackground;

      if (ImGui::Begin("##click_submenu", nullptr, cFlags)) {
        ImDrawList* cd = ImGui::GetWindowDrawList();
        const int cStart = cd->VtxBuffer.Size;
        ImDrawList* cbgd = ImGui::GetBackgroundDrawList();
        ImVec2 cp0 = ImGui::GetWindowPos();
        ImVec2 cp1(cp0.x + cW, cp0.y + cH);

        // Contorno de shell como el navbar.
        Visual::OuterGlow(cbgd, cp0, cp1, 11.0f, FadeCol(C32(0, 0, 0, 158), cFade), 1.0f, 10.0f);
        if (void* btex = BackdropTexId()) {
          if (BackdropSize().x > 8.0f) {
            float u0 = (std::max)(0.0f, (std::min)(1.0f, cp0.x / disp.x));
            float u1 = (std::max)(0.0f, (std::min)(1.0f, cp1.x / disp.x));
            float vTop = (std::max)(0.0f, (std::min)(1.0f, 1.0f - cp0.y / disp.y));
            float vBot = (std::max)(0.0f, (std::min)(1.0f, 1.0f - cp1.y / disp.y));
            cd->AddImageRounded((ImTextureID)btex, cp0, cp1, ImVec2(u0, vTop), ImVec2(u1, vBot),
                               FadeCol(IM_COL32(255, 255, 255, 170), cFade), 11.0f,
                               ImDrawFlags_RoundCornersAll);
          }
        }
        cd->AddRectFilled(cp0, cp1, FadeCol(C32(8, 8, 8, 189), cFade), 11.0f);
        cd->AddRect(cp0, cp1, FadeCol(C32(255, 255, 255, 18), cFade), 11.0f, 1.0f, 0);
        {
          const float cbc = Visual::BevelCut(11.0f);
          cd->AddLine(ImVec2(cp0.x + cbc, cp0.y + 0.5f), ImVec2(cp1.x - cbc, cp0.y + 0.5f),
                      FadeCol(C32(255, 255, 255, 6), cFade), 1.0f);
        }

        struct ClickOpt {
          const char* tip;
          ImWchar fa;
          void (*fb)(ImDrawList*, ImVec2, float, ImU32);
          WindowState* win;
        };
        ClickOpt cOpts[7] = {
          { "COMBAT",   (ImWchar)0xf54c, DrawIconGrid,       &g_winClickGUI },
          { "MOVEMENT", (ImWchar)0xf70c, DrawIconSort, &g_winMovement },
          { "PLAYER",   (ImWchar)0xf007, DrawIconPlayer,     &g_winPlayer },
          { "RENDER",   (ImWchar)0xf06e, DrawIconEye,        &g_winRender },
          { "WORLD",    FaCodepoint(ICON_FA_GLOBE), DrawIconGlobe,      &g_winWorld },
          { "MISC",     FaCodepoint(ICON_FA_BOX),   DrawIconPlus,       &g_winMisc },
          // 7.º boton: abre TODAS las listas si alguna esta cerrada/minimizada,
          // o las cierra TODAS si ya estan todas desplegadas. Icono y tooltip
          // vivos segun el estado (expandir f424 / colapsar f422).
          { T("TODAS"),    FaCodepoint(ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER), DrawIconGrid, nullptr },
        };
        static float s_clickHover[7] = {};
        const float dtC = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;

        for (int i = 0; i < cCount; i++) {
          float bx = cp0.x + cPad + (float)i * (cBtn + cGap);
          float by = cp0.y + 6.0f;
          ImVec2 bMin(bx, by);
          ImVec2 bMax(bx + cBtn, by + cBtn);

          WindowState* w = cOpts[i].win;
          // Categoria en mantenimiento (Misc): su boton sigue aqui, pero
          // no abre nada: muestra la advertencia y avisa al pulsarlo.
          const bool maint = CatMaintenance(i);
          // Estado del toggle T("TODAS"): activo (brillo fijo) solo cuando las
          // listas disponibles estan desplegadas y sin minimizar. Las de
          // mantenimiento no cuentan: nunca pueden abrirse.
          bool allOpen = true;
          for (int j = 0; j < cCount - 1; j++) {
            if (CatMaintenance(j)) continue;
            if (!cOpts[j].win->open || cOpts[j].win->minimized) { allOpen = false; break; }
          }
          const bool selected = w ? w->open : allOpen;
          const ImWchar optFa = maint
                                    ? (ImWchar)0xf071   // TRIANGLE_EXCLAMATION
                                    : (w ? cOpts[i].fa
                                         : (allOpen ? FaCodepoint(ICON_FA_DOWN_LEFT_AND_UP_RIGHT_TO_CENTER)
                                                    : FaCodepoint(ICON_FA_UP_RIGHT_AND_DOWN_LEFT_FROM_CENTER)));
          const char* optTip = maint
                                   ? T("EN MANTENIMIENTO")
                                   : (w ? cOpts[i].tip : (allOpen ? T("OCULTAR TODAS") : T("MOSTRAR TODAS")));

          bool hovered = ImGui::IsMouseHoveringRect(bMin, bMax) &&
                         !g_showConfigManager && !g_showKeybindsModal && !g_showSpotlight && !g_showSettingsModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen();
          {
            const float want = hovered ? 1.0f : 0.0f;
            const float sp = (want > s_clickHover[i]) ? dtC * 12.0f : dtC * 8.0f;
            s_clickHover[i] += (std::max)(-sp, (std::min)(sp, want - s_clickHover[i]));
          }
          const float he = Smooth01(s_clickHover[i]);

          // Sonidos de interaccion: hover con antirrepeticion por boton y
          // click de apertura/cierre de la lista.
          if (hovered) {
            char hid[16];
            snprintf(hid, sizeof(hid), "catsub%d", i);
            Sound::Hover(hid);
          }

          if (hovered && ImGui::IsMouseClicked(0)) {
            if (maint) {
              // Aviso claro de por que no se abre (nada de fallar en silencio).
              HUD::Notify(T("Lista en mantenimiento"),
                          std::string(cOpts[i].tip) + " - " + T("no disponible por ahora"),
                          2.4f, HUD::ToastKind::Warning);
              Sound::Play(Sound::Kind::Toggle);
            } else if (!w) {
              // Toggle T("TODAS"): abrir todo (sin minimizar, conservando el orden
              // de ventanas) o cerrar todo de golpe. Las listas en mantenimiento
              // se quedan fuera de las dos operaciones.
              if (!allOpen) {
                for (int j = 0; j < cCount - 1; j++) {
                  if (CatMaintenance(j)) continue;
                  cOpts[j].win->minimized = false;
                  cOpts[j].win->open = true;
                }
              } else {
                for (int j = 0; j < cCount - 1; j++) {
                  if (CatMaintenance(j)) continue;
                  cOpts[j].win->open = false;
                }
              }
              Sound::Play(allOpen ? Sound::Kind::Close : Sound::Kind::Open);
            } else if (w->minimized) {
              w->minimized = false;
              w->open = true;
              BringWindowToFront(*w);
              Sound::Play(Sound::Kind::Open);
            } else {
              w->open = !w->open;
              Sound::Play(w->open ? Sound::Kind::Open : Sound::Kind::Close);
              if (w->open) BringWindowToFront(*w);
            }
          }

          const bool pressed = ImGui::IsMouseDown(0) && hovered;
          const float pp = pressed ? cBtn * (1.0f - 0.985f) * 0.5f : 0.0f;
          ImVec2 q0(bMin.x + pp, bMin.y + pp - 1.0f * he);
          ImVec2 q1(bMax.x - pp, bMax.y - pp - 1.0f * he);

          // La categoria abierta vive con el look de hover fijo.
          const float dhe = selected ? 1.0f : he;
          DrawRedNavItem(cd, q0, q1, dhe, cFade);

          ImVec2 iconC((q0.x + q1.x) * 0.5f, (q0.y + q1.y) * 0.5f);
          DrawDockGlyph(cd, optFa, cOpts[i].fb, iconC,
                        22.0f * (1.0f + 0.045f * dhe), dhe, dhe, cFade,
                        // Ambar en hover, ambar apagado en reposo: el aviso se ve
                        // incluso sin pasar el raton por encima.
                        maint ? (he > 0.5f ? WARN_AMBER_HI : WARN_AMBER) : 0);

          if (hovered && s.uiTooltips) {
            DrawV8Tooltip(cbgd, bx + cBtn * 0.5f, cp0.y, optTip, he, cFade);
          }
        }

        FadeVertsFrom(cd, cStart, cFade);
      }
      ImGui::End();
      ImGui::PopStyleColor();
      ImGui::PopStyleVar(3);
    }
  }

  // -------------------------------------------------------------------------
  // 3e. SUBMENU DYNAMIC ISLAND: selector con 2 opciones (Notificaciones normales
  // y Dynamic Island) y flecha derecha para abrir la configuración.
  // -------------------------------------------------------------------------
  {
    const float diBtnW = 228.0f;
    const float diBtnH = 44.0f;
    const float diGap = 6.0f;
    const float diPad = 5.0f;
    const float arrowW = 38.0f;
    const int diCount = 2;
    const bool showGear = (s.notificationMode == 1);
    const float diW = diPad * 2.0f + diBtnW + (showGear ? (diGap + arrowW) : 0.0f);
    const float diH = diPad * 2.0f + (float)diCount * diBtnH + (float)(diCount - 1) * diGap;

    // Posición horizontal centrada en el botón Dynamic Island del dock
    float diX = floorf(g_diDockPos.x + g_diDockSize.x * 0.5f - diW * 0.5f);
    if (diX + diW > disp.x - 8.0f) diX = floorf(disp.x - 8.0f - diW);
    if (diX < 8.0f) diX = 8.0f;

    const float diA = EaseAppear("disub", g_diSubmenuOpen, dt);
    const float diE = Smooth01(diA);
    const float diFade = diE * menuFade;
    float diY = floorf(g_diDockPos.y - 9.0f - diH + (1.0f - diE) * 10.0f);

    if (diA > 0.002f) {
      ImGui::SetNextWindowPos(ImVec2(diX, diY));
      ImGui::SetNextWindowSize(ImVec2(diW, diH));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 11.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
      ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));

      ImGuiWindowFlags diFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoBackground;

      if (ImGui::Begin("##di_submenu", nullptr, diFlags)) {
        ImDrawList* dd = ImGui::GetWindowDrawList();
        const int diStart = dd->VtxBuffer.Size;
        ImDrawList* dbgd = ImGui::GetBackgroundDrawList();
        ImVec2 dp0 = ImGui::GetWindowPos();
        ImVec2 dp1(dp0.x + diW, dp0.y + diH);

        // Contorno shell como el navbar
        Visual::OuterGlow(dbgd, dp0, dp1, 11.0f, FadeCol(C32(0, 0, 0, 158), diFade), 1.0f, 10.0f);
        if (void* btex = BackdropTexId()) {
          if (BackdropSize().x > 8.0f) {
            float u0 = (std::max)(0.0f, (std::min)(1.0f, dp0.x / disp.x));
            float u1 = (std::max)(0.0f, (std::min)(1.0f, dp1.x / disp.x));
            float vTop = (std::max)(0.0f, (std::min)(1.0f, 1.0f - dp0.y / disp.y));
            float vBot = (std::max)(0.0f, (std::min)(1.0f, 1.0f - dp1.y / disp.y));
            dd->AddImageRounded((ImTextureID)btex, dp0, dp1, ImVec2(u0, vTop), ImVec2(u1, vBot),
                               FadeCol(IM_COL32(255, 255, 255, 170), diFade), 11.0f,
                               ImDrawFlags_RoundCornersAll);
          }
        }
        dd->AddRectFilled(dp0, dp1, FadeCol(C32(8, 8, 8, 189), diFade), 11.0f);
        dd->AddRect(dp0, dp1, FadeCol(C32(255, 255, 255, 18), diFade), 11.0f, 1.0f, 0);
        {
          const float sbc = Visual::BevelCut(11.0f);
          dd->AddLine(ImVec2(dp0.x + sbc, dp0.y + 0.5f), ImVec2(dp1.x - sbc, dp0.y + 0.5f),
                      FadeCol(C32(255, 255, 255, 6), diFade), 1.0f);
        }

        struct DiOpt {
          const char* title;
          const char* desc;
          ImWchar fa;
          void (*drawFb)(ImDrawList*, ImVec2, float, ImU32);
          int mode;
        };
        DiOpt diOpts[2] = {
          { T("Notificaciones normales"), T("Toasts esquina inferior derecha"), (ImWchar)0xf0f3, Render::DynamicIsland::DrawIconBell, 0 },
          { T("Dynamic Island"),          T("Isla fluida superior animada"),    0, Render::DynamicIsland::DrawIconDynamicIsland, 1 }
        };
        static float s_diHover[2] = {};
        const float dtDi = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;

        for (int i = 0; i < diCount; i++) {
          float bx = dp0.x + diPad;
          float by = dp0.y + diPad + (float)i * (diBtnH + diGap);
          ImVec2 bMin(bx, by);
          ImVec2 bMax(bx + diBtnW, by + diBtnH);

          const bool selected = (s.notificationMode == diOpts[i].mode);
          bool hovered = ImGui::IsMouseHoveringRect(bMin, bMax) &&
                         !g_showConfigManager && !g_showKeybindsModal && !g_showSpotlight && !g_showSettingsModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen();
          {
            const float want = hovered ? 1.0f : 0.0f;
            const float sp = (want > s_diHover[i]) ? dtDi * 12.0f : dtDi * 8.0f;
            s_diHover[i] += (std::max)(-sp, (std::min)(sp, want - s_diHover[i]));
          }
          const float he = Smooth01(s_diHover[i]);

          if (hovered) {
            char hid[16];
            snprintf(hid, sizeof(hid), "disub%d", i);
            Sound::Hover(hid);
          }

          if (hovered && ImGui::IsMouseClicked(0)) {
            s.notificationMode = diOpts[i].mode;
            Sound::Play(Sound::Kind::Toggle);
            if (s.notificationMode == 0) {
              HUD::Notify(T("Sistema de notificaciones"), T("Modo normal activado"), 2.2f, HUD::ToastKind::Success);
            } else {
              HUD::Notify(T("Dynamic Island"), T("Isla dinámica activada"), 2.5f, HUD::ToastKind::Success);
            }
          }

          const bool pressed = ImGui::IsMouseDown(0) && hovered;
          const float pp = pressed ? 1.0f : 0.0f;
          ImVec2 q0(bMin.x + pp, bMin.y + pp - 1.0f * he);
          ImVec2 q1(bMax.x - pp, bMax.y - pp - 1.0f * he);

          // Fondo de la fila: si está seleccionado o en hover
          if (selected) {
            DrawRedNavItem(dd, q0, q1, 1.0f, diFade);
          } else {
            dd->AddRectFilled(q0, q1, FadeCol(C32(255, 255, 255, (int)((hovered ? 26 : 10) * he + 6)), diFade), 7.0f);
            dd->AddRect(q0, q1, FadeCol(C32(255, 255, 255, (int)(18 + 24 * he)), diFade), 7.0f, 1.0f, 0);
          }

          // Icono
          const float iconSz = 18.0f;
          ImVec2 iconC(q0.x + 20.0f, (q0.y + q1.y) * 0.5f);
          const ImU32 iconCol = selected ? Visual::OnNav(FadeCol(C32(255, 255, 255, 255), diFade))
                                         : FadeCol(C32(255, 255, 255, (int)(180 + 75 * he)), diFade);
          if (diOpts[i].fa != 0 && g_iconFont) {
            DrawFontIcon(dd, g_iconFont, diOpts[i].fa, iconC, iconSz, iconCol, 0.0f);
          } else if (diOpts[i].drawFb) {
            diOpts[i].drawFb(dd, iconC, iconSz, iconCol);
          }

          // Título y subtítulo
          ImFont* fBold = g_boldFont ? g_boldFont : ImGui::GetFont();
          ImFont* fSmall = g_smallFont ? g_smallFont : ImGui::GetFont();

          const ImU32 titleCol = selected ? Visual::OnNav(FadeCol(C32(255, 255, 255, 255), diFade))
                                          : FadeCol(C32(240, 244, 248, (int)(220 + 35 * he)), diFade);
          const ImU32 descCol = selected ? Visual::OnNav(FadeCol(C32(255, 255, 255, 190), diFade))
                                         : FadeCol(C32(148, 154, 164, (int)(170 + 40 * he)), diFade);

          dd->AddText(fBold, 12.0f, ImVec2(q0.x + 38.0f, q0.y + 6.0f), titleCol, diOpts[i].title);
          dd->AddText(fSmall, 10.0f, ImVec2(q0.x + 38.0f, q0.y + 23.0f), descCol, diOpts[i].desc);

          // Indicador de selección a la derecha (Checkmark)
          if (selected) {
            ImVec2 checkC(q1.x - 16.0f, (q0.y + q1.y) * 0.5f);
            if (g_iconFont) {
              DrawFontIcon(dd, g_iconFont, (ImWchar)0xf00c, checkC, 12.0f,
                           Visual::OnNav(FadeCol(C32(255, 255, 255, 250), diFade)), 0.0f);
            } else {
              dd->AddCircleFilled(checkC, 4.0f, Visual::OnNav(FadeCol(C32(255, 255, 255, 250), diFade)), 12);
            }
          }
        }

        // Botón de engranaje a la derecha del mini-panel para abrir la Sheet lateral
        // Solo visible cuando Dynamic Island está activa (notificationMode == 1)
        if (showGear) {
          const float arrX = dp0.x + diPad + diBtnW + diGap;
          const float arrY = dp0.y + diPad;
          const float arrH = (float)diCount * diBtnH + (float)(diCount - 1) * diGap;
          const ImVec2 arr0(arrX, arrY);
          const ImVec2 arr1(arrX + arrowW, arrY + arrH);

          const bool gearHovered = ImGui::IsMouseHoveringRect(arr0, arr1) &&
                                   !g_showConfigManager && !g_showKeybindsModal && !g_showSpotlight && !g_showSettingsModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen();

          static float s_gearHover = 0.0f;
          {
            const float want = gearHovered ? 1.0f : 0.0f;
            const float sp = (want > s_gearHover) ? dtDi * 14.0f : dtDi * 8.0f;
            s_gearHover += (std::max)(-sp, (std::min)(sp, want - s_gearHover));
          }
          const float ahe = Smooth01(s_gearHover);

          if (gearHovered) {
            Sound::Hover("di_gear_btn");
          }

          if (gearHovered && ImGui::IsMouseClicked(0)) {
            g_diSubmenuOpen = false;
            s.menuOpen = false; // Cierra suavemente el menu del navbar
            Render::DynamicIsland::OpenSheet();
            Sound::Play(Sound::Kind::Open);
          }

          const bool arrPressed = ImGui::IsMouseDown(0) && gearHovered;
          const float arrPp = arrPressed ? 1.0f : 0.0f;
          const ImVec2 aq0(arr0.x + arrPp, arr0.y + arrPp - 1.0f * ahe);
          const ImVec2 aq1(arr1.x - arrPp, arr1.y - arrPp - 1.0f * ahe);

          // Fondo y borde del botón de engranaje
          dd->AddRectFilled(aq0, aq1, FadeCol(C32(255, 255, 255, (int)((gearHovered ? 28 : 10) * ahe + 8)), diFade), 7.0f);
          dd->AddRect(aq0, aq1, FadeCol(Visual::Nav(g_visualTheme, diFade), (0.22f + 0.65f * ahe)), 7.0f, 1.0f, 0);

          // Glifo de engranaje (GEAR 0xf013 o DrawIconSettings)
          const ImVec2 arrC((aq0.x + aq1.x) * 0.5f, (aq0.y + aq1.y) * 0.5f);
          const ImU32 arrCol = FadeCol(C32(255, 255, 255, (int)(180 + 75 * ahe)), diFade);
          if (g_iconFont) {
            DrawFontIcon(dd, g_iconFont, (ImWchar)0xf013, arrC, 16.0f * (1.0f + 0.08f * ahe), arrCol, 0.0f);
          } else {
            DrawIconSettings(dd, arrC, 18.0f * (1.0f + 0.08f * ahe), arrCol);
          }

          if (gearHovered && s.uiTooltips) {
            DrawV8Tooltip(dbgd, arrC.x, dp0.y, T("CONFIGURACIÓN DYNAMIC ISLAND"), ahe, diFade);
          }
        }

        FadeVertsFrom(dd, diStart, diFade);
      }
      ImGui::End();
      ImGui::PopStyleColor();
      ImGui::PopStyleVar(3);
    }
  }

  // -------------------------------------------------------------------------
  // 3f. SUBMENU CLOUD MUSIC: 2 opciones — Music Player (el modal con la
  // biblioteca, las letras y los controles) y Visual Settings (la sheet de
  // ajustes visuales, igual a la del Dynamic Island). Columna sobre el boton,
  // con el contorno shell del navbar.
  // -------------------------------------------------------------------------
  {
    const float cmBtnW = 228.0f;
    const float cmBtnH = 44.0f;
    const float cmGap = 6.0f;
    const float cmPad = 5.0f;
    const int cmCount = 2;
    const float cmW = cmPad * 2.0f + cmBtnW;
    const float cmH = cmPad * 2.0f + (float)cmCount * cmBtnH + (float)(cmCount - 1) * cmGap;

    // Posicion horizontal centrada en el boton CLOUD MUSIC del dock
    float cmX = floorf(g_musicDockPos.x + g_musicDockSize.x * 0.5f - cmW * 0.5f);
    if (cmX + cmW > disp.x - 8.0f) cmX = floorf(disp.x - 8.0f - cmW);
    if (cmX < 8.0f) cmX = 8.0f;

    const float cmA = EaseAppear("musicsub", g_musicSubmenuOpen, dt);
    const float cmE = Smooth01(cmA);
    const float cmFade = cmE * menuFade;
    float cmY = floorf(g_musicDockPos.y - 9.0f - cmH + (1.0f - cmE) * 10.0f);

    if (cmA > 0.002f) {
      ImGui::SetNextWindowPos(ImVec2(cmX, cmY));
      ImGui::SetNextWindowSize(ImVec2(cmW, cmH));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 11.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
      ImGui::PushStyleColor(ImGuiCol_WindowBg, C32(0, 0, 0, 0));

      ImGuiWindowFlags cmFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoBackground;

      if (ImGui::Begin("##music_submenu", nullptr, cmFlags)) {
        ImDrawList* md = ImGui::GetWindowDrawList();
        const int cmStart = md->VtxBuffer.Size;
        ImDrawList* mbgd = ImGui::GetBackgroundDrawList();
        ImVec2 mp0 = ImGui::GetWindowPos();
        ImVec2 mp1(mp0.x + cmW, mp0.y + cmH);

        // Contorno shell como el navbar
        Visual::OuterGlow(mbgd, mp0, mp1, 11.0f, FadeCol(C32(0, 0, 0, 158), cmFade), 1.0f, 10.0f);
        if (void* btex = BackdropTexId()) {
          if (BackdropSize().x > 8.0f) {
            float u0 = (std::max)(0.0f, (std::min)(1.0f, mp0.x / disp.x));
            float u1 = (std::max)(0.0f, (std::min)(1.0f, mp1.x / disp.x));
            float vTop = (std::max)(0.0f, (std::min)(1.0f, 1.0f - mp0.y / disp.y));
            float vBot = (std::max)(0.0f, (std::min)(1.0f, 1.0f - mp1.y / disp.y));
            md->AddImageRounded((ImTextureID)btex, mp0, mp1, ImVec2(u0, vTop), ImVec2(u1, vBot),
                                FadeCol(IM_COL32(255, 255, 255, 170), cmFade), 11.0f,
                                ImDrawFlags_RoundCornersAll);
          }
        }
        md->AddRectFilled(mp0, mp1, FadeCol(C32(8, 8, 8, 189), cmFade), 11.0f);
        md->AddRect(mp0, mp1, FadeCol(C32(255, 255, 255, 18), cmFade), 11.0f, 1.0f, 0);
        {
          const float sbc = Visual::BevelCut(11.0f);
          md->AddLine(ImVec2(mp0.x + sbc, mp0.y + 0.5f), ImVec2(mp1.x - sbc, mp0.y + 0.5f),
                      FadeCol(C32(255, 255, 255, 6), cmFade), 1.0f);
        }

        struct CmOpt {
          const char* title;
          const char* desc;
          ImWchar fa;
          bool selected;
        };
        const bool trackLive = Render::MusicPlayer::IsLive(s);
        const CmOpt cmOpts[2] = {
          { "MUSIC PLAYER",    T("reproductor, letras y controles"),     (ImWchar)0xf025, Render::MusicPlayer::IsModalOpen() },
          { "VISUAL SETTINGS", T("widget, isla y posicion en pantalla"), (ImWchar)0xf1de, Render::MusicPlayer::IsSheetOpen() },
        };
        static float s_cmHover[2] = {};
        const float dtCm = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;

        for (int i = 0; i < cmCount; i++) {
          float bx = mp0.x + cmPad;
          float by = mp0.y + cmPad + (float)i * (cmBtnH + cmGap);
          ImVec2 bMin(bx, by);
          ImVec2 bMax(bx + cmBtnW, by + cmBtnH);

          const bool selected = cmOpts[i].selected;
          bool hovered = ImGui::IsMouseHoveringRect(bMin, bMax) &&
                         !g_showConfigManager && !g_showKeybindsModal && !g_showSpotlight &&
                         !g_showSettingsModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen();
          {
            const float want = hovered ? 1.0f : 0.0f;
            const float sp = (want > s_cmHover[i]) ? dtCm * 12.0f : dtCm * 8.0f;
            s_cmHover[i] += (std::max)(-sp, (std::min)(sp, want - s_cmHover[i]));
          }
          const float he = Smooth01(s_cmHover[i]);

          if (hovered) {
            char hid[16];
            snprintf(hid, sizeof(hid), "musicsub%d", i);
            Sound::Hover(hid);
          }

          if (hovered && ImGui::IsMouseClicked(0)) {
            if (i == 0) {
              g_musicSubmenuOpen = false;
              SaveOpenStateAndCloseAll();
              Render::MusicPlayer::OpenModal();
            } else {
              g_musicSubmenuOpen = false;
              s.menuOpen = false;   // la sheet vive a pantalla completa, como la del DI
              Render::MusicPlayer::OpenSheet();
            }
          }

          const bool pressed = ImGui::IsMouseDown(0) && hovered;
          const float pp = pressed ? 1.0f : 0.0f;
          ImVec2 q0(bMin.x + pp, bMin.y + pp - 1.0f * he);
          ImVec2 q1(bMax.x - pp, bMax.y - pp - 1.0f * he);

          if (selected) {
            DrawRedNavItem(md, q0, q1, 1.0f, cmFade);
          } else {
            md->AddRectFilled(q0, q1, FadeCol(C32(255, 255, 255, (int)((hovered ? 26 : 10) * he + 6)), cmFade), 7.0f);
            md->AddRect(q0, q1, FadeCol(C32(255, 255, 255, (int)(18 + 24 * he)), cmFade), 7.0f, 1.0f, 0);
          }

          const float iconSz = 18.0f;
          ImVec2 iconC(q0.x + 20.0f, (q0.y + q1.y) * 0.5f);
          const ImU32 iconCol = selected ? Visual::OnNav(FadeCol(C32(255, 255, 255, 255), cmFade))
                                         : FadeCol(C32(255, 255, 255, (int)(180 + 75 * he)), cmFade);
          if (g_iconFont && cmOpts[i].fa != 0) {
            DrawFontIcon(md, g_iconFont, cmOpts[i].fa, iconC, iconSz, iconCol, 0.0f);
          }

          ImFont* fBold = g_boldFont ? g_boldFont : ImGui::GetFont();
          ImFont* fSmall = g_smallFont ? g_smallFont : ImGui::GetFont();
          const ImU32 titleCol = selected ? Visual::OnNav(FadeCol(C32(255, 255, 255, 255), cmFade))
                                          : FadeCol(C32(255, 255, 255, (int)(230 + 25 * he)), cmFade);
          const ImU32 descCol = selected ? FadeCol(C32(255, 255, 255, 180), cmFade)
                                         : FadeCol(C32(148, 154, 164, (int)(170 + 40 * he)), cmFade);
          md->AddText(fBold, 12.0f, ImVec2(q0.x + 38.0f, q0.y + 6.0f), titleCol, cmOpts[i].title);
          md->AddText(fSmall, 10.0f, ImVec2(q0.x + 38.0f, q0.y + 23.0f), descCol, cmOpts[i].desc);

          if (selected) {
            const ImVec2 ckC(q1.x - 16.0f, (q0.y + q1.y) * 0.5f);
            md->AddCircleFilled(ckC, 7.0f, FadeCol(C32(255, 255, 255, 40), cmFade), 16);
            if (g_iconFont) {
              DrawFontIcon(md, g_iconFont, (ImWchar)0xf00c, ckC, 9.0f,
                           Visual::OnNav(FadeCol(C32(255, 255, 255, 255), cmFade)), 0.0f);
            }
          } else if (trackLive && i == 0) {
            // Puntito "suena ahora" en la fila de Music Player
            md->AddCircleFilled(ImVec2(q1.x - 16.0f, (q0.y + q1.y) * 0.5f), 3.0f,
                                FadeCol(Visual::Nav(g_visualTheme), cmFade), 12);
          }
        }

        FadeVertsFrom(md, cmStart, cmFade);
      }
      ImGui::End();
      ImGui::PopStyleColor();
      ImGui::PopStyleVar(3);
    }
  }

  // -------------------------------------------------------------------------
  // 4. LISTA MAESTRA DE MODULOS: se construye desde ModList (Util/ModuleList.h),
  //    la MISMA tabla que recorre el arraylist del HUD. Antes habia dos listas
  //    escritas a mano y la del HUD (22 modulos) se quedaba corta: activar
  //    LeftClicker, AimAssist, AutoBlock, Scaffold, Blink, Timer... NO los hacia
  //    aparecer. Con una sola fuente es imposible desincronizar el ClickGUI, el
  //    buscador, el Keybinds y el arraylist.
  std::vector<ModuleInfo> allModules;
  allModules.reserve((size_t)ModList::Count());
  for (const ModList::Mod& md : ModList::kItems) {
    ModuleInfo mi;
    mi.id = md.id;
    // Nombres, descripciones y etiquetas del modulo viven en ModuleList.h en
    // ESPANOL: se traducen aqui (esta lista se reconstruye cada frame, asi que
    // el cambio de idioma se ve al instante en el ClickGUI, el buscador y los
    // Keybinds). El id y las claves de config NO se tocan.
    mi.name = T(md.name);
    mi.desc = T(md.desc);
    mi.cat = md.cat;
    mi.pEnabled = &(s.*(md.pEnabled));
    mi.pKey = &(s.*(md.pKey));
    mi.hasSlider = md.hasSlider;
    mi.sliderLabel = T(md.sliderLabel);
    mi.pSliderVal = md.hasSlider ? &(s.*(md.pSlider)) : nullptr;
    mi.sliderMin = md.lo;
    mi.sliderMax = md.hi;
    mi.sliderStep = md.step;
    mi.sliderUnit = T(md.unit);
    allModules.push_back(mi);
  }
  const int totalMods = (int)allModules.size();

  // Manejo de captura de tecla en Keybinds. El capturador tiene que tragarse la
  // tecla SIEMPRE, asi que hay dos fuentes: el feed de ImGui (que ademas
  // distingue modificadores) y, si ese no ve nada, el estado REAL del teclado.
  // Antes solo existia la primera y habia casos (juego con una pantalla propia
  // encima, ventana recien enfocada, tecla ya sujeta al abrir la captura...) en
  // los que el modal se quedaba en "Press key..." sin responder.
  if (g_capturingKeyIdx >= 0 && g_capturingKeyIdx < totalMods) {
    int vk = 0;

    // 1) ImGui: es el camino normal y el que traduce Shift/Ctrl/Alt a su VK.
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) vk = VK_ESCAPE;
    else if (ImGui::IsKeyPressed(ImGuiKey_Delete)) vk = VK_DELETE;
    else if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) vk = VK_BACK;
    else {
      for (int k = (int)ImGuiKey_NamedKey_BEGIN; k < (int)ImGuiKey_NamedKey_END && vk == 0; k++) {
        if (!ImGui::IsKeyPressed((ImGuiKey)k)) continue;
        if (k >= ImGuiKey_A && k <= ImGuiKey_Z) vk = 'A' + (k - ImGuiKey_A);
        else if (k >= ImGuiKey_0 && k <= ImGuiKey_9) vk = '0' + (k - ImGuiKey_0);
        else if (k == ImGuiKey_LeftShift || k == ImGuiKey_RightShift) vk = VK_SHIFT;
        else if (k == ImGuiKey_LeftCtrl || k == ImGuiKey_RightCtrl) vk = VK_CONTROL;
        else if (k == ImGuiKey_LeftAlt || k == ImGuiKey_RightAlt) vk = VK_MENU;
        else if (k == ImGuiKey_Space) vk = VK_SPACE;
        else if (k == ImGuiKey_Insert) vk = VK_INSERT;
        else if (k == ImGuiKey_Tab) vk = VK_TAB;
        else if (k >= ImGuiKey_F1 && k <= ImGuiKey_F12) vk = VK_F1 + (k - ImGuiKey_F1);
      }
      // 2) Respaldo: flanco de subida sobre el estado real del teclado.
      if (vk == 0) vk = RawKeyPressedVK();
    }

    if (vk != 0) {
      ModuleInfo& m = allModules[g_capturingKeyIdx];
      if (vk == VK_ESCAPE) {
        // Cancelar deja el bind como estaba.
      } else if (vk == VK_DELETE || vk == VK_BACK) {
        *(m.pKey) = 0;
        Sound::Play(Sound::Kind::Warn);
        HUD::Notify(T("Keybind eliminada"), m.name, 2.0f);
      } else {
        *(m.pKey) = vk;
        Sound::Play(Sound::Kind::Toggle);
        HUD::Notify(T("Keybind actualizada"), m.name + " -> " + KeyToStr(vk, m.id), 2.0f);
      }
      g_capturingKeyIdx = -1;
    }
  }

  // -------------------------------------------------------------------------
  // 5. HELPER PARA VENTANAS FLOTANTES (.cg-window)
  // -------------------------------------------------------------------------
  auto renderWindowFrame = [&](WindowState& w, const char* title, const char* sub, bool isLegit, auto contentFn) {
    // Aparicion/cierre con fundido: la ventana cae suavemente en su sitio al
    // abrirse y se desvanece al cerrarse. El progreso se lee aunque la ventana
    // ya este cerrada para que el cierre tambien tenga animacion.
    const std::string appearKey = std::string("win_") + title;
    const float appear = EaseAppear(appearKey, w.open, dt);
    const float winFade = appear * menuFade;   // fundido propio x cierre del menu
    const float winEased = Smooth01(appear);
    if (winFade <= 0.002f) return;

    char winId[64];
    snprintf(winId, sizeof(winId), "##win_%s", title);

    w.pos.x = (std::max)(10.0f, (std::min)(disp.x - 60.0f, w.pos.x));
    w.pos.y = (std::max)(10.0f, (std::min)(disp.y - 40.0f, w.pos.y));

    const float slide = (1.0f - winEased) * 12.0f;
    float curH = (isLegit && g_legitCollapsed) ? 28.0f : w.size.y;

    ImGui::SetNextWindowPos(ImVec2(w.pos.x, w.pos.y + slide));
    ImGui::SetNextWindowSize(ImVec2(w.size.x, curH));

    float rounding = isLegit ? 4.0f : s.windowRounding;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

    // Ventana totalmente transparente: el vidrio real lo dibuja DrawPanelGlass
    // con el backdrop desenfocado. Evita doble oscurecido y fondos solidos.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoBackground;

    if (ImGui::Begin(winId, &w.open, flags)) {
      // Mientras entra o sale, la ventana no captura clics: la animacion no
      // puede disparar acciones accidentales.
      const bool interactive = appear >= 0.999f && menuFade >= 0.999f;
      if (!interactive) ImGui::BeginDisabled(true);
      if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(0)) {
        BringWindowToFront(w);
      }

      ImDrawList* d = ImGui::GetWindowDrawList();
      const int vertexStart = d->VtxBuffer.Size;   // marca para el fundido
      ImVec2 wp = ImGui::GetWindowPos();
      ImVec2 ws = ImGui::GetWindowSize();

      // Full glass: backdrop desenfocado + tinte + reflejo + borde sutil.
      {
        void* glassTex = BackdropTexId();
        ImVec2 glassBs = BackdropSize();
        float glassR = 1.5f + s.blurIntensity * 0.30f;
        if (s.blurIntensity < 0.5f) glassR = 0.0f;
        // Sombra proyectada en la lista de fondo (los drawlists de ventana
        // recortan todo lo que sale de su rect; el fondo, no). Se desvanece con
        // la ventana porque vive fuera del draw list que se funde.
        ImDrawList* wbg = ImGui::GetBackgroundDrawList();
        const int shadowA = (int)(36.0f + 70.0f * s.glassShadowIntensity);
        wbg->AddRectFilled(ImVec2(wp.x + 5.0f, wp.y + 10.0f), ImVec2(wp.x + ws.x + 5.0f, wp.y + ws.y + 14.0f),
                           FadeCol(C32(0, 0, 0, shadowA * 55 / 100), appear), rounding + 4.0f);
        wbg->AddRectFilled(ImVec2(wp.x + 2.0f, wp.y + 4.0f), ImVec2(wp.x + ws.x + 2.0f, wp.y + ws.y + 7.0f),
                           FadeCol(C32(0, 0, 0, shadowA * 80 / 100), appear), rounding + 2.0f);
        DrawPanelGlass(d, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), rounding,
                       isLegit, glassTex, disp, glassBs, glassR);
        // Anillo de foco + bloom de acento: la ventana en primer plano responde.
        if (w.zOrder == g_topZ) {
          if (g_visualTheme.glow > 0.01f)
            Visual::OuterGlow(wbg, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), rounding,
                              Visual::Accent(g_visualTheme, 0.20f * g_visualTheme.glow * appear), 1.0f, 6.0f);
          d->AddRect(wp, ImVec2(wp.x + ws.x, wp.y + ws.y),
                     Visual::Accent(g_visualTheme, 0.13f * g_visualTheme.glow), rounding, 1.2f, 0);
        }
      }

      // Cabecera: height 28px para Legit, 30px para auxiliares
      float headH = isLegit ? 28.0f : 30.0f;
      ImVec2 headMax(wp.x + ws.x, wp.y + headH);
      // La banda se recorre a la zona recta de la silueta: si windowRounding >
      // headH/2, el clamp de ImGui dejaba las puntas de la banda fuera del arco.
      const float bandCut = (std::max)(0.0f, rounding - headH * 0.5f);
      // Banda de cabecera OSCURA (antes blanca alpha 9): al ser mas oscura que el
      // vidrio ya no lee como un "borde claro" en el canto superior de la lista.
      d->AddRectFilled(ImVec2(wp.x + bandCut, wp.y), ImVec2(headMax.x - bandCut, headMax.y),
                       C32(0, 0, 0, 44), rounding, ImDrawFlags_RoundCornersTop);
      d->AddLine(ImVec2(wp.x + bandCut, wp.y + headH), ImVec2(headMax.x - bandCut, wp.y + headH),
                 C32(255, 255, 255, 18), 1.0f);

      // Drag de la cabecera
      ImGui::SetCursorScreenPos(wp);
      ImGui::InvisibleButton("##drag_head", ImVec2(ws.x - (isLegit ? 32.0f : 60.0f), headH));
      static bool s_wasDragging = false;
      if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 2.0f)) {
        s_wasDragging = true;
        ImVec2 delta = ImGui::GetMouseDragDelta(0);
        ImGui::ResetMouseDragDelta(0);
        w.pos.x += delta.x;
        w.pos.y += delta.y;
        BringWindowToFront(w);
      } else if (ImGui::IsItemDeactivated()) {
        if (isLegit && !s_wasDragging && ImGui::IsItemHovered()) {
          g_legitCollapsed = !g_legitCollapsed;
        }
        s_wasDragging = false;
      }

      // Título
      if (g_boldFont) ImGui::PushFont(g_boldFont);
      d->AddText(ImVec2(wp.x + 10.0f, wp.y + (headH - 14.0f) * 0.5f), C32(241, 244, 245, 255), title);
      ImVec2 titleSz = ImGui::CalcTextSize(title);
      if (g_boldFont) ImGui::PopFont();

      // Subtítulo (gris medio: legible sobre vidrio sin competir con el título)
      if (sub && sub[0]) {
        if (g_bodyFont) ImGui::PushFont(g_bodyFont);
        d->AddText(ImVec2(wp.x + 10.0f + titleSz.x + 6.0f, wp.y + (headH - 12.0f) * 0.5f + 1.0f),
                   C32(141, 147, 156, 255), sub);
        if (g_bodyFont) ImGui::PopFont();
      }

      if (isLegit) {
        // Botón de colapso en Legit (cg-collapse-btn)
        ImVec2 colBtnPos(wp.x + ws.x - 26.0f, wp.y + 4.0f);
        ImGui::SetCursorScreenPos(colBtnPos);
        ImGui::PushStyleColor(ImGuiCol_Button, C32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, C32(255, 255, 255, 13));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, C32(255, 255, 255, 26));
        if (ImGui::Button("##col_btn", ImVec2(20.0f, 20.0f))) {
          g_legitCollapsed = !g_legitCollapsed;
        }
        ImGui::PopStyleColor(3);
        DrawIconCollapse(d, ImVec2(colBtnPos.x + 10.0f, colBtnPos.y + 10.0f), 13.0f,
                         C32(141, 147, 156, 255), g_legitCollapsed);
      } else {
        // Botón Minimizar
        ImVec2 minBtnPos(wp.x + ws.x - 50.0f, wp.y + 4.0f);
        ImGui::SetCursorScreenPos(minBtnPos);
        ImGui::PushStyleColor(ImGuiCol_Button, C32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, C32(255, 255, 255, 13));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, C32(255, 255, 255, 26));
        if (ImGui::Button("##min_btn", ImVec2(22.0f, 22.0f))) {
          w.open = false;
          w.minimized = true;
          Sound::Play(Sound::Kind::Close);
        }
        DrawIconMinimize(d, ImVec2(minBtnPos.x + 11.0f, minBtnPos.y + 11.0f), 11.0f,
                         C32(141, 147, 156, 255));

        // Botón Cerrar
        ImVec2 closeBtnPos(wp.x + ws.x - 26.0f, wp.y + 4.0f);
        ImGui::SetCursorScreenPos(closeBtnPos);
        if (ImGui::Button("##close_btn", ImVec2(22.0f, 22.0f))) {
          w.open = false;
          w.minimized = false;
          Sound::Play(Sound::Kind::Close);
        }
        DrawIconClose(d, ImVec2(closeBtnPos.x + 11.0f, closeBtnPos.y + 11.0f), 11.0f,
                      C32(141, 147, 156, 255));
        ImGui::PopStyleColor(3);
      }

      // Contenido (solo si no está colapsado)
      if (!(isLegit && g_legitCollapsed)) {
        ImGui::SetCursorScreenPos(ImVec2(wp.x, wp.y + headH));
        contentFn(ws.x, ws.y - headH);

        if (!isLegit) {
          // Resize handle
          ImVec2 gripPos(wp.x + ws.x - 16.0f, wp.y + ws.y - 16.0f);
          ImGui::SetCursorScreenPos(gripPos);
          ImGui::InvisibleButton("##resize_grip", ImVec2(16.0f, 16.0f));
          bool gripHover = ImGui::IsItemHovered();
          bool gripActive = ImGui::IsItemActive();
          if (gripActive && ImGui::IsMouseDragging(0)) {
            ImVec2 delta = ImGui::GetMouseDragDelta(0);
            ImGui::ResetMouseDragDelta(0);
            w.size.x = (std::max)(280.0f, (std::min)(disp.x - wp.x - 8.0f, w.size.x + delta.x));
            w.size.y = (std::max)(220.0f, (std::min)(disp.y - wp.y - 8.0f, w.size.y + delta.y));
          }
          ImU32 gripCol = (gripHover || gripActive) ? C32(241, 244, 245, 255) : C32(92, 97, 105, 200);
          d->AddLine(ImVec2(wp.x + ws.x - 5.0f, wp.y + ws.y - 12.0f), ImVec2(wp.x + ws.x - 5.0f, wp.y + ws.y - 5.0f), gripCol, 1.6f);
          d->AddLine(ImVec2(wp.x + ws.x - 12.0f, wp.y + ws.y - 5.0f), ImVec2(wp.x + ws.x - 5.0f, wp.y + ws.y - 5.0f), gripCol, 1.6f);
        }
      }

      // Apple Liquid Glass: borde exterior nítido + bisel especular cenital de 1px por encima del contenido
      {
        const float cut = Visual::BevelCut(rounding);
        d->AddRect(wp, ImVec2(wp.x + ws.x, wp.y + curH), C32(255, 255, 255, 42), rounding, 1.0f, 0);
        if (ws.x > cut * 2.0f) {
          d->AddLine(ImVec2(wp.x + cut, wp.y + 0.5f), ImVec2(wp.x + ws.x - cut, wp.y + 0.5f),
                     C32(255, 255, 255, 120), 1.0f);
          d->AddLine(ImVec2(wp.x + cut + 3.0f, wp.y + 1.5f), ImVec2(wp.x + ws.x - cut - 3.0f, wp.y + 1.5f),
                     C32(255, 255, 255, 30), 1.0f);
          d->AddLine(ImVec2(wp.x + cut, wp.y + curH - 0.5f), ImVec2(wp.x + ws.x - cut, wp.y + curH - 0.5f),
                     C32(255, 255, 255, 16), 1.0f);
        }
      }

      if (!interactive) ImGui::EndDisabled();
      // Fundido final: cabecera, contenido, iconos y controles en una sola pasada.
      FadeVertsFrom(d, vertexStart, appear);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
  };

  // -------------------------------------------------------------------------
  // 6. DROPDOWNS DE CATEGORIA: 6 paneles independientes de vidrio oscuro.
  // Cada uno muestra SOLO sus modulos como (nombre + toggle). Sin contadores,
  // sin iconos, sin texto OFF. Sliders en tarjeta flotante al hover.
  // -------------------------------------------------------------------------
  {
    const double nowCat = ImGui::GetTime();
    if (nowCat - s_catLastT > 0.5) s_catOpenT = 0.0f; // reapertura: reinicia
    s_catLastT = nowCat;
    const float dtCat = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
    s_catOpenT = (std::min)(1.0f, s_catOpenT + dtCat * 14.0f);

    struct CatWin { WindowState* w; const char* title; int cat; };
    CatWin cats[6] = {
      { &g_winClickGUI, "Combat", 0 },
      { &g_winMovement, "Movement", 1 },
      { &g_winPlayer, "Player", 2 },
      { &g_winRender, T("Render"), 3 },
      { &g_winWorld, "World", 4 },
      { &g_winMisc, T("Misc"), 5 },
    };
    // Icono por categoria para el watermark de la cabecera (mismos que el submenu).
    static const ImWchar kCatFa[6] = {
      (ImWchar)0xf54c, (ImWchar)0xf70c, (ImWchar)0xf007,
      (ImWchar)0xf06e, (ImWchar)0xf0ac, (ImWchar)0xf466
    };
    static void (*kCatFb[6])(ImDrawList*, ImVec2, float, ImU32) = {
      DrawIconGrid, DrawIconSort, DrawIconPlayer, DrawIconEye, DrawIconGlobe, DrawIconPlus
    };

    const float catRounding = 18.0f;
    const float catHeadH = 48.0f;
    // Filas visibles con estructura de tarjetas oscuras (la logica de
    // toggles, subconfigs y conteos sigue intacta).
    static const bool kCatRowsHidden = false;
    const float catRowH = 42.0f;
    const float catWidth = 285.0f;

    ImFont* nameFont = TitleFont() ? TitleFont() : BoldFont();

    // Keep-out de las barras (navbar / barra superior) y colision entre listas.
    const BarKeepOut ko = ComputeBarKeepOut(disp);
    {
      WindowState* winPtrs[6] = { &g_winClickGUI, &g_winMovement, &g_winPlayer,
                                 &g_winRender, &g_winWorld, &g_winMisc };
      int catIds[6] = { 0, 1, 2, 3, 4, 5 };
      // Listas en mantenimiento: apagadas SIEMPRE y ANTES de calcular la
      // colision. Si el config las tenia abiertas, con el plegado previo
      // todavia activo, se cerrarian y la lista que tuvieran debajo se quedaria
      // plegada sin nada encima (el bug que motivo desactivarlas).
      for (int ci = 0; ci < 6; ci++) {
        if (!CatMaintenance(catIds[ci])) continue;
        WindowState& wOff = *winPtrs[ci];
        wOff.open = false;
        wOff.minimized = false;
        wOff.hideRows = 0.0f;
        if (g_dragWin == &wOff) g_dragWin = nullptr;
      }
      UpdateListCollisions(winPtrs, catIds, 6, dtCat);
      // Al soltar el raton el arrastre termina y todas las listas se despliegan.
      // El sondeo del SO entra como condicion: si el WM_LBUTTONUP se ha perdido
      // (overlay que subclasea la ventana, soltar el boton fuera de ella, un
      // Alt+Tab en pleno arrastre) ImGui se queda con el boton pulsado y, con el
      // arrastre vivo, la lista que quede debajo NO vuelve a desplegar sus
      // modulos nunca: se queda plegada para siempre.
      const bool dragHeld = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
      if (g_dragWin && (!ImGui::IsMouseDown(0) || !dragHeld || !g_dragWin->open)) {
        g_dragWin = nullptr;
      }
      // Diagnostico (Util/Diag.h): retrato del raton y de las 6 listas para el
      // log. Es lo unico que permite ver desde fuera si el plegado oscila.
      int dragCat = -1;
      for (int ci = 0; ci < 6; ci++) {
        if (g_dragWin == winPtrs[ci]) dragCat = catIds[ci];
      }
      for (int ci = 0; ci < 6; ci++) {
        WindowState& wc = *winPtrs[ci];
        Diag::MarkList(catIds[ci], wc.open, wc.pos.x, wc.pos.y, wc.size.y, wc.fullH,
                       wc.hideRows, g_dragWin == &wc);
      }
      Diag::MarkMenu(s.menuOpen, dragCat, ImGui::IsMouseDown(0), dragHeld);
    }

    for (int ci = 0; ci < 6 && !s.moduleManager; ci++) {
      WindowState& w = *cats[ci].w;
      const int cat = cats[ci].cat;
      // Mantenimiento: el panel no existe. El estado ya se ha apagado arriba
      // (antes de UpdateListCollisions) y aqui solo se salta el dibujado, asi
      // que tampoco puede dejar plegada a ninguna otra lista.
      if (CatMaintenance(cat)) continue;
      // Fundido de entrada/salida por panel (llega incluso si ya esta cerrado,
      // para que el cierre tambien se anime). Rapido: desplegar/ocultar debe
      // sentirse inmediato.
      const float appear = EaseAppear(std::string("cat_") + std::to_string(cat), w.open, dtCat, 22.0f, 28.0f);
      if (!w.open && appear <= 0.002f) continue;

      int idxs[128]; int n = 0;
      for (int i = 0; i < totalMods; i++) {
        if (allModules[i].cat == cat) idxs[n++] = i;
      }
      if (n == 0) continue;

      // ---- Paginacion (opcional): a partir de kCatPageSize modulos la lista se
      //      corta y el resto vive en las paginas siguientes. Con la paginacion
      //      apagada, `pages` es 1 y todo esto se reduce al comportamiento de
      //      siempre (misma tanda, sin pie).
      const bool paged = s.catPagination && n > kCatPageSize;
      const int pages = paged ? (n + kCatPageSize - 1) / kCatPageSize : 1;
      if (s_catPage[cat] > pages - 1) s_catPage[cat] = pages - 1;
      if (s_catPage[cat] < 0) s_catPage[cat] = 0;
      const int page = s_catPage[cat];
      const int first = page * kCatPageSize;
      const int last = (std::min)(n, first + kCatPageSize);
      const float pagerH = paged ? kCatPagerH : 0.0f;

      w.pos.x = (std::max)(12.0f, (std::min)(disp.x - 12.0f - catWidth, w.pos.x));
      w.pos.y = (std::max)(ko.top, w.pos.y);
      w.size.x = catWidth;
      float contentH = 6.0f;
      for (int ci2 = first; ci2 < last; ci2++) {
        const int midx = idxs[ci2];
        const auto& cm = allModules[midx];
        const float bodyFull = GetModuleSubconfigHeight(cm.id, midx);
        contentH += catRowH + (bodyFull + 6.0f) * s_catExpandAnim[midx];
      }
      const float fullH = catHeadH + contentH + 12.0f + pagerH;
      // Altura maxima hasta el NAVBAR (no hasta el borde de la pantalla): el
      // dock es HUD fijo y las filas nunca pueden pasar por debajo de el.
      const float maxAvailH = (std::max)(160.0f, ko.bottom - w.pos.y);
      // "rowsA" = 1 con las filas visibles, 0 plegada por COLISION con la lista
      // que se esta arrastrando. La altura acompana al progreso, asi el plegado
      // es continuo (no un salto) y el encabezado nunca se mueve.
      const float rowsA = 1.0f - w.hideRows;
      const float fullTarget = (s_catCollapsed[cat] || kCatRowsHidden)
                                   ? catHeadH : (std::min)(fullH, maxAvailH);
      // Se publica el alto DESPLEGADO: `UpdateListCollisions` (que corre antes
      // que este bucle, un frame por detras) mide la colision contra el, no
      // contra la altura animada, para que el plegado no se realimente.
      w.fullH = fullTarget;
      const float targetH = catHeadH + (fullTarget - catHeadH) * rowsA;
      {
        const float dh = targetH - w.size.y;
        const float step = dtCat * 1800.0f;
        w.size.y += (std::max)(-step, (std::min)(step, dh));
        if (fabsf(targetH - w.size.y) < 0.5f) w.size.y = targetH;
      }
      // La Y se ancla al area libre con el alto REAL ya animado: la lista no
      // puede invadir la barra superior ni el navbar.
      ClampWinToBars(w, disp, ko, w.size.y);

      // Deslizamiento vertical sutil mientras el panel aparece/desaparece.
      const float catSlide = (1.0f - Smooth01(appear)) * 10.0f;
      ImGui::SetNextWindowPos(ImVec2(w.pos.x, w.pos.y + catSlide));
      ImGui::SetNextWindowSize(ImVec2(w.size.x, w.size.y));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, catRounding);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
      ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
      ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
      ImGuiWindowFlags cf = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground;

      char winId[48];
      snprintf(winId, sizeof(winId), "##cat_%d", cat);
      if (ImGui::Begin(winId, &w.open, cf)) {
        ImDrawList* d = ImGui::GetWindowDrawList();
        const int vertexStart = d->VtxBuffer.Size;   // marca para el fundido
        // Durante la aparicion/cierre el panel no captura clics.
        const bool interactive = appear >= 0.999f;
        if (!interactive) ImGui::BeginDisabled(true);
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ws = ImGui::GetWindowSize();
        const ImVec2 wmax(wp.x + ws.x, wp.y + ws.y);
        // Fase 1: panel oscuro solido (sin vidrio). Mismo lenguaje que el
        // encabezado/navbar: relleno opaco + contorno fino. La sombra va al
        // draw list de fondo para que no la recorte la ventana.
        if (!kCatRowsHidden) {
          const float pFade = appear * menuFade;
          if (pFade > 0.005f) {
            Visual::OuterGlow(ImGui::GetBackgroundDrawList(), wp, wmax, 11.0f,
                              FadeCol(C32(0, 0, 0, 158), pFade), 1.0f, 10.0f);
          }
          d->AddRectFilled(wp, wmax, C32(8, 8, 8, 189), catRounding);
        }

        // Cabecera: dot de estado + titulo + contador + chevron.
        const float headH = (std::min)(catHeadH, ws.y);
        ImGui::SetCursorScreenPos(wp);
        ImGui::PushID(100 + cat);
        ImGui::InvisibleButton("##cat_head", ImVec2(ws.x, headH));
        const bool headHov = ImGui::IsItemHovered();
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0, 2.0f)) {
          s_catDragging[cat] = true;
          // Esta es la lista que se esta moviendo: la colision la detecta
          // UpdateListCollisions y pliega las demas (nunca esta).
          g_dragWin = &w;
          ImVec2 delta = ImGui::GetMouseDragDelta(0);
          ImGui::ResetMouseDragDelta(0);
          w.pos.x += delta.x;
          w.pos.y += delta.y;
          // Los topes se aplican DURANTE el arrastre: la lista no puede pasar
          // por encima de la barra superior ni del navbar (HUD fijo).
          ClampWinToBars(w, disp, ko, w.size.y);
        } else if (ImGui::IsItemDeactivated()) {
          if (s_catDragging[cat]) s_catDragging[cat] = false;
          else if (headHov) s_catCollapsed[cat] = !s_catCollapsed[cat];
        }
        ImGui::PopID();

        // (El conteo act/total ya no se muestra: solo el nombre.)

        // Cabecera estilo boton del teclado: shell oscura con contorno +
        // boton rojo insetado con titulo y watermark. No interactua.
        {
          ImVec2 h0(wp.x, wp.y);
          ImVec2 h1(wp.x + ws.x, wp.y + headH);
          // Shell (mismo contorno que el panel: esquinas alineadas).
          {
            ImDrawList* cbg = ImGui::GetBackgroundDrawList();
            const float hFade = appear * menuFade;
            Visual::OuterGlow(cbg, h0, h1, 11.0f, FadeCol(C32(0, 0, 0, 158), hFade), 1.0f, 10.0f);
          }
          // Relleno oscuro solido (sin vidrio esmerilado ni sampleo del telon).
          d->AddRectFilled(h0, h1, C32(8, 8, 8, 205), catRounding);
          d->AddRect(h0, h1, C32(255, 255, 255, 18), catRounding, 1.0f, 0);
          {
            const float hcut = Visual::BevelCut(catRounding);
            d->AddLine(ImVec2(h0.x + hcut, h0.y + 0.5f), ImVec2(h1.x - hcut, h0.y + 0.5f),
                       C32(255, 255, 255, 6), 1.0f);
          }

          // Boton rojo insetado (pad 5 + 6px, como el teclado).
          const ImVec2 rb0(h0.x + 5.0f, h0.y + 6.0f);
          const ImVec2 rb1(h1.x - 5.0f, h0.y + 6.0f + 36.0f);
          DrawRedNavItem(d, rb0, rb1, 0.0f, 1.0f);

          // Watermark recortado por el boton: 56px que desbordan arriba y
          // abajo y se cortan en el filo (clip al rect del boton). El icono va
          // GIRADO unos grados a la derecha (antes se inclinaba con cizallado).
          {
            const ImVec2 wmC(rb1.x - 38.0f, (rb0.y + rb1.y) * 0.5f);
            d->PushClipRect(rb0, rb1, true);
            if (g_iconFont) {
              DrawFontIcon(d, g_iconFont, kCatFa[cat], wmC, 52.0f,
                           C32(255, 255, 255, 100), ICON_ROT_MARK);
            } else {
              kCatFb[cat](d, wmC, 40.0f, C32(255, 255, 255, 100));
            }
            d->PopClipRect();
          }

          // Nombre en Changa One italic 26px con letter-spacing 0.5px,
          // centrado en el boton, blanco con outline negro grueso.
          ImFont* headFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : nameFont);
          if (headFont) ImGui::PushFont(headFont);
          {
            std::string up = cats[ci].title;
            for (char& ch : up) ch = (char)toupper((unsigned char)ch);
            const float tw = CalcTrackedWidth(up.c_str(), 0.5f);
            const float ty = rb0.y + (rb1.y - rb0.y - ImGui::GetTextLineHeight()) * 0.5f;
            DrawTrackedOutlinedText(d, ImVec2(rb0.x + (rb1.x - rb0.x - tw) * 0.5f, ty), up.c_str(),
                                    C32(255, 255, 255, 255), C32(10, 4, 6, 230), 2, 0.5f);
          }
          if (headFont) ImGui::PopFont();
        }

        // Filas cebra y subconfigs con scroll fluido (sin scrollbar visible).
        // `rowsA` llega a 0 cuando otra lista arrastrada tapa esta: las filas se
        // funden y el panel se queda solo con su encabezado.
        if (!kCatRowsHidden && !s_catCollapsed[cat] && ws.y > headH + 8.0f && rowsA > 0.01f) {
          const float childH = (std::max)(10.0f, ws.y - headH - 4.0f - pagerH);
          ImGui::SetCursorScreenPos(ImVec2(wp.x + 2.0f, wp.y + headH + 2.0f));

          ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));

          char childId[48];
          snprintf(childId, sizeof(childId), "##cat_scroll_%d", cat);
          // ImGuiWindowFlags_NoScrollbar oculta la barra visual, pero el scroll con rueda de ratón funciona al desbordar
          ImGuiWindowFlags cfChild = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar;
          if (ImGui::BeginChild(childId, ImVec2(ws.x - 4.0f, childH), false, cfChild)) {
            ImDrawList* cd = ImGui::GetWindowDrawList();
            // La pagina nueva entra DESDE ARRIBA: si el contenido desborda no
            // hereda el scroll de la pagina anterior.
            if (s_catPageScrollTop[cat]) {
              s_catPageScrollTop[cat] = false;
              ImGui::SetScrollY(0.0f);
            }
            const int rowsV0 = cd->VtxBuffer.Size;   // marca para el plegado por colision
            const float childW = ws.x - 12.0f;
            const float rowStartX = ImGui::GetCursorScreenPos().x;

            for (int k = first; k < last; k++) {
              const int idx = idxs[k];
              auto& m = allModules[idx];
              const bool expanded = s_catExpanded[idx];

              const float tgtE = expanded ? 1.0f : 0.0f;
              const float stepE = dtCat * 18.0f;
              s_catExpandAnim[idx] += (std::max)(-stepE, (std::min)(stepE, tgtE - s_catExpandAnim[idx]));
              const float eA = (std::max)(0.0f, (std::min)(1.0f, s_catExpandAnim[idx]));
              const float expE = eA * eA * (3.0f - 2.0f * eA);

              const float bodyFull = GetModuleSubconfigHeight(m.id, idx);
              const float bodyH = bodyFull * expE;

              ImVec2 rp = ImGui::GetCursorScreenPos();
              rp.x = rowStartX + 2.0f;

              // Botón de fila
              char rowBtnId[48];
              snprintf(rowBtnId, sizeof(rowBtnId), "##cat_row_%d", idx);
              ImGui::InvisibleButton(rowBtnId, ImVec2(childW, catRowH));
              const bool hov = ImGui::IsItemHovered();
              const bool chevHov = hov && ImGui::GetIO().MousePos.x >= rp.x + childW - 44.0f;
              // Clicks capturados en la fila (sin toggle: el clic alterna el modulo,
              // el chevron despliega su subconfig).
              const bool rowClicked = ImGui::IsItemClicked(0);
              const bool rowRClicked = hov && ImGui::IsMouseClicked(1);
              const bool on = *(m.pEnabled);

              const float want = hov ? 1.0f : 0.0f;
              const float spw = (want > s_catHover[idx]) ? dtCat * 14.0f : dtCat * 10.0f;
              s_catHover[idx] += (std::max)(-spw, (std::min)(spw, want - s_catHover[idx]));
              // La cascada de entrada usa la posicion DENTRO de la pagina: cada
              // tanda nueva entra escalonada desde su primera fila.
              const float rowA = (std::max)(0.0f, (std::min)(1.0f, s_catOpenT * 1.8f - (float)(cat * 4 + (k - first)) * 0.02f));
              const float rowE = rowA * rowA * (3.0f - 2.0f * rowA);
              const float ht = s_catHover[idx] * rowE;
              s_catPulse[idx] = (std::max)(0.0f, s_catPulse[idx] - dtCat * 2.1f);

              // Fila: off = tarjeta oscura; on = .nav-item rojo del navbar en
              // hover (mismo brillo, halo y filo). Sin toggle.
              const ImVec2 card0(rp.x + 2.0f, rp.y + 3.0f);
              const ImVec2 card1(rp.x + childW - 2.0f, rp.y + catRowH - 3.0f);
              if (on) {
                DrawRedNavItem(cd, card0, card1, 1.0f, rowE);
              } else {
                cd->AddRectFilled(card0, card1, C32(26, 28, 34, (int)(235 * rowE)), 7.0f);
                cd->AddRect(card0, card1,
                            C32(255, 255, 255, (int)((26 + 16 * ht) * rowE)), 7.0f, 1.0f, 0);
              }

              if (s_catPulse[idx] > 0.01f) {
                const float pl = s_catPulse[idx] * s_catPulse[idx];
                const float ex = 2.5f * pl;
                cd->AddRect(ImVec2(card0.x - ex, card0.y - ex), ImVec2(card1.x + ex, card1.y + ex),
                            on ? C32(255, 255, 255, (int)(120 * pl * rowE))
                               : Visual::Accent(g_visualTheme, 0.55f * pl * rowE),
                            7.0f + ex, 1.0f + 1.3f * pl, 0);
              }

              if (ht > 0.01f) {
                cd->AddRectFilled(card0, card1, C32(255, 255, 255, (int)((on ? 18 : 10) * ht)), 7.0f);
              }

              // Mini icono de categoria a la izquierda (como la referencia).
              {
                const ImVec2 mic(rp.x + 17.0f, rp.y + catRowH * 0.5f);
                const ImU32 micCol = on ? C32(255, 255, 255, (int)(255 * rowE))
                                        : C32(120, 126, 136, (int)(255 * rowE));
                if (g_iconFont) {
                  DrawFontIcon(cd, g_iconFont, kCatFa[cat], mic, 15.0f, micCol, 0.0f);
                } else {
                  kCatFb[cat](cd, mic, 13.0f, micCol);
                }
              }

              if (nameFont) ImGui::PushFont(nameFont);
              const ImVec2 np(rp.x + 38.0f, rp.y + (catRowH - 15.0f) * 0.5f);
              cd->AddText(ImVec2(np.x, np.y + 1.0f), C32(0, 0, 0, (int)(120 * rowE)), m.name.c_str());
              cd->AddText(np, on ? C32(255, 255, 255, (int)(255 * rowE))
                                 : C32(176, 182, 190, (int)(255 * rowE)), m.name.c_str());
              if (nameFont) ImGui::PopFont();

              // Chip de keybind inline en la fila del módulo
              if (m.pKey && *(m.pKey) != 0) {
                std::string kStr = KeyToStr(*(m.pKey), m.id);
                if (g_smallFont) ImGui::PushFont(g_smallFont);
                ImVec2 kSz = ImGui::CalcTextSize(kStr.c_str());
                const float chipW = kSz.x + 10.0f;
                const float chipX = rp.x + childW - 34.0f - chipW;
                const float chipY = rp.y + (catRowH - 18.0f) * 0.5f;
                ImVec2 kp0(chipX, chipY), kp1(chipX + chipW, chipY + 18.0f);
                cd->AddRectFilled(kp0, kp1, on ? C32(8, 8, 10, (int)(150 * rowE)) : C32(255, 255, 255, (int)(12 * rowE)), 4.0f);
                cd->AddRect(kp0, kp1, on ? C32(255, 255, 255, (int)(90 * rowE)) : C32(255, 255, 255, (int)(24 * rowE)), 4.0f, 1.0f, 0);
                cd->AddText(ImVec2(kp0.x + 5.0f, kp0.y + 1.5f), on ? C32(255, 255, 255, (int)(255 * rowE)) : C32(140, 148, 160, (int)(255 * rowE)), kStr.c_str());
                if (g_smallFont) ImGui::PopFont();
              }

              // Chevron: unico control de la derecha (despliega la subconfig).
              DrawIconRowChevron(cd, ImVec2(rp.x + childW - 18.0f + 2.0f * ht, rp.y + catRowH * 0.5f), 12.0f,
                                 C32(255, 255, 255, (int)((90 + 120 * ht) * rowE)),
                                 expanded || chevHov);

              // Resolucion del clic en fila: chevron despliega, resto alterna.
              if (rowClicked) {
                if (chevHov) {
                  s_catExpanded[idx] = !s_catExpanded[idx];
                  Sound::Play(s_catExpanded[idx] ? Sound::Kind::Open : Sound::Kind::Close);
                } else {
                  *(m.pEnabled) = !*(m.pEnabled);
                  s_catPulse[idx] = 1.0f;
                  Sound::Play(Sound::Kind::Toggle);
                  HUD::Notify(m.name, *(m.pEnabled) ? T("Módulo activado") : T("Módulo desactivado"), 2.0f,
                              *(m.pEnabled) ? HUD::ToastKind::Enabled : HUD::ToastKind::Disabled);
                }
              }
              if (rowRClicked) {
                s_catExpanded[idx] = !s_catExpanded[idx];
                Sound::Play(s_catExpanded[idx] ? Sound::Kind::Open : Sound::Kind::Close);
              }

              // Tooltip de descripción en hover sobre la fila con estilo Liquid Glass
              if (hov && !expanded && !m.desc.empty()) {
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 6));
                ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_PopupBg, C32(12, 16, 24, 240));
                ImGui::PushStyleColor(ImGuiCol_Border, C32(255, 255, 255, 36));
                if (ImGui::BeginTooltip()) {
                  ImDrawList* td = ImGui::GetWindowDrawList();
                  ImVec2 tp0 = ImGui::GetWindowPos();
                  td->AddLine(ImVec2(tp0.x + 4.0f, tp0.y + 0.5f), ImVec2(tp0.x + ImGui::GetWindowSize().x - 4.0f, tp0.y + 0.5f),
                              C32(255, 255, 255, 95), 1.0f);
                  if (g_smallFont) ImGui::PushFont(g_smallFont);
                  // El texto del tooltip NO puede ser blanco fijo: en modo claro
                  // el fondo del tooltip tambien se aclara y quedaria invisible.
                  ImGui::TextColored(
                      ImGui::ColorConvertU32ToFloat4(
                          Visual::Pick(IM_COL32(242, 245, 249, 255), IM_COL32(28, 32, 38, 255))),
                      "%s", m.desc.c_str());
                  if (g_smallFont) ImGui::PopFont();
                  ImGui::EndTooltip();
                }
                ImGui::PopStyleColor(2);
                ImGui::PopStyleVar(3);
              }

              // Subconfig desplegable estilo tarjeta limpia
              if (bodyH > 1.0f) {
                const ImVec2 b0(rowStartX + 2.0f, rp.y + catRowH);
                const float cardW = childW - 4.0f;
                cd->PushClipRect(ImVec2(b0.x, b0.y), ImVec2(b0.x + cardW, b0.y + bodyH), true);

                cd->AddRectFilled(ImVec2(b0.x, b0.y), ImVec2(b0.x + cardW, b0.y + bodyH),
                                 C32(12, 13, 16, (int)(240 * rowE * expE)), 10.0f);
                cd->AddRect(ImVec2(b0.x, b0.y), ImVec2(b0.x + cardW, b0.y + bodyH),
                           C32(58, 60, 66, (int)(205 * rowE * expE)), 10.0f, 1.0f, 0);
                // Filo de luz superior: arranca dentro del arco de 10px para no
                // dibujar un escalon cuadrado sobre las esquinas redondeadas.
                const float cardEdge = Visual::BevelCut(10.0f);
                cd->AddRectFilled(ImVec2(b0.x + cardEdge, b0.y),
                                 ImVec2(b0.x + cardW - cardEdge, b0.y + (std::min)(bodyH, 1.4f)),
                                 C32(255, 255, 255, (int)(16 * rowE * expE)));

                const float subPadX = 10.0f;
                const float itemW = cardW - subPadX * 2.0f;
                ImGui::SetCursorScreenPos(ImVec2(b0.x + subPadX, b0.y + 8.0f));
                const float indentAmount = (b0.x + subPadX) - ImGui::GetWindowPos().x;
                ImGui::Indent(indentAmount);
                ImGui::PushItemWidth(itemW);
                RenderModuleSubconfig(m, s, idx);
                ImGui::PopItemWidth();
                ImGui::Unindent(indentAmount);

                cd->PopClipRect();
                ImGui::SetCursorScreenPos(ImVec2(rowStartX, b0.y + bodyH + 4.0f));
              } else {
                ImGui::SetCursorScreenPos(ImVec2(rowStartX, rp.y + catRowH + 2.0f));
              }
            }

            ImGui::Dummy(ImVec2(childW, 8.0f));
            // Plegado por colision: las filas se funden con el progreso.
            FadeVertsFrom(cd, rowsV0, rowsA);
            // Cambio de pagina: la tanda nueva ENTRA deslizando desde el lado por
            // el que se ha cambiado y se asienta en ~0.25 s (se actualiza una vez
            // por lista y frame, no por fila).
            {
              const float pa = s_catPageAnim[cat];
              if (pa > 0.001f) {
                const float pe = pa * pa * (3.0f - 2.0f * pa);
                SlideVertsFromX(cd, rowsV0, (float)s_catPageDir[cat] * 26.0f * pe);
                FadeVertsFrom(cd, rowsV0, 1.0f - 0.80f * pe);
              }
              s_catPageAnim[cat] = (std::max)(0.0f, pa - dtCat * 4.0f);
            }
          }
          ImGui::EndChild();
          ImGui::PopStyleVar(1);

          // ---- Pie de paginacion: pegado al borde inferior del panel, siempre
          //      visible (no vive dentro de la zona con scroll). Se dibuja DESPUES
          //      de las filas y antes del contorno del panel.
          if (paged) {
            const float gy0 = wp.y + headH + 2.0f + childH + 2.0f;
            const ImVec2 g0(wp.x + 9.0f, gy0);
            const ImVec2 g1(wmax.x - 9.0f, gy0 + kCatPagerH - 6.0f);
            const int pdir = DrawCatPager(d, cat, g0, g1, page, pages, rowsA);
            if (pdir != 0) {
              s_catPage[cat] = page + pdir;
              s_catPageDir[cat] = pdir;
              s_catPageAnim[cat] = 1.0f;
              s_catPageScrollTop[cat] = true;
              // Sonido direccional: la pagina siguiente sube, la anterior baja.
              Sound::Play(pdir > 0 ? Sound::Kind::Open : Sound::Kind::Close);
            }
          }
        }

        // Fase 2: borde + halo por encima del contenido (esquinas intactas).
        // Fase 2: contorno del panel oscuro (mismo que el encabezado/navbar:
        // un solo filo fino, sin rim de vidrio ni sheen especular).
        if (!kCatRowsHidden) {
          d->AddRect(wp, wmax, C32(255, 255, 255, 22), catRounding, 1.0f, 0);
          // Outline oscuro del desplegado (un punto mas claro que el fondo).
          d->AddRect(wp, wmax, C32(58, 60, 66, 210), catRounding, 1.5f, 0);
        }
        if (!interactive) ImGui::EndDisabled();
        // Fundido del panel completo tras dibujar borde y halo.
        FadeVertsFrom(d, vertexStart, appear);
      }
      ImGui::End();
      ImGui::PopStyleColor(2);
      ImGui::PopStyleVar(3);
    }

    SetMenuRect(g_winClickGUI.pos, g_winClickGUI.size);
  }

  // -------------------------------------------------------------------------
  // 6d. MODULE MANAGER (gestor central de modulos). Sustituye a las listas
  //     desplegables cuando `Settings::moduleManager` esta activo (las listas ni
  //     se crean) y absorbe el buscador (CTRL+F) y el modal de Keybinds. Se
  //     dibuja DESPUES de las listas y de sus subconfigs, antes de los modales.
  // -------------------------------------------------------------------------
  // El rect de acogida del gestor solo vale para el frame en que se PINTA: si el
  // gestor no se dibuja (cerrado, o en su fundido de salida) las herramientas no
  // deben usar un rect viejo y dibujarse sobre un menu que ya no esta.
  s_mmHostReady = false;
  if (g_showModuleManager || AppearAnim("modmgr") > 0.001f) {
    DrawModuleManager(s, disp, bgDraw, dt, allModules);
  }

  // -------------------------------------------------------------------------
  // PERFIL: popover de cuenta anclado encima del navbar. Se dibuja al final
  // (como el gestor de modulos) para quedar por encima de la barra.
  // -------------------------------------------------------------------------

  // -------------------------------------------------------------------------
  // 7. KEYBINDS: modal unico, SIN vidrio. Rediseño 2026-09-18 con el lenguaje
  //    del navbar y de las listas desplegables (placa oscura solida + outline
  //    gris oscuro, cabecera = encabezado de lista, controles tipo subconfig).
  //    El contorno se pinta al FINAL (paso 7) para que los rellenos no se lo
  //    coman en las esquinas.
  // -------------------------------------------------------------------------
  // ACOGIDA: el gestor puede hospedar TODO el modal dentro de su tarjeta de
  // contenido (Keybinds pasa a ser una pagina, no un modal aparte). Sin gestor,
  // el camino clasico queda intacto.
  const bool kbHosted = (g_showModuleManager && s_mmPage == MmPageKeybinds && s_mmHostReady);
  if (kbHosted || g_showKeybindsModal || AppearAnim("keybindsmgr") > 0.001f) {
    const float dtKb = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
    const float ke = kbHosted
                         ? 1.0f
                         : Smooth01(EaseAppear("keybindsmgr", g_showKeybindsModal, dtKb, 6.0f, 9.0f));

    // ---- Telon (scrim): SOLO sin acoger. Oscurece todo lo demas y el clic
    //      fuera cierra y restaura las ventanas previas.
    if (!kbHosted) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(disp);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    if (ImGui::Begin("##kb_scrim", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus)) {
      ImDrawList* sd = ImGui::GetWindowDrawList();
      sd->AddRectFilled(ImVec2(0, 0), disp, IM_COL32(6, 9, 13, (int)(135 * ke)));
      // Sombra suave en el telón (fuera del clip del modal para que las esquinas sean 100% redondeadas sin artefactos)
      const float mW_s = (std::min)(940.0f, disp.x - 80.0f);
      const float mH_s = (std::min)(590.0f, disp.y - 90.0f);
      ImVec2 mPos_s((disp.x - mW_s) * 0.5f, (disp.y - mH_s) * 0.5f + (1.0f - ke) * 20.0f);
      sd->AddRectFilled(ImVec2(mPos_s.x, mPos_s.y + 3.0f), ImVec2(mPos_s.x + mW_s, mPos_s.y + mH_s + 6.0f), C32(0, 0, 0, (int)(45 * ke)), 18.0f);
      if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered()) {
        g_showKeybindsModal = false;
        RestoreSavedOpenState();
      }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    }   // (fin del telon: solo sin acoger)

    // ---- Modal principal (o PAGINA acogida dentro del gestor) ----
    const float mW = kbHosted ? s_mmHostSize.x : (std::min)(940.0f, disp.x - 80.0f);
    const float mH = kbHosted ? s_mmHostSize.y : (std::min)(590.0f, disp.y - 90.0f);
    const ImVec2 mPos = kbHosted ? s_mmHostPos
                                 : ImVec2((disp.x - mW) * 0.5f,
                                          (disp.y - mH) * 0.5f + (1.0f - ke) * 20.0f);
    ImGui::SetNextWindowPos(mPos);
    ImGui::SetNextWindowSize(ImVec2(mW, mH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 18.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    if (ImGui::Begin("##keybinds_modal", &g_showKeybindsModal,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground)) {
      ImDrawList* d = ImGui::GetWindowDrawList();
      const int kbVertexStart = d->VtxBuffer.Size;
      if (ke < 0.999f) ImGui::BeginDisabled(true);
      ImVec2 p0 = ImGui::GetWindowPos();
      ImVec2 p1(p0.x + mW, p0.y + mH);

      // ---------- 0. Superficie solida ----------
      // Sin liquid glass: ni backdrop, ni tinte esmerilado, ni sheen especular.
      // Solo una placa oscura con el contorno de las listas desplegables.
      // Sin liquid glass: ni backdrop, ni tinte esmerilado, ni sheen especular.
      // Solo una placa oscura con el contorno de las listas desplegables. Con el
      // gestor acogiendo la pagina no hay placa: la pone su tarjeta.
      const float kbRound = kbHosted ? 10.0f : 18.0f;
      if (!kbHosted) {
        Visual::OuterGlow(ImGui::GetBackgroundDrawList(), p0, p1, 14.0f,
                          FadeCol(C32(0, 0, 0, 158), ke), 1.0f, 12.0f);
        d->AddRectFilled(p0, p1, C32(8, 8, 8, 214), kbRound);
      }
      // (El contorno blanco + outline gris oscuro se dibuja al final, despues de
      //  cabecera, sidebar y tabla: si se pintara ahora, los rellenos de encima
      //  se comerian el filo por el antialias de las esquinas.)

      const float kHeadH = 48.0f;
      const float kSideW = 180.0f;
      const float kFootH = 46.0f;
      const ImU32 TXT = C32(255, 255, 255, 255);
      const ImU32 SUB = C32(166, 172, 182, 255);
      const ImU32 DIM = C32(110, 116, 124, 255);
      const ImU32 MUTED = C32(122, 128, 138, 255);
      const ImU32 LINE_COL = C32(255, 255, 255, 16);

      // ---------- 1. Cabecera ----------
      // Mismo encabezado que las listas desplegables: shell oscuro + boton rojo
      // insetado con el titulo (Changa One italic, tracking + outline) y el
      // watermark de llave recortado por el boton. Sin minimizar ni cerrar: el
      // boton se extiende a todo el ancho y el modal sale con ESC o clic fuera.
      {
        const ImVec2 h0(p0.x, p0.y);
        const ImVec2 h1(p1.x, p0.y + kHeadH);
        d->AddRectFilled(h0, h1, C32(8, 8, 8, 205), kbRound, ImDrawFlags_RoundCornersTop);

        // Boton rojo insetado (pad 5 + 6) a todo el ancho del modal.
        const ImVec2 rb0(h0.x + 5.0f, h0.y + 6.0f);
        const ImVec2 rb1(h1.x - 5.0f, h0.y + 6.0f + 36.0f);
        DrawRedNavItem(d, rb0, rb1, 0.0f, 1.0f);

        // Watermark FA (llave: este modal es de keybinds), GIRADO a la derecha.
        {
          const ImVec2 wmC(rb1.x - 34.0f, (rb0.y + rb1.y) * 0.5f);
          d->PushClipRect(rb0, rb1, true);
          if (g_iconFont) {
            DrawFontIcon(d, g_iconFont, (ImWchar)0xf084, wmC, 46.0f, C32(255, 255, 255, 96), ICON_ROT_MARK);
          } else {
            DrawIconKey(d, wmC, 38.0f, C32(255, 255, 255, 96));
          }
          d->PopClipRect();
        }

        // Titulo centrado en el boton rojo.
        ImFont* kbHeadFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : g_titleFont);
        if (kbHeadFont) ImGui::PushFont(kbHeadFont);
        {
          const char* up = "KEYBINDS";
          const float tw = CalcTrackedWidth(up, 0.5f);
          const float ty = rb0.y + (rb1.y - rb0.y - ImGui::GetTextLineHeight()) * 0.5f;
          DrawTrackedOutlinedText(d, ImVec2(rb0.x + (rb1.x - rb0.x - tw) * 0.5f, ty), up,
                                  C32(255, 255, 255, 255), C32(10, 4, 6, 230), 2, 0.5f);
        }
        if (kbHeadFont) ImGui::PopFont();

        // Sin controles de ventana: el encabezado queda solo con el titulo.
        d->AddLine(ImVec2(p0.x, p0.y + kHeadH), ImVec2(p1.x, p0.y + kHeadH), LINE_COL, 1.0f);
      }
      // ---------- 2. Sidebar (CONTROLS / HELP) ----------
      // Estructura identica, controles con el lenguaje nuevo: el activo es el
      // .nav-item rojo del navbar en hover; el resto, tarjetas oscuras.
      {
        const float sx0 = p0.x, sy0 = p0.y + kHeadH;
        const float sx1 = p0.x + kSideW;
        d->AddLine(ImVec2(sx1, sy0), ImVec2(sx1, p1.y - kFootH), LINE_COL, 1.0f);

        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(sx0 + 18.0f, sy0 + 16.0f), DIM, "CONTROLS");
        if (g_smallFont) ImGui::PopFont();

        // Watermark de cada fila de CONTROLS: el icono va al lado DERECHO,
        // GIRADO unos grados a la DERECHA (positivo = horario) y mas grande que
        // la fila, de modo que se sale de su encuadre y se recorta, exactamente
        // igual que el watermark del encabezado del modal y el de las listas.
        auto kbSideGlyph = [&](ImVec2 rb0, ImVec2 rb1, ImWchar fa,
                               void (*fb)(ImDrawList*, ImVec2, float, ImU32), ImU32 col) {
          const ImVec2 wc(rb1.x - 26.0f, (rb0.y + rb1.y) * 0.5f);
          d->PushClipRect(rb0, rb1, true);
          if (g_iconFont) {
            DrawFontIcon(d, g_iconFont, fa, wc, 44.0f, col, ICON_ROT_MARK);
          } else if (fb) {
            fb(d, wc, 36.0f, col);
          }
          d->PopClipRect();
        };

        // Item 0: Keybinds (ACTIVO = rojo del navbar, texto a la izquierda).
        {
          ImVec2 r0(sx0 + 10.0f, sy0 + 34.0f), r1(sx1 - 10.0f, sy0 + 68.0f);
          DrawRedNavItem(d, r0, r1, 1.0f, 1.0f);
          kbSideGlyph(r0, r1, (ImWchar)0xf084, DrawIconKey, Visual::OnNav(IM_COL32(255, 255, 255, 115)));
          if (g_boldFont) ImGui::PushFont(g_boldFont);
          const ImVec2 ts = ImGui::CalcTextSize("Keybinds");
          const ImVec2 tp(r0.x + 18.0f, (r0.y + r1.y - ts.y) * 0.5f);
          d->AddText(ImVec2(tp.x, tp.y + 1.0f), C32(0, 0, 0, 130), "Keybinds");
          d->AddText(tp, Visual::OnNav(IM_COL32(255, 255, 255, 255)), "Keybinds");
          if (g_boldFont) ImGui::PopFont();
        }

        // Items 1-2: Profiles / Presets (tarjeta oscura; clic = Config Manager).
        const char* sideLabels[2] = { "Profiles", "Presets" };
        const ImWchar sideFa[2] = { (ImWchar)0xf007, (ImWchar)0xf0c9 };
        static void (*sideFb[2])(ImDrawList*, ImVec2, float, ImU32) = { DrawIconPlayer, DrawIconSort };
        for (int si = 0; si < 2; si++) {
          ImVec2 r0(sx0 + 10.0f, sy0 + 72.0f + (float)si * 34.0f);
          ImVec2 r1(sx1 - 10.0f, sy0 + 102.0f + (float)si * 34.0f);
          const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
          char kbsId[20];
          snprintf(kbsId, sizeof(kbsId), "kbside%d", si);
          if (hov) Sound::Hover(kbsId);
          d->AddRectFilled(r0, r1, hov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
          d->AddRect(r0, r1, hov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
          if (hov) d->AddRectFilled(r0, r1, C32(255, 255, 255, 10), 7.0f);
          kbSideGlyph(r0, r1, sideFa[si], sideFb[si],
                      C32(255, 255, 255, hov ? 122 : 66));
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          const ImVec2 ts = ImGui::CalcTextSize(sideLabels[si]);
          d->AddText(ImVec2(r0.x + 18.0f, (r0.y + r1.y - ts.y) * 0.5f),
                     hov ? SUB_LABEL_HOV : SUB_LABEL, sideLabels[si]);
          if (g_bodyFont) ImGui::PopFont();
          if (hov && ImGui::IsMouseClicked(0)) {
            if (kbHosted) {
              // ACOGIDA: el gestor cambia de pagina (los dos viven dentro de el).
              s_mmPage = MmPageConfigs;
              s_cfgSection = 0;
            } else {
              g_showKeybindsModal = false;
              g_showConfigManager = true;
              s_cfgSection = 0;
            }
            Sound::Play(Sound::Kind::Open);
          }
        }

        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(sx0 + 18.0f, sy0 + 165.0f), DIM, "HELP");
        d->AddText(ImVec2(sx0 + 18.0f, sy0 + 190.0f), SUB_MUTED,
                   "Select a module and\npress a key to assign\na bind.\n\nESC cancels the current\nbind or closes the menu.");
        if (g_smallFont) ImGui::PopFont();
      }
      // ---------- 3. Area principal (derecha) ----------
      const float mx0 = p0.x + kSideW + 24.0f;
      const float mx1 = p1.x - 24.0f;
      const float my0 = p0.y + kHeadH;

      // Fila de controles: restaurar + ayuda (izq), filtros + buscador (der).
      // Geometria del panel de filtros: se calcula aqui y se PINTA al final
      // (paso 6b) para quedar por encima de las filas de la tabla.
      ImVec2 kfBtn0(0.0f, 0.0f), kfBtn1(0.0f, 0.0f);
      float kfAlpha = 0.0f;
      // Nombres de categoria: los usan el filtro, la tabla y el buscador.
      const char* catNames[] = { "Combat", "Movement", "Player", T("Render"), "World", T("Misc") };
      {
        const float rW = 140.0f, rH = 28.0f;
        ImVec2 rb0(mx0, my0 + 16.0f), rb1(mx0 + rW, my0 + 16.0f + rH);
        const bool rHov = ImGui::IsMouseHoveringRect(rb0, rb1);
        d->AddRectFilled(rb0, rb1, rHov ? SUB_CARD_HOV : SUB_CARD, 8.0f);
        d->AddRect(rb0, rb1, rHov ? SUB_EDGE_HOV : SUB_EDGE, 8.0f, 1.0f, 0);
        // Icono: glifo FA GIRADO a la derecha y mas grande que el boton (se sale
        // de su encuadre y se recorta), igual que el watermark del encabezado
        // del modal y el de las listas desplegables.
        {
          const ImVec2 rc(rb0.x + 15.0f, (rb0.y + rb1.y) * 0.5f);
          const ImU32 icCol = rHov ? C32(255, 255, 255, 150) : C32(255, 255, 255, 92);
          d->PushClipRect(rb0, rb1, true);
          if (g_iconFont) {
            DrawFontIcon(d, g_iconFont, (ImWchar)0xf0e2, rc, 17.0f, icCol, ICON_ROT_MARK);
          } else {
            DrawIconReset(d, rc, 14.0f, icCol);
          }
          d->PopClipRect();
        }
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(rb0.x + 42.0f, (rb0.y + rb1.y) * 0.5f - 7.5f),
                   rHov ? SUB_LABEL_HOV : SUB_LABEL, "Restore defaults");
        d->AddText(ImVec2(rb1.x + 14.0f, (rb0.y + rb1.y) * 0.5f - 7.5f), MUTED,
                   "Click a key to reassign - ESC to cancel");
        if (g_smallFont) ImGui::PopFont();
        if (rHov) Sound::Hover("kbrestore");
        if (rHov && ImGui::IsMouseClicked(0)) {
          if (s.uiConfirmActions) {
            g_showResetConfirmModal = true;
            Sound::Play(Sound::Kind::Warn);
          } else {
            // Sin confirmacion (Theme Studio > Accesibilidad): se restaura ya.
            for (int mi = 0; mi < totalMods; mi++) *(allModules[mi].pKey) = 0;
            Config::Save(s);
            Sound::Play(Sound::Kind::Toggle);
            HUD::Notify(T("Keybinds restauradas"), T("Valores por defecto aplicados"), 2.5f,
                        HUD::ToastKind::Success);
          }
        }

        // Buscador: tarjeta oscura solida (sin vidrio) con el texto del hint
        // en gris apagado.
        const float sW = 200.0f;
        ImVec2 sbMin(mx1 - sW, my0 + 16.0f), sbMax(mx1, my0 + 16.0f + rH);
        d->AddRectFilled(sbMin, sbMax, SUB_CARD, 8.0f);
        d->AddRect(sbMin, sbMax, SUB_EDGE, 8.0f, 1.0f, 0);
        ImGui::SetCursorScreenPos(sbMin);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 5.0f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, C32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Border, C32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, TXT);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, SUB_MUTED);
        ImGui::PushItemWidth(sW);
        ImGui::InputTextWithHint("##kb_search_box", "Search modules...", s_keybindsSearch, sizeof(s_keybindsSearch));
        // Al cambiar la busqueda se vuelve a la primera pagina con su animacion.
        if (ImGui::IsItemEdited()) {
          g_keybindsPage = 1;
          s_keybindsPageAnim = 0.0f;
          s_keybindsPageDir = -1;
        }
        ImGui::PopItemWidth();
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(2);

        // ---- Boton de FILTROS: pegado al buscador, mismo alto y mismo filo.
        //      Muestra el resumen del filtro activo + chevron; el panel se abre
        //      justo debajo y se pinta al final para quedar sobre la tabla.
        const float fW = 132.0f, fGap = 8.0f;
        kfBtn0 = ImVec2(mx1 - sW - fGap - fW, my0 + 16.0f);
        kfBtn1 = ImVec2(mx1 - sW - fGap, my0 + 16.0f + rH);
        const bool fHov = ImGui::IsMouseHoveringRect(kfBtn0, kfBtn1);
        const int kfActive = (s_kbFilterCatMask == 0x3Fu ? 0 : 1) + (s_kbFilterBind != 0 ? 1 : 0);
        const bool fOn = (kfActive > 0);
        d->AddRectFilled(kfBtn0, kfBtn1, (fHov || s_kbFilterOpen) ? SUB_CARD_HOV : SUB_CARD, 8.0f);
        d->AddRect(kfBtn0, kfBtn1,
                   (fHov || s_kbFilterOpen) ? SUB_EDGE_HOV : (fOn ? C32(255, 255, 255, 44) : SUB_EDGE),
                   8.0f, 1.0f, 0);
        {
          // Glifo de filtro: girado a la derecha y recortado igual que los demas
          // watermarks del modal.
          const ImVec2 fc(kfBtn0.x + 16.0f, (kfBtn0.y + kfBtn1.y) * 0.5f);
          const ImU32 icCol = fOn ? C32(255, 255, 255, 170) : (fHov ? SUB_LABEL_HOV : SUB_MUTED);
          d->PushClipRect(kfBtn0, kfBtn1, true);
          if (g_iconFont) {
            DrawFontIcon(d, g_iconFont, (ImWchar)0xf0b0, fc, 17.0f, icCol, ICON_ROT_MARK);
          } else {
            DrawIconSort(d, fc, 13.0f, icCol);
          }
          d->PopClipRect();
        }
        {
          char fLabel[24];
          if (!fOn) snprintf(fLabel, sizeof(fLabel), "Filters");
          else if (s_kbFilterCatMask == 0x3Fu) snprintf(fLabel, sizeof(fLabel), "%s", s_kbFilterBind == 1 ? "Bound" : "Unbound");
          else if (s_kbFilterBind == 0 && (s_kbFilterCatMask & (s_kbFilterCatMask - 1)) == 0) {
            int only = 0;
            for (int i = 0; i < 6; i++) if (s_kbFilterCatMask & (1u << i)) only = i;
            snprintf(fLabel, sizeof(fLabel), "%s", catNames[only]);
          } else {
            snprintf(fLabel, sizeof(fLabel), "Filters %d", kfActive);
          }
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          const ImVec2 fs = ImGui::CalcTextSize(fLabel);
          d->AddText(ImVec2(kfBtn0.x + 38.0f, (kfBtn0.y + kfBtn1.y - fs.y) * 0.5f),
                     fOn ? C32(236, 240, 246, 255) : (fHov ? SUB_LABEL_HOV : SUB_LABEL), fLabel);
          if (g_smallFont) ImGui::PopFont();
          if (fOn) {
            // Punto rojo del navbar: hay filtros activos (pegado a la etiqueta).
            const ImVec2 dotC(kfBtn0.x + 42.0f + fs.x, (kfBtn0.y + kfBtn1.y) * 0.5f);
            d->AddCircleFilled(dotC, 4.0f, WithA(SUB_RED, 70));
            d->AddCircleFilled(dotC, 2.6f, SUB_RED);
          }
        }
        // Chevron del desplegable: vector, mismo trazo que la paginacion.
        {
          const ImVec2 cc(kfBtn1.x - 14.0f, (kfBtn0.y + kfBtn1.y) * 0.5f);
          const float dy = s_kbFilterOpen ? -2.0f : 2.0f;
          const ImVec2 pts[3] = {
            ImVec2(cc.x - 4.0f, cc.y - dy), ImVec2(cc.x, cc.y + dy), ImVec2(cc.x + 4.0f, cc.y - dy)
          };
          d->AddPolyline(pts, 3, fHov ? SUB_LABEL_HOV : SUB_MUTED, 1.6f, 0);
        }
        if (fHov && ImGui::IsMouseClicked(0)) {
          s_kbFilterOpen = !s_kbFilterOpen;
          Sound::Play(s_kbFilterOpen ? Sound::Kind::Open : Sound::Kind::Close);
        }

        // Progreso del panel (fundido + caida de 6px).
        {
          const float sp = (s_kbFilterOpen ? dtKb * 14.0f : dtKb * 10.0f);
          const float want = s_kbFilterOpen ? 1.0f : 0.0f;
          s_kbFilterT += (std::max)(-sp, (std::min)(sp, want - s_kbFilterT));
          if (s_kbFilterT < 0.0f) s_kbFilterT = 0.0f;
          if (s_kbFilterT > 1.0f) s_kbFilterT = 1.0f;
          kfAlpha = g_visualTheme.motion ? Smooth01(s_kbFilterT) : (s_kbFilterOpen ? 1.0f : 0.0f);
        }
      }

      // ---------- 4. Filtrado: mascarilla de categorias + estado + texto ----------
      std::vector<int> filteredMods;
      filteredMods.reserve(totalMods);
      const std::string sQuery = CfgLower(s_keybindsSearch);
      for (int m = 0; m < totalMods; m++) {
        // 1) Categoria marcada en el panel de filtros.
        const int mc = (allModules[m].cat >= 0 && allModules[m].cat < 6) ? allModules[m].cat : 5;
        if ((s_kbFilterCatMask & (1u << mc)) == 0) continue;
        // 2) Estado del bind: 1 = con tecla, 2 = sin tecla.
        if (s_kbFilterBind == 1 && *(allModules[m].pKey) == 0) continue;
        if (s_kbFilterBind == 2 && *(allModules[m].pKey) != 0) continue;
        // 3) Texto libre (nombre del modulo o su categoria).
        if (sQuery.empty()) { filteredMods.push_back(m); continue; }
        const std::string nameLower = CfgLower(allModules[m].name);
        const char* cStr = (allModules[m].cat >= 0 && allModules[m].cat < 6) ? catNames[allModules[m].cat] : "";
        if (nameLower.find(sQuery) != std::string::npos || CfgLower(cStr).find(sQuery) != std::string::npos) {
          filteredMods.push_back(m);
        }
      }

      const int totalFiltered = (int)filteredMods.size();
      int totalPages = (totalFiltered + KEYBINDS_PER_PAGE - 1) / KEYBINDS_PER_PAGE;
      if (totalPages < 1) totalPages = 1;
      if (g_keybindsPage < 1) g_keybindsPage = 1;
      if (g_keybindsPage > totalPages) {
        g_keybindsPage = totalPages;
        s_keybindsPageAnim = 0.0f;
        s_keybindsPageDir = -1;
      }
      const int startIdx = (g_keybindsPage - 1) * KEYBINDS_PER_PAGE;
      const int endIdx = (std::min)(startIdx + KEYBINDS_PER_PAGE, totalFiltered);

      // Cambio de pagina con barrido: guarda la direccion y reinicia el reloj.
      auto kbSetPage = [&](int np) {
        if (np < 1) np = 1;
        if (np > totalPages) np = totalPages;
        if (np == g_keybindsPage) return;
        s_keybindsPageDir = (np > g_keybindsPage) ? 1 : -1;
        g_keybindsPage = np;
        s_keybindsPageAnim = 0.0f;
      };

      // Progreso del barrido (0..1) con salida suave; sin animacion si el tema
      // pide "reducir movimiento" o si el modal acaba de abrirse.
      if (ke < 0.02f) s_keybindsPageAnim = 1.0f;
      s_keybindsPageAnim = (std::min)(1.0f, s_keybindsPageAnim + dtKb / 0.24f);
      const float peRaw = g_visualTheme.motion ? s_keybindsPageAnim : 1.0f;
      const float pe = 1.0f - powf(1.0f - peRaw, 3.0f);
      const float rowsSlideX = (1.0f - pe) * 26.0f * (float)s_keybindsPageDir;
      const float rowsAlpha = 0.12f + 0.88f * pe;
      const bool rowsHot = pe > 0.85f; // durante el barrido no se puede clicar
      // Con el panel de filtros abierto la tabla no responde: los clics son del
      // panel (que se pinta por encima, en el paso 6b).
      const bool kbTableHot = rowsHot && !s_kbFilterOpen;
      // ---------- 5. Tabla de modulos ----------
      const float tableTopY = my0 + 62.0f;
      const float keyColX = mx0 + (mx1 - mx0) * 0.58f;
      const float statusColX = mx1 - 110.0f;
      const float kbRowH = 48.0f;

      // Cabecera de columnas: label gris apagado (mismo que las subconfigs).
      if (g_smallFont) ImGui::PushFont(g_smallFont);
      d->AddText(ImVec2(mx0 + 16.0f, tableTopY), DIM, "MODULE");
      d->AddText(ImVec2(keyColX, tableTopY), DIM, "KEY");
      d->AddText(ImVec2(statusColX + 16.0f, tableTopY), DIM, "STATUS");
      if (g_smallFont) ImGui::PopFont();
      d->AddLine(ImVec2(mx0, tableTopY + 20.0f), ImVec2(mx1, tableTopY + 20.0f), LINE_COL, 1.0f);

      // Icono de categoria para la fila (mismos que el submenu de listas).
      static const ImWchar kKbCatFa[6] = {
        (ImWchar)0xf54c, (ImWchar)0xf70c, (ImWchar)0xf007,
        (ImWchar)0xf06e, (ImWchar)0xf0ac, (ImWchar)0xf466
      };
      static void (*kKbCatFb[6])(ImDrawList*, ImVec2, float, ImU32) = {
        DrawIconGrid, DrawIconSort, DrawIconPlayer, DrawIconEye, DrawIconGlobe, DrawIconPlus
      };

      // Las filas entran deslizandose desde el lado de la pagina nueva y se
      // funden a la vez: se desplaza el contenido en X y al terminar el bucle
      // se escala el alfa de los vertices generados (clip para que el barrido
      // no invada la sidebar ni el pie).
      const int rowsVtxStart = d->VtxBuffer.Size;
      d->PushClipRect(ImVec2(mx0, tableTopY + 21.0f), ImVec2(mx1, p1.y - kFootH), true);
      const float rx = rowsSlideX;
      for (int i = startIdx; i < endIdx; i++) {
        const int modIdx = filteredMods[i];
        auto& m = allModules[modIdx];
        const int slotInPage = i - startIdx;
        const float rowY = tableTopY + 26.0f + (float)slotInPage * kbRowH;
        const bool on = *(m.pEnabled);

        // Fila = tarjeta oscura r7 con filo claro (lenguaje de las listas).
        const ImVec2 c0(mx0 + rx, rowY + 3.0f), c1(mx1 + rx, rowY + kbRowH - 3.0f);
        const bool rowHov = kbTableHot && ImGui::IsMouseHoveringRect(c0, c1);
        d->AddRectFilled(c0, c1, rowHov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
        d->AddRect(c0, c1, rowHov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
        if (rowHov) d->AddRectFilled(c0, c1, C32(255, 255, 255, 10), 7.0f);

        // 1. Columna modulo: mini icono + nombre + categoria.
        const int cIdx = (m.cat >= 0 && m.cat < 6) ? m.cat : 0;
        {
          const ImVec2 mic(rx + mx0 + 20.0f, rowY + kbRowH * 0.5f);
          const ImU32 micCol = on ? TXT : C32(120, 126, 136, 255);
          if (g_iconFont) {
            DrawFontIcon(d, g_iconFont, kKbCatFa[cIdx], mic, 15.0f, micCol, 0.0f);
          } else {
            kKbCatFb[cIdx](d, mic, 13.0f, micCol);
          }
        }
        if (g_boldFont) ImGui::PushFont(g_boldFont);
        d->AddText(ImVec2(rx + mx0 + 38.0f, rowY + 8.0f), on ? TXT : C32(176, 182, 190, 255), m.name.c_str());
        if (g_boldFont) ImGui::PopFont();
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(rx + mx0 + 38.0f, rowY + 26.0f), MUTED, catNames[cIdx]);
        if (g_smallFont) ImGui::PopFont();

        // 2. Columna tecla: chip hundido sin bind, rojo si hay bind, pulso al capturar.
        const bool isCapturing = (g_capturingKeyIdx == modIdx);
        std::string kStr;
        if (isCapturing) kStr = "Press key...";
        else if (*(m.pKey) == 0) kStr = "assign";
        else kStr = KeyToStr(*(m.pKey), m.id);

        if (g_smallFont) ImGui::PushFont(g_smallFont);
        const ImVec2 kSz = ImGui::CalcTextSize(kStr.c_str());
        if (g_smallFont) ImGui::PopFont();

        const float chipH = 24.0f;
        const float chipW = (std::max)(kSz.x + 24.0f, (*(m.pKey) == 0) ? 66.0f : 52.0f);
        const ImVec2 kbd0(keyColX + rx, rowY + (kbRowH - chipH) * 0.5f);
        const ImVec2 kbd1(kbd0.x + chipW, kbd0.y + chipH);
        const bool kbdHov = kbTableHot && ImGui::IsMouseHoveringRect(kbd0, kbd1);
        if (kbdHov && ImGui::IsMouseClicked(0)) {
          g_capturingKeyIdx = isCapturing ? -1 : modIdx;
          Sound::Play(Sound::Kind::Click);
        }

        if (g_smallFont) ImGui::PushFont(g_smallFont);
        if (isCapturing) {
          const float pulse = 0.5f + 0.5f * sinf(t * 6.0f);
          d->AddRectFilled(kbd0, kbd1, WithA(SUB_RED, 90), 6.0f);
          d->AddRect(kbd0, kbd1, C32(255, 255, 255, (int)(120 + 80 * pulse)), 6.0f, 1.2f, 0);
          d->AddText(ImVec2(kbd0.x + (chipW - kSz.x) * 0.5f, kbd0.y + 4.5f),
                     Visual::OnNav(IM_COL32(255, 255, 255, 255)), kStr.c_str());
        } else if (*(m.pKey) == 0) {
          d->AddRectFilled(kbd0, kbd1, kbdHov ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
          d->AddRect(kbd0, kbd1, kbdHov ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
          d->AddText(ImVec2(kbd0.x + (chipW - kSz.x) * 0.5f, kbd0.y + 4.5f),
                     kbdHov ? SUB_LABEL_HOV : SUB_MUTED, kStr.c_str());
        } else {
          if (g_visualTheme.glow > 0.01f) {
            Visual::OuterGlow(d, kbd0, kbd1, 5.0f,
                              WithA(SUB_RED, (int)(70 * g_visualTheme.glow)), 1.0f, 3.0f);
          }
          d->AddRectFilled(kbd0, kbd1, SUB_RED, 6.0f);
          d->AddRect(kbd0, kbd1, C32(0, 0, 0, 150), 6.0f, 1.0f, 0);
          d->AddLine(ImVec2(kbd0.x + 4.0f, kbd0.y + 0.5f), ImVec2(kbd1.x - 4.0f, kbd0.y + 0.5f),
                     C32(255, 255, 255, 90), 1.0f);
          d->AddText(ImVec2(kbd0.x + (chipW - kSz.x) * 0.5f, kbd0.y + 4.5f),
                     Visual::OnNav(IM_COL32(255, 255, 255, 255)), kStr.c_str());
        }
        if (g_smallFont) ImGui::PopFont();

        // 3. Columna estado: dot rojo del navbar cuando el modulo esta activo.
        const ImVec2 dotC(statusColX + rx + 6.0f, rowY + kbRowH * 0.5f);
        const ImVec2 st0(statusColX + rx, rowY + 8.0f), st1(statusColX + rx + 96.0f, rowY + kbRowH - 8.0f);
        const bool stHov = kbTableHot && ImGui::IsMouseHoveringRect(st0, st1);
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        if (on) {
          d->AddCircleFilled(dotC, 5.0f, WithA(SUB_RED, 55));
          d->AddCircleFilled(dotC, 3.2f, SUB_RED);
          d->AddText(ImVec2(dotC.x + 10.0f, dotC.y - 7.5f),
                     stHov ? TXT : C32(220, 224, 230, 255), "Active");
        } else {
          d->AddCircleFilled(dotC, 3.2f, C32(72, 86, 102, 255));
          d->AddText(ImVec2(dotC.x + 10.0f, dotC.y - 7.5f), stHov ? SUB_LABEL_HOV : SUB_MUTED, "Inactive");
        }
        if (g_smallFont) ImGui::PopFont();
        if (stHov && ImGui::IsMouseClicked(0)) {
          *(m.pEnabled) = !on;
          Sound::Play(Sound::Kind::Toggle);
        }
      }
      d->PopClipRect();
      FadeVertsFrom(d, rowsVtxStart, rowsAlpha);
      // ---------- 6. Pie: paginacion ----------
      const float footY = p1.y - kFootH;
      d->AddLine(ImVec2(p0.x, footY), ImVec2(p1.x, footY), LINE_COL, 1.0f);

      char pInfo[48];
      if (totalFiltered > 0) snprintf(pInfo, sizeof(pInfo), "%d-%d of %d", startIdx + 1, endIdx, totalFiltered);
      else snprintf(pInfo, sizeof(pInfo), "0 of 0");
      if (g_smallFont) ImGui::PushFont(g_smallFont);
      d->AddText(ImVec2(p0.x + 22.0f, footY + (kFootH - ImGui::GetTextLineHeight()) * 0.5f), MUTED, pInfo);
      if (g_smallFont) ImGui::PopFont();

      // Ventana de paginas alrededor de la actual (nunca desborda el pie).
      int firstPage = 1, lastPage = totalPages;
      if (totalPages > 7) {
        firstPage = (std::max)(1, g_keybindsPage - 3);
        lastPage = (std::min)(totalPages, firstPage + 6);
        firstPage = (std::max)(1, lastPage - 6);
      }
      const int shownPages = lastPage - firstPage + 1;

      // Ancho por numero: crece con los digitos (las paginas de dos cifras ya no
      // se salen de su pastilla).
      float numW[8] = { 0.0f };
      float numsTotalW = 0.0f;
      if (g_smallFont) ImGui::PushFont(g_smallFont);
      for (int k = 0; k < shownPages && k < 8; k++) {
        char pb[8];
        snprintf(pb, sizeof(pb), "%d", firstPage + k);
        numW[k] = (std::max)(26.0f, ImGui::CalcTextSize(pb).x + 16.0f);
        numsTotalW += numW[k];
      }
      if (g_smallFont) ImGui::PopFont();

      // Un solo carril hundido con todo dentro: flechas + numeros, todo
      // centrado verticalmente (antes los numeros quedaban pegados arriba).
      const float padIn = 4.0f;
      const float pillH = 22.0f;
      const float arrowW = 24.0f;
      const float pgGap = 4.0f;
      const float barH = pillH + padIn * 2.0f;
      const float barW = padIn * 2.0f + arrowW * 2.0f + numsTotalW + pgGap * (float)(shownPages + 1);
      const float barCy = footY + kFootH * 0.5f;
      const ImVec2 bar0(p1.x - 22.0f - barW, barCy - barH * 0.5f);
      const ImVec2 bar1(p1.x - 22.0f, barCy + barH * 0.5f);
      d->AddRectFilled(bar0, bar1, SUB_TRACK, barH * 0.5f);
      d->AddRect(bar0, bar1, SUB_TRACK_EDGE, barH * 0.5f, 1.0f, 0);

      const float by0 = barCy - pillH * 0.5f, by1 = barCy + pillH * 0.5f;
      // Destello que acompana al barrido de pagina (baja conforme avanza pe).
      const float glowPulse = 1.0f - pe;

      // Numero de pagina: la actual es la pastilla roja del navbar; el resto se
      // iluminan con un velo blanco en hover.
      auto kbPageBtn = [&](ImVec2 b0, ImVec2 b1, const char* lbl, bool cur) -> bool {
        const bool bHov = kbTableHot && ImGui::IsMouseHoveringRect(b0, b1);
        if (cur) {
          if (g_visualTheme.glow > 0.01f) {
            Visual::OuterGlow(d, b0, b1, 5.0f + 4.0f * glowPulse,
                              WithA(SUB_RED, (int)((60.0f + 90.0f * glowPulse) * g_visualTheme.glow)), 1.0f, 3.0f);
          }
          d->AddRectFilled(b0, b1, SUB_RED, 5.0f);
          d->AddRect(b0, b1, C32(0, 0, 0, 140), 5.0f, 1.0f, 0);
          d->AddLine(ImVec2(b0.x + 4.0f, b0.y + 0.5f), ImVec2(b1.x - 4.0f, b0.y + 0.5f),
                     C32(255, 255, 255, 80), 1.0f);
        } else if (bHov) {
          d->AddRectFilled(b0, b1, C32(255, 255, 255, 16), 5.0f);
        }
        const ImU32 col = cur ? TXT : (bHov ? SUB_LABEL_HOV : SUB);
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        const ImVec2 ts = ImGui::CalcTextSize(lbl);
        d->AddText(ImVec2((b0.x + b1.x - ts.x) * 0.5f, (b0.y + b1.y - ts.y) * 0.5f), col, lbl);
        if (g_smallFont) ImGui::PopFont();
        return bHov && ImGui::IsMouseClicked(0);
      };

      // Flecha de pagina: chevron limpio (mismo trazo que los del dropdown).
      auto kbArrowBtn = [&](ImVec2 b0, ImVec2 b1, bool left, bool enabled) -> bool {
        const bool bHov = enabled && kbTableHot && ImGui::IsMouseHoveringRect(b0, b1);
        if (bHov) d->AddRectFilled(b0, b1, C32(255, 255, 255, 16), 5.0f);
        const ImU32 col = !enabled ? C32(74, 80, 88, 255) : (bHov ? TXT : SUB);
        const ImVec2 cc((b0.x + b1.x) * 0.5f, (b0.y + b1.y) * 0.5f);
        const float dir = left ? -1.0f : 1.0f;
        const ImVec2 pts[3] = {
          ImVec2(cc.x - 2.2f * dir, cc.y - 4.6f),
          ImVec2(cc.x + 2.2f * dir, cc.y),
          ImVec2(cc.x - 2.2f * dir, cc.y + 4.6f)
        };
        d->AddPolyline(pts, 3, col, 1.6f, 0);
        return bHov && ImGui::IsMouseClicked(0);
      };

      float cx = bar0.x + padIn;
      if (kbArrowBtn(ImVec2(cx, by0), ImVec2(cx + arrowW, by1), true, g_keybindsPage > 1)) kbSetPage(g_keybindsPage - 1);
      cx += arrowW + pgGap;
      for (int k = 0; k < shownPages && k < 8; k++) {
        const int p = firstPage + k;
        char pBuf[8];
        snprintf(pBuf, sizeof(pBuf), "%d", p);
        if (kbPageBtn(ImVec2(cx, by0), ImVec2(cx + numW[k], by1), pBuf, g_keybindsPage == p)) kbSetPage(p);
        cx += numW[k] + pgGap;
      }
      if (kbArrowBtn(ImVec2(cx, by0), ImVec2(cx + arrowW, by1), false, g_keybindsPage < totalPages)) kbSetPage(g_keybindsPage + 1);

      // ---------- 6b. Panel de FILTROS: desplegable del boton, por encima de
      //           la tabla. Misma placa oscura + filo que el modal (sin vidrio):
      //           casillas de categoria (multi) + carril de estado del bind.
      if (kfAlpha > 0.01f) {
        const float kfPW = 236.0f;
        const float kfRowH = 26.0f;
        const float kfTitleH = 24.0f;
        const float kfRailH = 26.0f;
        const float kfPad = 10.0f;
        const int kfCatCount = 6;
        const float kfPanelH = kfPad * 2.0f + kfTitleH + kfRowH * (float)(kfCatCount + 1) + 14.0f + 16.0f + kfRailH;
        const float kfSlide = (1.0f - kfAlpha) * 6.0f;
        const ImVec2 q0(kfBtn1.x - kfPW, kfBtn1.y + 6.0f + kfSlide);
        const ImVec2 q1(q0.x + kfPW, q0.y + kfPanelH);
        const bool kfInside = ImGui::IsMouseHoveringRect(q0, q1);
        const bool kfHot = kfAlpha > 0.92f; // durante el fundido no se clica

        // Sombra + placa + filo (blanco 22 por dentro, gris oscuro por fuera).
        d->AddRectFilled(ImVec2(q0.x, q0.y + 3.0f), ImVec2(q1.x, q1.y + 7.0f),
                         C32(0, 0, 0, (int)(72 * kfAlpha)), 12.0f);
        d->AddRectFilled(q0, q1, C32(8, 8, 8, (int)(238 * kfAlpha)), 12.0f);
        d->AddRect(q0, q1, C32(255, 255, 255, (int)(22 * kfAlpha)), 12.0f, 1.0f, 0);
        d->AddRect(q0, q1, C32(58, 60, 66, (int)(210 * kfAlpha)), 12.0f, 1.5f, 0);

        float qy = q0.y + kfPad;
        // Titulo + reset rapido.
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(q0.x + 12.0f, qy + 5.0f), DIM, "FILTERS");
        if (g_smallFont) ImGui::PopFont();
        {
          const ImVec2 rs = g_smallFont ? ImGui::CalcTextSize("Reset") : ImVec2(30.0f, 12.0f);
          const ImVec2 r0(q1.x - 12.0f - rs.x - 8.0f, qy + 1.0f), r1(q1.x - 12.0f + 4.0f, qy + kfTitleH - 5.0f);
          const bool rHov2 = kfHot && ImGui::IsMouseHoveringRect(r0, r1);
          if (rHov2) d->AddRectFilled(r0, r1, C32(255, 255, 255, 14), 6.0f);
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(q1.x - 12.0f - rs.x, qy + 5.0f), rHov2 ? TXT : SUB, "Reset");
          if (g_smallFont) ImGui::PopFont();
          if (rHov2 && ImGui::IsMouseClicked(0)) {
            s_kbFilterCatMask = 0x3Fu;
            s_kbFilterBind = 0;
            g_keybindsPage = 1;
            s_keybindsPageAnim = 0.0f;
            s_keybindsPageDir = -1;
          }
        }

        // Casillas: "All" + las 6 categorias.
        float rowY = qy + kfTitleH;
        for (int ci = 0; ci <= kfCatCount; ci++) {
          const bool isAll = (ci == 0);
          const unsigned int bit = isAll ? 0u : (1u << (ci - 1));
          const bool checked = isAll ? (s_kbFilterCatMask == 0x3Fu) : ((s_kbFilterCatMask & bit) != 0);
          const char* rowLabel = isAll ? "All categories" : catNames[ci - 1];
          ImVec2 c0(q0.x + 6.0f, rowY), c1(q1.x - 6.0f, rowY + kfRowH);
          const bool cHov = kfHot && ImGui::IsMouseHoveringRect(c0, c1);
          if (cHov) d->AddRectFilled(c0, c1, C32(255, 255, 255, 12), 7.0f);
          // Casilla 15x15: hundida en reposo, roja del navbar cuando esta marcada.
          const ImVec2 bx(q0.x + 18.0f, rowY + kfRowH * 0.5f);
          const ImVec2 b0(bx.x - 7.5f, bx.y - 7.5f), b1(bx.x + 7.5f, bx.y + 7.5f);
          if (checked) {
            d->AddRectFilled(b0, b1, SUB_RED, 4.0f);
            d->AddRect(b0, b1, C32(0, 0, 0, 130), 4.0f, 1.0f, 0);
            DrawIconCheck(d, bx, 11.0f, TXT);
          } else {
            d->AddRectFilled(b0, b1, SUB_TRACK, 4.0f);
            d->AddRect(b0, b1, cHov ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 4.0f, 1.0f, 0);
          }
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          d->AddText(ImVec2(q0.x + 34.0f, rowY + (kfRowH - ImGui::GetTextLineHeight()) * 0.5f),
                     checked ? C32(214, 219, 227, 255) : SUB_MUTED, rowLabel);
          if (g_bodyFont) ImGui::PopFont();
          if (cHov && ImGui::IsMouseClicked(0)) {
            if (isAll) {
              // "All categories": vuelve a marcar las seis de golpe.
              s_kbFilterCatMask = 0x3Fu;
            } else {
              s_kbFilterCatMask ^= bit;
              // Nunca una lista vacia por dejar sin categoria: se vuelve a todas.
              if ((s_kbFilterCatMask & 0x3Fu) == 0) s_kbFilterCatMask = 0x3Fu;
            }
            g_keybindsPage = 1;
            s_keybindsPageAnim = 0.0f;
            s_keybindsPageDir = -1;
          }
          rowY += kfRowH;
        }

        // Separador + carril de estado del bind (All / Bound / Unbound).
        rowY += 6.0f;
        d->AddLine(ImVec2(q0.x + 12.0f, rowY), ImVec2(q1.x - 12.0f, rowY), C32(255, 255, 255, 16), 1.0f);
        rowY += 8.0f;
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(q0.x + 12.0f, rowY), DIM, "BIND STATE");
        if (g_smallFont) ImGui::PopFont();
        rowY += 16.0f;
        {
          const float rx0 = q0.x + 12.0f, rw = kfPW - 24.0f;
          const float segW = rw / 3.0f;
          const ImVec2 rail0(rx0, rowY), rail1(rx0 + rw, rowY + kfRailH);
          d->AddRectFilled(rail0, rail1, SUB_TRACK, 7.0f);
          d->AddRect(rail0, rail1, SUB_TRACK_EDGE, 7.0f, 1.0f, 0);
          const char* bindLabels[3] = { "All", "Bound", "Unbound" };
          for (int bi = 0; bi < 3; bi++) {
            const ImVec2 g0(rx0 + segW * (float)bi, rowY), g1(g0.x + segW, rowY + kfRailH);
            const bool sel = (s_kbFilterBind == bi);
            const bool bHov = kfHot && ImGui::IsMouseHoveringRect(g0, g1);
            if (sel) {
              const ImVec2 p0(g0.x + 2.0f, g0.y + 2.0f), p1(g1.x - 2.0f, g1.y - 2.0f);
              if (g_visualTheme.glow > 0.01f) {
                Visual::OuterGlow(d, p0, p1, 5.0f, WithA(SUB_RED, (int)(60 * g_visualTheme.glow)), 1.0f, 3.0f);
              }
              d->AddRectFilled(p0, p1, SUB_RED, 6.0f);
              d->AddRect(p0, p1, C32(0, 0, 0, 140), 6.0f, 1.0f, 0);
              d->AddLine(ImVec2(p0.x + 3.0f, p0.y + 0.5f), ImVec2(p1.x - 3.0f, p0.y + 0.5f), C32(255, 255, 255, 90), 1.0f);
            } else if (bHov) {
              d->AddRectFilled(ImVec2(g0.x + 2.0f, g0.y + 2.0f), ImVec2(g1.x - 2.0f, g1.y - 2.0f),
                               C32(255, 255, 255, 16), 6.0f);
            }
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            const ImVec2 bs = ImGui::CalcTextSize(bindLabels[bi]);
            d->AddText(ImVec2(g0.x + (segW - bs.x) * 0.5f, g0.y + (kfRailH - bs.y) * 0.5f),
                       sel ? TXT : (bHov ? SUB_LABEL_HOV : SUB_MUTED), bindLabels[bi]);
            if (g_smallFont) ImGui::PopFont();
            if (bHov && ImGui::IsMouseClicked(0) && s_kbFilterBind != bi) {
              s_kbFilterBind = bi;
              g_keybindsPage = 1;
              s_keybindsPageAnim = 0.0f;
              s_keybindsPageDir = -1;
            }
          }
        }

        // Clic fuera (y fuera del boton): se cierra el panel.
        if (kfHot && ImGui::IsMouseClicked(0) && !kfInside && !ImGui::IsMouseHoveringRect(kfBtn0, kfBtn1)) {
          s_kbFilterOpen = false;
        }
      }
      // ---------- 7. Contorno del modal ----------
      // Mismo filo que el panel de las listas desplegables: blanco 22 (1px) +
      // outline gris oscuro 58,60,66,210 (1.5px), por encima de todo el contenido.
      d->AddRect(p0, p1, C32(255, 255, 255, 22), kbRound, 1.0f, 0);
      d->AddRect(p0, p1, C32(58, 60, 66, 210), kbRound, 1.5f, 0);

      FadeVertsFrom(d, kbVertexStart, ke);
      if (ke < 0.999f) ImGui::EndDisabled();
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
  }


  // -------------------------------------------------------------------------
  // 8b. CLOUD REWIND (modal): ver DrawRewindModal. Grabacion, clips,
  //     screenshots, historial y reproductor. Se abre desde el dock (boton
  //     CLOUD REWIND o F6/F7/F8) y cierra todas las listas como los demas.
  // -------------------------------------------------------------------------
  DrawRewindModal(s, disp, bgDraw, dt);

  // -------------------------------------------------------------------------
  // 9. THEME STUDIO (modal): ver DrawThemeStudioModal. Se abre desde el dock
  //    (boton THEME) y cierra todas las listas; el estado sigue viviendo en
  //    g_winTheme.open para no tocar el guardado de layouts ni el ESC del menu.
  // -------------------------------------------------------------------------
  DrawThemeStudioModal(s, disp, bgDraw, dt);


  // -------------------------------------------------------------------------
  // 10. MODAL DE AJUSTES (ver DrawSettingsModal): rediseno completo SIN vidrio,
  //     cabecera de lista + sidebar de 4 secciones y controles variados
  //     (switches, dropdowns, grupos de botones, sliders y volumen de sonidos).
  // -------------------------------------------------------------------------
  DrawSettingsModal(s, disp, bgDraw, dt);

  // -------------------------------------------------------------------------
  // 11. MODAL: RESTAURAR KEYBINDS — tarjeta oscura solida (sin vidrio), mismo
  //     lenguaje que el modal de Keybinds: filo blanco 22 + outline 58,60,66,210,
  //     botones tipo subconfig (secundario tarjeta oscura, primario rojo navbar).
  // -------------------------------------------------------------------------
  if (g_showResetConfirmModal || AppearAnim("confirm_modal") > 0.001f) {
    const float modalA = EaseAppear("confirm_modal", g_showResetConfirmModal, dt);
    if (modalA <= 0.001f) { /* nada que dibujar */ }
    else {
    // Atenuado uniforme: plano profundo, sin halo cuadrado tras la tarjeta.
    bgDraw->AddRectFilled(ImVec2(0, 0), disp, FadeCol(IM_COL32(8, 9, 12, 130), modalA));

    float mW = 340.0f;
    float mH = 170.0f;
    ImVec2 mPos((disp.x - mW) * 0.5f, (disp.y - mH) * 0.5f + (1.0f - Smooth01(modalA)) * 14.0f);

    ImGui::SetNextWindowPos(mPos);
    ImGui::SetNextWindowSize(ImVec2(mW, mH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 16.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));

    ImGuiWindowFlags mFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoBackground;

    if (ImGui::Begin("##confirm_modal", &g_showResetConfirmModal, mFlags)) {
      ImDrawList* md = ImGui::GetWindowDrawList();
      if (modalA < 0.999f) ImGui::BeginDisabled(true);   // sin clics durante la animacion
      ImVec2 p0 = ImGui::GetWindowPos();
      ImVec2 p1(p0.x + mW, p0.y + mH);
      // Tarjeta oscura solida: mismo lenguaje que el modal de Keybinds y las
      // listas desplegables (sin vidrio, sin backdrop, sin sheen).
      const float confRound = 16.0f;
      Visual::OuterGlow(bgDraw, p0, p1, 13.0f,
                        FadeCol(C32(0, 0, 0, 150), modalA), 1.0f, 10.0f);
      md->AddRectFilled(p0, p1, C32(8, 8, 8, 214), confRound);

      if (g_boldFont) ImGui::PushFont(g_boldFont);
      md->AddText(ImVec2(p0.x + 18.0f, p0.y + 16.0f), C32(255, 255, 255, 255), T("Restaurar keybinds"));
      if (g_boldFont) ImGui::PopFont();

      if (g_smallFont) ImGui::PushFont(g_smallFont);
      md->AddText(ImVec2(p0.x + 18.0f, p0.y + 40.0f), C32(166, 172, 182, 255),
                  T("Esto restaurara todas las teclas asignadas a sus\nvalores por defecto. Los perfiles no se veran afectados."));
      if (g_smallFont) ImGui::PopFont();

      float btnY = p1.y - 44.0f;
      ImGui::SetCursorScreenPos(ImVec2(p1.x - 172.0f, btnY));
      ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f);
      ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);

      // Secundario: tarjeta oscura con filo claro (lenguaje de las subconfigs).
      ImGui::PushStyleColor(ImGuiCol_Button, C32(22, 24, 28, 242));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, C32(33, 35, 41, 246));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, C32(18, 20, 24, 246));
      ImGui::PushStyleColor(ImGuiCol_Text, C32(210, 215, 223, 255));
      if (ImGui::Button("Cancelar", ImVec2(76.0f, 28.0f))) {
        g_showResetConfirmModal = false;
        Sound::Play(Sound::Kind::Close);
      }
      if (ImGui::IsItemHovered()) Sound::Hover("confcancel");
      ImGui::PopStyleColor(4);

      ImGui::SameLine();
      // Primario: el rojo del navbar.
      ImGui::PushStyleColor(ImGuiCol_Button, SUB_RED);
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, SUB_RED_HOV);
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, SUB_RED_DEEP);
      ImGui::PushStyleColor(ImGuiCol_Text, Visual::OnNav(IM_COL32(255, 255, 255, 255)));
      if (ImGui::Button(T("Restaurar"), ImVec2(80.0f, 28.0f))) {
        // Restaura TODAS las teclas del registro de modulos (antes: lista fija
        // de 20 y el resto quedaba con bind).
        for (int mi = 0; mi < totalMods; mi++) *(allModules[mi].pKey) = 0;
        Config::Save(s);
        g_showResetConfirmModal = false;
        Sound::Play(Sound::Kind::Click);
        HUD::Notify(T("Keybinds restauradas"), T("Valores por defecto aplicados"), 2.5f, HUD::ToastKind::Success);
      }
      if (ImGui::IsItemHovered()) Sound::Hover("confrestore");
      ImGui::PopStyleColor(4);
      ImGui::PopStyleVar(2);

      // Contorno de la tarjeta, por encima del contenido (mismo filo que el
      // modal de Keybinds y las listas desplegables).
      md->AddRect(p0, p1, C32(255, 255, 255, 22), confRound, 1.0f, 0);
      md->AddRect(p0, p1, C32(58, 60, 66, 210), confRound, 1.5f, 0);
      if (modalA < 0.999f) ImGui::EndDisabled();
    }
    ImGui::End();
    // Fundido de la tarjeta de confirmacion.
    FadeWindowDrawList("##confirm_modal", modalA);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    }
  }

  // -------------------------------------------------------------------------
  // 12. CONTEXT MENU (Click derecho en telón de fondo de preview.html)
  // -------------------------------------------------------------------------
  if (ImGui::IsMouseClicked(1) && !g_showConfigManager && !g_showKeybindsModal && !g_showSpotlight && !g_showSettingsModal && !g_winTheme.open && !Render::MusicPlayer::IsModalOpen() && !ImGui::IsAnyItemHovered() && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
    g_showContextMenu = true;
    g_contextMenuPos = ImGui::GetIO().MousePos;
  }
  if (ImGui::IsMouseClicked(0) && g_showContextMenu && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow)) {
    g_showContextMenu = false;
  }

  // El menu contextual abre y cierra con fundido + deslizamiento minimo.
  const float ctxA = EaseAppear("context_menu", g_showContextMenu, dt, 16.0f, 20.0f);
  if (ctxA > 0.001f) {
    float cmW = 224.0f;
    float cmH = 172.0f;
    ImVec2 cmPos = g_contextMenuPos;
    if (cmPos.x + cmW > disp.x) cmPos.x = disp.x - cmW - 10.0f;
    if (cmPos.y + cmH > disp.y) cmPos.y = disp.y - cmH - 10.0f;
    // Micro-deslizamiento: la tarjeta nace pegada al cursor y se asienta.
    const float cmE = Smooth01(ctxA);
    cmPos.x += (1.0f - cmE) * 6.0f;
    cmPos.y += (1.0f - cmE) * 6.0f;

    ImGui::SetNextWindowPos(cmPos);
    ImGui::SetNextWindowSize(ImVec2(cmW, cmH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));

    ImGuiWindowFlags cmFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                              ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                              ImGuiWindowFlags_NoBackground;

    if (ImGui::Begin("##context_menu", &g_showContextMenu, cmFlags)) {
      if (ctxA < 0.999f) ImGui::BeginDisabled(true);   // sin clics durante la animacion
      // Rediseño al lenguaje nuevo: PLACA SOLIDA de los modales (fuera el
      // vidrio y fuera el canto vertical de acento).
      ImDrawList* cmD = ImGui::GetWindowDrawList();
      ImVec2 cm0 = ImGui::GetWindowPos();
      ImVec2 cm1(cm0.x + cmW, cm0.y + cmH);
      cmD->AddRectFilled(ImVec2(cm0.x + 2.0f, cm0.y + 3.0f), ImVec2(cm1.x + 2.0f, cm1.y + 4.0f),
                         C32(0, 0, 0, 72), 12.0f);
      cmD->AddRectFilled(cm0, cm1, C32(8, 8, 8, 214), 12.0f);
      {
        const float cmCut = Visual::BevelCut(12.0f);
        cmD->AddLine(ImVec2(cm0.x + cmCut, cm0.y + 0.5f), ImVec2(cm1.x - cmCut, cm0.y + 0.5f),
                     C32(255, 255, 255, 22), 1.0f);
      }
      cmD->AddRect(cm0, cm1, C32(255, 255, 255, 22), 12.0f, 1.0f, 0);
      cmD->AddRect(cm0, cm1, C32(58, 60, 66, 210), 12.0f, 1.5f, 0);

      // Fila = tarjeta del lenguaje nuevo: icono FA + accion, hover con velo
      // blanco (los mismos recursos de las filas de las listas).
      auto cmItem = [&](ImWchar fa, void (*fb)(ImDrawList*, ImVec2, float, ImU32),
                        const char* name, auto clickFn) {
        const ImVec2 ip = ImGui::GetCursorScreenPos();
        const ImVec2 sz(cmW - 8.0f, 30.0f);
        ImGui::InvisibleButton(name, sz);
        const bool clicked = ImGui::IsItemClicked(0);
        const bool hov = ImGui::IsItemHovered();
        char iid[64];
        snprintf(iid, sizeof(iid), "cmi_%s", name);
        float& hs = HoverAnim(iid);
        EaseHover(hs, hov, dt, 16.0f, 11.0f);
        if (hov) Sound::Hover(iid);
        const float h = Smooth01(hs) * ctxA;
        const ImVec2 i0(ip.x + 3.0f, ip.y + 1.0f), i1(ip.x + sz.x - 3.0f, ip.y + sz.y - 1.0f);
        if (h > 0.01f) {
          cmD->AddRectFilled(i0, i1, C32(255, 255, 255, (int)(16 * h)), 7.0f);
          cmD->AddRect(i0, i1, C32(255, 255, 255, (int)(30 * h)), 7.0f, 1.0f, 0);
        }
        const float midY = (i0.y + i1.y) * 0.5f;
        if (g_iconFont) {
          DrawFontIcon(cmD, g_iconFont, fa, ImVec2(i0.x + 16.0f, midY), 13.0f,
                       C32(255, 255, 255, (int)(140 + 115 * h)), 10.0f);
        } else if (fb) {
          fb(cmD, ImVec2(i0.x + 16.0f, midY), 11.0f, C32(255, 255, 255, (int)(140 + 115 * h)));
        }
        if (g_boldFont) {
          const ImVec2 ts = g_boldFont->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, name);
          cmD->AddText(g_boldFont, 12.0f, ImVec2(i0.x + 34.0f, midY - ts.y * 0.5f),
                       C32(240, 244, 248, (int)(225 + 30 * h)), name);
        }
        if (clicked) {
          Sound::Play(Sound::Kind::Click);
          clickFn();
          g_showContextMenu = false;
        }
        ImGui::Dummy(ImVec2(0, 1.0f));
      };

      // Acciones nuevas: las que de verdad se usan a diario.
      cmItem((ImWchar)0xf002, DrawIconSearch, T("Buscar modulos"), [&]() {
        // Igual que el dock BUSCAR / Ctrl+F.
        g_clickSubmenuOpen = false;
        g_kbSubmenuOpen = false;
        s_spFiltersOpen = false;
        s_spCat = 0;
        s_spState = 0;
        g_showSpotlight = true;
        s_spotlightFocusInput = true;
        s_spotlightSelectedIndex = 0;
        Sound::Play(Sound::Kind::Open);
      });
      cmItem((ImWchar)0xf084, DrawIconKey, "Keybinds", [&]() {
        SaveOpenStateAndCloseAll();
        g_showKeybindsModal = true;
        s_keybindsOpenT = 0.0f;
        Sound::Play(Sound::Kind::Open);
      });
      cmItem((ImWchar)0xf0c2, DrawIconCloud, "Config Manager", [&]() {
        SaveOpenStateAndCloseAll();
        g_showConfigManager = true;
        s_cfgOpenT = 0.0f;
        Sound::Play(Sound::Kind::Open);
      });
      cmItem((ImWchar)0xf0b2, DrawIconGrid, T("Mover HUD"), [&]() {
        s.hudMovable = !s.hudMovable;
        HUD::Notify(s.hudMovable ? T("Modo mover HUD") : "HUD fijado",
                    s.hudMovable ? T("arrastra las placas con el ratón")
                                 : T("las placas vuelven a su sitio"), 2.0f);
      });

      // Divisor fino entre acciones y mantenimiento.
      ImDrawList* cd2 = ImGui::GetWindowDrawList();
      ImVec2 curP = ImGui::GetCursorScreenPos();
      cd2->AddLine(ImVec2(curP.x + 8.0f, curP.y + 1.0f), ImVec2(curP.x + cmW - 8.0f, curP.y + 1.0f),
                   C32(255, 255, 255, (int)(20 * ctxA)), 1.0f);
      ImGui::Dummy(ImVec2(0, 2.0f));

      cmItem((ImWchar)0xf0e2, DrawIconReset, T("Recargar config"), [&]() {
        Config::Load(s);
        HUD::Notify(T("Configuracion recargada"), "cloudclient.cfg", 2.5f, HUD::ToastKind::Success);
      });
      if (ctxA < 0.999f) ImGui::EndDisabled();
    }
    ImGui::End();
    FadeWindowDrawList("##context_menu", ctxA);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
  }

  // La configuración existente guarda estas coordenadas al descargar el
  // cliente; todas las ventanas comparten este punto de sincronización.
  // -------------------------------------------------------------------------
  // -------------------------------------------------------------------------
  // 13. CONFIG MANAGER (rediseño 2026-09-18, SIN liquid glass ni glassmorphism)
  //     Placa oscura solida + contorno de las listas. Cabecera = encabezado de
  //     las listas desplegables (barra roja insetada + watermark girado).
  //     Sidebar (Perfiles / Archivos / Ajustes) con watermarks recortados y
  //     filas de tarjeta oscura; contenido con filas-lista y acciones reales.
  // -------------------------------------------------------------------------
  // ACOGIDA: el gestor puede hospedar el Config Manager dentro de su tarjeta de
  // contenido (pasa a ser una pagina, no un modal aparte).
  const bool cfgHosted = (g_showModuleManager && s_mmPage == MmPageConfigs && s_mmHostReady);
  if (cfgHosted || g_showConfigManager || AppearAnim("cfgmgr") > 0.001f) {
    const float dtCfg = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
    // Entrada y salida con fundido: el cierre ya no es instantaneo.
    const float ce = cfgHosted
                         ? 1.0f
                         : Smooth01(EaseAppear("cfgmgr", g_showConfigManager, dtCfg, 6.0f, 9.0f));
    const int cfgSec = s_cfgSection;

    // Cache de perfiles en disco (CloudClient/configs/*.json), refresco 750ms.
    static std::vector<std::string> s_profCache;
    static double s_profNextScan = 0.0;
    const double nowScan = ImGui::GetTime();
    if (nowScan >= s_profNextScan) {
      s_profNextScan = nowScan + 0.75;
      s_profCache = Profiles::List();
    }
    // Cache de perfiles de Slinky y archivos locales, mismo refresco.
    static std::vector<CfgFileInfo> s_fileCache;
    static double s_fileNextScan = 0.0;
    if (nowScan >= s_fileNextScan) {
      s_fileNextScan = nowScan + 0.75;
      s_fileCache = CfgScanLocalFiles();
    }

    // ---- Acciones compartidas ----
    auto loadProfile = [&](const std::string& name) {
      if (Profiles::Load(name, s)) {
        s.menuOpen = true;
        s.menuKey = VK_RSHIFT;
        Config::Save(s);
        Sound::Play(Sound::Kind::Toggle);
        HUD::Notify("Perfil cargado", name, 2.5f, HUD::ToastKind::Success);
      } else {
        Sound::Play(Sound::Kind::Warn);
        HUD::Notify(T("Error al cargar"), name, 2.5f, HUD::ToastKind::Error);
      }
    };
    auto deleteProfile = [&](const std::string& name) {
      Profiles::Remove(name);
      if (s.activeProfile == name) s.activeProfile.clear();
      s_profNextScan = 0.0;
      Sound::Play(Sound::Kind::Warn);
      HUD::Notify(T("Config eliminada"), name, 2.5f, HUD::ToastKind::Warning);
    };
    auto loadDefaults = [&]() {
      const Settings::WindowLayout keep[9] = { s.clickGuiLayout, s.movementLayout, s.playerLayout,
        s.renderLayout, s.worldLayout, s.miscLayout, s.keybindLayout, s.profileLayout, s.themeLayout };
      const std::string keepUser = s.username;
      s = Settings{};
      s.clickGuiLayout = keep[0]; s.movementLayout = keep[1]; s.playerLayout = keep[2];
      s.renderLayout = keep[3]; s.worldLayout = keep[4]; s.miscLayout = keep[5];
      s.keybindLayout = keep[6]; s.profileLayout = keep[7]; s.themeLayout = keep[8];
      s.username = keepUser;
      s.activeProfile.clear();
      s.menuOpen = true;
      s.menuKey = VK_RSHIFT;
      Config::Save(s);
      Sound::Play(Sound::Kind::Warn);
      HUD::Notify(T("Valores por defecto"), T("Config restaurada a los valores de fabrica"));
    };
    auto saveMainConfig = [&]() {
      Config::Save(s);
      Sound::Play(Sound::Kind::Click);
      HUD::Notify(T("Config guardada"), "cloudclient.cfg", 2.5f, HUD::ToastKind::Success);
    };
    auto loadLocalFile = [&](const std::string& file) {
      const bool json = CfgLowerStr(std::filesystem::path(file).extension().string()) == ".json";
      const bool ok = json ? Config::LoadSlinkyProfile(s, file)
                           : (Config::Load(s, file), true);
      if (!ok) {
        Sound::Play(Sound::Kind::Warn);
        HUD::Notify(T("Error al cargar"), file, 2.5f, HUD::ToastKind::Error);
        return;
      }
      // Un archivo importado no es el perfil activo: evita que el autoguardado
      // lo sobrescriba sin que el usuario lo haya pedido.
      s.activeProfile.clear();
      s.menuOpen = true;
      s.menuKey = VK_RSHIFT;
      Sound::Play(Sound::Kind::Toggle);
      HUD::Notify(T("Config cargada"), file, 2.5f, HUD::ToastKind::Success);
    };
    auto deleteLocalFile = [&](const std::string& file) {
      std::error_code ec;
      std::filesystem::remove(std::filesystem::path(file), ec);
      s_fileNextScan = 0.0;
      Sound::Play(Sound::Kind::Warn);
      HUD::Notify(T("Archivo eliminado"), file, 2.5f, HUD::ToastKind::Warning);
    };

    // ---- Telon (scrim): SOLO sin acoger; clic fuera = cerrar ----
    if (!cfgHosted) {
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(disp);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    if (ImGui::Begin("##cfg_scrim", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus)) {
      ImDrawList* sd = ImGui::GetWindowDrawList();
      sd->AddRectFilled(ImVec2(0, 0), disp, IM_COL32(6, 9, 13, (int)(140 * ce)));
      // Sombra del modal pintada en el telon (fuera del clip del modal, asi las
      // esquinas quedan limpias sin artefactos de antialias).
      const float mWs = (std::min)(1000.0f, disp.x - 80.0f);
      const float mHs = (std::min)(640.0f, disp.y - 90.0f);
      const ImVec2 mPs((disp.x - mWs) * 0.5f, (disp.y - mHs) * 0.5f + (1.0f - ce) * 20.0f);
      sd->AddRectFilled(ImVec2(mPs.x, mPs.y + 3.0f), ImVec2(mPs.x + mWs, mPs.y + mHs + 6.0f),
                        C32(0, 0, 0, (int)(45 * ce)), 18.0f);
      if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered()) {
        g_showConfigManager = false;
        Sound::Play(Sound::Kind::Close);
        RestoreSavedOpenState();
      }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    }   // (fin del telon: solo sin acoger)

    // ---- Modal principal (o PAGINA acogida dentro del gestor) ----
    const float mW = cfgHosted ? s_mmHostSize.x : (std::min)(1000.0f, disp.x - 80.0f);
    const float mH = cfgHosted ? s_mmHostSize.y : (std::min)(640.0f, disp.y - 90.0f);
    const ImVec2 mPos = cfgHosted ? s_mmHostPos
                                  : ImVec2((disp.x - mW) * 0.5f,
                                           (disp.y - mH) * 0.5f + (1.0f - ce) * 20.0f);
    ImGui::SetNextWindowPos(mPos);
    ImGui::SetNextWindowSize(ImVec2(mW, mH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 22.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    if (ImGui::Begin("##config_manager", &g_showConfigManager,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar |
                     ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground)) {
      ImDrawList* d = ImGui::GetWindowDrawList();
      const int cfgVertexStart = d->VtxBuffer.Size;   // marca para el fundido
      if (ce < 0.999f) ImGui::BeginDisabled(true);    // sin clics mientras entra/sale
      ImVec2 p0 = ImGui::GetWindowPos();
      ImVec2 p1(p0.x + mW, p0.y + mH);

      // ---------- 0. Superficie solida ----------
      // Sin liquid glass: ni backdrop desenfocado, ni tinte esmerilado, ni
      // sheen especular. Solo la placa oscura y el contorno de las listas. Con el
      // gestor acogiendo la pagina no hay placa: la pone su tarjeta.
      const float cfgRound = cfgHosted ? 10.0f : 18.0f;
      if (!cfgHosted) {
        Visual::OuterGlow(ImGui::GetBackgroundDrawList(), p0, p1, 14.0f,
                          FadeCol(C32(0, 0, 0, 158), ce), 1.0f, 12.0f);
        d->AddRectFilled(p0, p1, C32(8, 8, 8, 214), cfgRound);
      }

      const float kHeadH = 48.0f;
      const float kSideW = 200.0f;
      const float kPad = 18.0f;
      const ImU32 TXT = C32(255, 255, 255, 255);
      const ImU32 SUB = C32(166, 172, 182, 255);
      const ImU32 DIM = C32(110, 116, 124, 255);
      const ImU32 LINE_COL = C32(255, 255, 255, 16);

      // ---------- 1. Cabecera = encabezado de las listas desplegables ----------
      // Shell oscuro + boton rojo insetado con el titulo (Changa One italic,
      // tracking + outline) y watermark de la nube recortado por el boton. Sin
      // minimizar ni cerrar: el modal sale con ESC o clic fuera.
      {
        const ImVec2 h0(p0.x, p0.y);
        const ImVec2 h1(p1.x, p0.y + kHeadH);
        d->AddRectFilled(h0, h1, C32(8, 8, 8, 205), cfgRound, ImDrawFlags_RoundCornersTop);

        // Boton rojo insetado (pad 5 + 6), a todo el ancho del modal.
        const ImVec2 rb0(h0.x + 5.0f, h0.y + 6.0f);
        const ImVec2 rb1(h1.x - 5.0f, h0.y + 6.0f + 36.0f);
        DrawRedNavItem(d, rb0, rb1, 0.0f, 1.0f);

        // Watermark del icono de la marca (la nube de la marca): GIRADO unos grados a
        // la derecha y mas grande que el boton, de modo que se sale del encuadre
        // y se recorta.
        {
          const ImVec2 wmC(rb1.x - 34.0f, (rb0.y + rb1.y) * 0.5f);
          d->PushClipRect(rb0, rb1, true);
          // 38 px de lado: las nubes de la marca, recortadas por el boton.
          Visual::DrawCloudIcon(d, wmC, 38.0f, C32(255, 255, 255, 96), ICON_ROT_MARK);
          d->PopClipRect();
        }

        // Titulo centrado en el boton rojo (sticker con tracking).
        ImFont* cfgHeadFont = HeadFont() ? HeadFont() : (LogoFont() ? LogoFont() : g_titleFont);
        if (cfgHeadFont) ImGui::PushFont(cfgHeadFont);
        {
          const char* up = T("CONFIG MANAGER");
          const float tw = CalcTrackedWidth(up, 0.5f);
          const float ty = rb0.y + (rb1.y - rb0.y - ImGui::GetTextLineHeight()) * 0.5f;
          DrawTrackedOutlinedText(d, ImVec2(rb0.x + (rb1.x - rb0.x - tw) * 0.5f, ty), up,
                                  C32(255, 255, 255, 255), C32(10, 4, 6, 230), 2, 0.5f);
        }
        if (cfgHeadFont) ImGui::PopFont();

        d->AddLine(ImVec2(p0.x, p0.y + kHeadH), ImVec2(p1.x, p0.y + kHeadH), LINE_COL, 1.0f);
      }

      // ---------- 2. Sidebar (SECCIONES) ----------
      // Misma estructura que CONTROLS del modal de Keybinds: etiqueta pequena,
      // filas-ficha y el activo como .nav-item rojo del navbar.
      {
        const float sx0 = p0.x, sy0 = p0.y + kHeadH;
        const float sx1 = p0.x + kSideW;
        d->AddLine(ImVec2(sx1, sy0), ImVec2(sx1, p1.y), LINE_COL, 1.0f);

        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(sx0 + 18.0f, sy0 + 16.0f), DIM, T("SECCIONES"));
        if (g_smallFont) ImGui::PopFont();

        // Watermark de cada fila: icono al lado DERECHO, GIRADO unos grados a la
        // DERECHA (positivo = horario) y mas grande que la fila, asi se sale de
        // su encuadre y se recorta igual que el encabezado del modal, CONTROLS
        // y las listas.
        auto cfgSideGlyph = [&](ImVec2 gr0, ImVec2 gr1, ImWchar fa,
                                void (*fb)(ImDrawList*, ImVec2, float, ImU32), ImU32 col) {
          const ImVec2 wc(gr1.x - 26.0f, (gr0.y + gr1.y) * 0.5f);
          d->PushClipRect(gr0, gr1, true);
          if (g_iconFont) {
            DrawFontIcon(d, g_iconFont, fa, wc, 44.0f, col, ICON_ROT_MARK);
          } else if (fb) {
            fb(d, wc, 36.0f, col);
          }
          d->PopClipRect();
        };

        const int sideCounts[3] = { (int)s_profCache.size(), (int)s_fileCache.size(), 0 };
        const char* sideLabels[3] = { T("Perfiles"), T("Archivos"), T("Ajustes") };
        const ImWchar sideFa[3] = { (ImWchar)0xf007, (ImWchar)0xf07b, (ImWchar)0xf013 };
        static void (*sideFb[3])(ImDrawList*, ImVec2, float, ImU32) =
          { DrawIconPlayer, DrawIconFolder, DrawIconSettings };

        for (int i = 0; i < 3; i++) {
          const ImVec2 r0(sx0 + 10.0f, sy0 + 34.0f + (float)i * 38.0f);
          const ImVec2 r1(sx1 - 10.0f, sy0 + 64.0f + (float)i * 38.0f);
          const bool act = (cfgSec == i);
          const bool hov = ImGui::IsMouseHoveringRect(r0, r1);
          char sideId[24];
          snprintf(sideId, sizeof(sideId), "cfgside%d", i);
          float& hph = HoverAnim(sideId);
          EaseHover(hph, hov, dtCfg);
          if (hov) Sound::Hover(sideId);
          const float he = Smooth01(hph);

          if (act) {
            DrawRedNavItem(d, r0, r1, he, 1.0f);
            cfgSideGlyph(r0, r1, sideFa[i], sideFb[i], C32(255, 255, 255, 118));
            if (g_boldFont) ImGui::PushFont(g_boldFont);
            {
              const ImVec2 ts = ImGui::CalcTextSize(sideLabels[i]);
              const ImVec2 tp(r0.x + 18.0f, (r0.y + r1.y - ts.y) * 0.5f);
              d->AddText(ImVec2(tp.x, tp.y + 1.0f), C32(0, 0, 0, 130), sideLabels[i]);
              d->AddText(tp, TXT, sideLabels[i]);
            }
            if (g_boldFont) ImGui::PopFont();
          } else {
            d->AddRectFilled(r0, r1, hov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
            d->AddRect(r0, r1, hov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
            cfgSideGlyph(r0, r1, sideFa[i], sideFb[i], C32(255, 255, 255, hov ? 122 : 66));
            if (g_bodyFont) ImGui::PushFont(g_bodyFont);
            {
              const ImVec2 ts = ImGui::CalcTextSize(sideLabels[i]);
              d->AddText(ImVec2(r0.x + 18.0f, (r0.y + r1.y - ts.y) * 0.5f),
                         hov ? SUB_LABEL_HOV : SUB_LABEL, sideLabels[i]);
            }
            if (g_bodyFont) ImGui::PopFont();
          }

          if (sideCounts[i] > 0) {
            if (g_monoFont) ImGui::PushFont(g_monoFont);
            char cnt[8];
            snprintf(cnt, sizeof(cnt), "%d", sideCounts[i]);
            const ImVec2 csz = ImGui::CalcTextSize(cnt);
            d->AddText(ImVec2(r1.x - 12.0f - csz.x, (r0.y + r1.y - csz.y) * 0.5f),
                       act ? C32(255, 255, 255, 170) : DIM, cnt);
            if (g_monoFont) ImGui::PopFont();
          }

          if (hov && ImGui::IsMouseClicked(0) && !act) {
            s_cfgSection = i;
            s_cfgSearch[0] = 0;
            Sound::Play(Sound::Kind::Click);
          }
        }

        // Acciones de mantenimiento (base del sidebar), lenguaje de ficha + watermark.
        const float by = p1.y - 112.0f;
        d->AddLine(ImVec2(sx0 + 10.0f, by - 14.0f), ImVec2(sx1 - 10.0f, by - 14.0f), LINE_COL, 1.0f);
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(sx0 + 18.0f, by - 36.0f), DIM, "MANTENIMIENTO");
        if (g_smallFont) ImGui::PopFont();

        struct SideAct {
          const char* label;
          ImWchar fa;
          void (*fb)(ImDrawList*, ImVec2, float, ImU32);
        };
        const SideAct sacts[2] = {
          { T("Restaurar defaults"), (ImWchar)0xf0e2, DrawIconReset },
          { T("Guardar ahora"),      (ImWchar)0xf0c7, DrawIconCheck },
        };
        for (int i = 0; i < 2; i++) {
          const ImVec2 a0(sx0 + 10.0f, by + (float)i * 38.0f);
          const ImVec2 a1(sx1 - 10.0f, a0.y + 32.0f);
          const bool ah = ImGui::IsMouseHoveringRect(a0, a1);
          char aid[24];
          snprintf(aid, sizeof(aid), "cfgsideact%d", i);
          float& aph = HoverAnim(aid);
          EaseHover(aph, ah, dtCfg);
          if (ah) Sound::Hover(aid);
          d->AddRectFilled(a0, a1, ah ? SUB_CARD_HOV : SUB_CARD, 7.0f);
          d->AddRect(a0, a1, ah ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
          // Icono de la fila: watermark girado a la derecha, recortado.
          cfgSideGlyph(a0, a1, sacts[i].fa, sacts[i].fb,
                       C32(255, 255, 255, ah ? 112 : 58));
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          {
            const ImVec2 ts = ImGui::CalcTextSize(sacts[i].label);
            d->AddText(ImVec2(a0.x + 16.0f, (a0.y + a1.y - ts.y) * 0.5f),
                       ah ? SUB_LABEL_HOV : SUB_LABEL, sacts[i].label);
          }
          if (g_bodyFont) ImGui::PopFont();
          if (ah && ImGui::IsMouseClicked(0)) {
            if (i == 0) loadDefaults();
            else saveMainConfig();
          }
        }

        if (g_monoFont) ImGui::PushFont(g_monoFont);
        d->AddText(ImVec2(sx0 + 10.0f, by + 82.0f), DIM, "cloudclient.cfg");
        if (g_monoFont) ImGui::PopFont();
      }
      // ---------- Contenido ----------
      {
        const float cx0 = p0.x + kSideW + kPad;
        const float cx1 = p1.x - kPad;
        const float cw = cx1 - cx0;
        float cy = p0.y + kHeadH + 14.0f;

        // ---------- 3. Encabezado de seccion (como el de las listas) ----------
        const char* secTitle = cfgSec == 0 ? T("Mis perfiles") : cfgSec == 1 ? T("Archivos locales") : T("Ajustes");
        const char* secSub = cfgSec == 0 ? T("Guarda y carga estados completos de tus modulos.")
                           : cfgSec == 1 ? T("Perfiles .json de Slinky y archivos .cfg locales.")
                           : T("Mantenimiento de la configuracion de Cloud Client.");
        const ImWchar secFa = cfgSec == 0 ? (ImWchar)0xf007 : cfgSec == 1 ? (ImWchar)0xf07b : (ImWchar)0xf013;
        void (*secFb)(ImDrawList*, ImVec2, float, ImU32) =
          cfgSec == 0 ? DrawIconPlayer : cfgSec == 1 ? DrawIconFolder : DrawIconSettings;
        {
          const ImVec2 t0(cx0, cy), t1(cx1, cy + 34.0f);
          d->AddRectFilled(t0, t1, C32(8, 8, 8, 205), 7.0f);
          d->AddRect(t0, t1, SUB_EDGE, 7.0f, 1.0f, 0);
          // Watermark del encabezado: grande, girado a la derecha y recortado.
          {
            const ImVec2 wc(t1.x - 26.0f, (t0.y + t1.y) * 0.5f);
            d->PushClipRect(t0, t1, true);
            if (g_iconFont) DrawFontIcon(d, g_iconFont, secFa, wc, 42.0f, C32(255, 255, 255, 52), ICON_ROT_MARK);
            else secFb(d, wc, 34.0f, C32(255, 255, 255, 52));
            d->PopClipRect();
          }
          if (g_boldFont) ImGui::PushFont(g_boldFont);
          {
            const ImVec2 ts = ImGui::CalcTextSize(secTitle);
            d->AddText(ImVec2(t0.x + 16.0f, (t0.y + t1.y - ts.y) * 0.5f), TXT, secTitle);
          }
          if (g_boldFont) ImGui::PopFont();
          cy += 42.0f;
        }

        // Subtitulo (izq) + buscador (der) en la misma banda.
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(cx0, cy + 8.0f), SUB_MUTED, secSub);
        if (g_smallFont) ImGui::PopFont();

        // Buscador (filtrado real por nombre y descripcion)
        {
          const float sw = (std::min)(250.0f, cw * 0.42f);
          const ImVec2 sr0(cx1 - sw, cy), sr1(cx1, cy + 28.0f);
          ImGui::SetCursorScreenPos(sr0);
          ImGui::PushStyleColor(ImGuiCol_FrameBg, SUB_CARD);
          ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, SUB_CARD_HOV);
          ImGui::PushStyleColor(ImGuiCol_FrameBgActive, SUB_CARD_HOV);
          ImGui::PushStyleColor(ImGuiCol_Text, TXT);
          ImGui::PushStyleColor(ImGuiCol_TextDisabled, SUB_MUTED);
          ImGui::PushStyleColor(ImGuiCol_Border, SUB_EDGE);
          ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f);
          ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
          ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(30.0f, 6.0f));
          ImGui::PushItemWidth(sw);
          ImGui::InputTextWithHint("##cfg_search", T("Buscar..."), s_cfgSearch, sizeof(s_cfgSearch));
          ImGui::PopItemWidth();
          ImGui::PopStyleVar(3);
          ImGui::PopStyleColor(6);
          DrawIconSearch(d, ImVec2(sr0.x + 13.0f, (sr0.y + sr1.y) * 0.5f), 13.0f, SUB_MUTED);
        }
        cy += 40.0f;

        // [Perfiles] Guardar el estado actual como nueva config (accion primaria).
        if (cfgSec == 0) {
          ImGui::SetCursorScreenPos(ImVec2(cx0, cy));
          ImGui::PushStyleColor(ImGuiCol_FrameBg, SUB_CARD);
          ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, SUB_CARD_HOV);
          ImGui::PushStyleColor(ImGuiCol_FrameBgActive, SUB_CARD_HOV);
          ImGui::PushStyleColor(ImGuiCol_Text, TXT);
          ImGui::PushStyleColor(ImGuiCol_TextDisabled, SUB_MUTED);
          ImGui::PushStyleColor(ImGuiCol_Border, SUB_EDGE);
          ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f);
          ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
          ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 7.0f));
          ImGui::PushItemWidth(cw - 162.0f);
          ImGui::InputTextWithHint("##cfg_save", T("Nombre de la config..."), s_cfgSaveBuf, sizeof(s_cfgSaveBuf));
          ImGui::PopItemWidth();
          ImGui::PopStyleVar(3);
          ImGui::PopStyleColor(6);

          const ImVec2 b0(cx1 - 150.0f, cy), b1(cx1, cy + 32.0f);
          const bool bh0 = ImGui::IsMouseHoveringRect(b0, b1);
          float& bph = HoverAnim("cfgsavecur");
          EaseHover(bph, bh0, dtCfg);
          if (bh0) Sound::Hover("cfgsavecur");
          DrawRedNavItem(d, b0, b1, Smooth01(bph), 1.0f);
          if (g_bodyFont) ImGui::PushFont(g_bodyFont);
          {
            const char* lbl = T("Guardar actual");
            const ImVec2 bsz = ImGui::CalcTextSize(lbl);
            const ImVec2 bp(b0.x + (150.0f - bsz.x) * 0.5f, b0.y + (32.0f - bsz.y) * 0.5f);
            d->AddText(ImVec2(bp.x, bp.y + 1.0f), C32(0, 0, 0, 130), lbl);
            d->AddText(bp, TXT, lbl);
          }
          if (g_bodyFont) ImGui::PopFont();
          if (bh0 && ImGui::IsMouseClicked(0)) {
            std::string nm = CfgTrim(s_cfgSaveBuf);
            if (!nm.empty() && Profiles::Save(nm, s)) {
              s_cfgSaveBuf[0] = 0;
              s_profNextScan = 0.0;
              Sound::Play(Sound::Kind::Click);
              HUD::Notify(T("Config guardada"), nm, 2.5f, HUD::ToastKind::Success);
            } else {
              Sound::Play(Sound::Kind::Warn);
              HUD::Notify(T("Nombre no valido"), T("Usa letras, numeros, espacio, - o _"), 2.5f, HUD::ToastKind::Warning);
            }
          }
          cy += 46.0f;
        }

        // [Ajustes] Acciones reales de mantenimiento (sin datos inventados).
        if (cfgSec == 2) {
          struct Act {
            const char* title;
            const char* desc;
            ImWchar fa;
            void (*fb)(ImDrawList*, ImVec2, float, ImU32);
          };
          const Act acts[2] = {
            { T("Restaurar valores de fabrica"), T("Vuelve todos los modulos y ajustes visuales a su estado inicial."),
              (ImWchar)0xf0e2, DrawIconReset },
            { T("Guardar config principal"), T("Escribe tu estado actual en cloudclient.cfg (se carga al inyectar)."),
              (ImWchar)0xf0c7, DrawIconCheck },
          };
          for (int i = 0; i < 2; i++) {
            const ImVec2 a0(cx0, cy), a1(cx1, cy + 54.0f);
            const bool ah = ImGui::IsMouseHoveringRect(a0, a1);
            char aid[24];
            snprintf(aid, sizeof(aid), "cfgact%d", i);
            float& aph = HoverAnim(aid);
            EaseHover(aph, ah, dtCfg);
            if (ah) Sound::Hover(aid);
            const float ae = Smooth01(aph);
            d->AddRectFilled(a0, a1, ah ? SUB_CARD_HOV : SUB_CARD, 7.0f);
            d->AddRect(a0, a1, ah ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
            // Mini icono a la izquierda, titulo + descripcion, watermark a la derecha.
            if (g_iconFont) {
              DrawFontIcon(d, g_iconFont, acts[i].fa, ImVec2(cx0 + 22.0f, cy + 27.0f), 15.0f,
                           ah ? TXT : SUB, 0.0f);
            } else {
              acts[i].fb(d, ImVec2(cx0 + 22.0f, cy + 27.0f), 13.0f, ah ? TXT : SUB);
            }
            {
              const ImVec2 wc(cx1 - 28.0f, cy + 27.0f);
              d->PushClipRect(a0, a1, true);
              if (g_iconFont) DrawFontIcon(d, g_iconFont, acts[i].fa, wc, 52.0f,
                                           C32(255, 255, 255, ae > 0.01f ? (int)(46 + 34 * ae) : 34), ICON_ROT_MARK);
              else acts[i].fb(d, wc, 34.0f, C32(255, 255, 255, 40));
              d->PopClipRect();
            }
            if (g_boldFont) ImGui::PushFont(g_boldFont);
            d->AddText(ImVec2(cx0 + 42.0f, cy + 10.0f), TXT, acts[i].title);
            if (g_boldFont) ImGui::PopFont();
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            d->AddText(ImVec2(cx0 + 42.0f, cy + 30.0f), SUB_MUTED,
                       CfgTruncText(acts[i].desc, cw - 130.0f, false).c_str());
            if (g_smallFont) ImGui::PopFont();
            if (ah && ImGui::IsMouseClicked(0)) {
              if (i == 0) loadDefaults();
              else saveMainConfig();
            }
            cy += 62.0f;
          }
          if (g_monoFont) ImGui::PushFont(g_monoFont);
          char info[128];
          snprintf(info, sizeof(info), T("perfiles: %d   -   archivos: %d   -   cliente: Cloud Client v%s"),
                   (int)s_profCache.size(), (int)s_fileCache.size(), Stats::kVersion);
          d->AddText(ImVec2(cx0, cy + 2.0f), DIM, info);
          if (g_monoFont) ImGui::PopFont();
        }

        // Grid de tarjetas (scroll) — Perfiles y Archivos
        if (cfgSec != 2) {
          // ---------- 4. Salida de la lista (scroll) ----------
          const float listH = (std::max)(80.0f, p1.y - 16.0f - cy);
          ImGui::SetCursorScreenPos(ImVec2(cx0, cy));
          ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, C32(0, 0, 0, 0));
          ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, C32(255, 255, 255, 44));
          ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, C32(255, 255, 255, 70));
          ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, C32(255, 255, 255, 95));
          ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 4.0f);
          ImGui::BeginChild("##cfg_grid", ImVec2(cw, listH), false, 0);
          ImDrawList* gd = ImGui::GetWindowDrawList();
          const ImVec2 gOrigin = ImGui::GetCursorScreenPos();
          const bool cfgTableHot = !ImGui::IsAnyItemActive();

          // kind: 0 perfil propio | 1 archivo local | 2 config principal |
          //       3 perfil de Slinky (solo lectura, no se borra desde aqui).
          struct Card { std::string id, title, desc, metaL, metaR; int kind; bool deletable; };
          std::vector<Card> cards;
          if (cfgSec == 0) {
            for (const auto& nm : s_profCache) {
              std::string when, size;
              std::time_t stamp;
              CfgStatPath(CfgProfilePath(nm), when, size, stamp);
              cards.push_back({ nm, nm, T("Perfil guardado con el estado actual de tus modulos."),
                                when, size, 0, true });
            }
          } else {
            for (const auto& f : s_fileCache) {
              const char* ds = f.isMain ? T("Config principal del cliente: se carga al inyectar.")
                             : f.external ? T("Perfil nativo de Slinky (se importa, no se modifica).")
                                          : T("Archivo de configuracion en la carpeta del juego.");
              cards.push_back({ f.file, f.title, ds, f.when, f.size,
                                f.isMain ? 2 : (f.external ? 3 : 1), !f.isMain && !f.external });
            }
          }
          // Filtro de busqueda
          if (s_cfgSearch[0]) {
            const std::string q = CfgLower(s_cfgSearch);
            std::vector<Card> filtered;
            for (const auto& c : cards) {
              if (CfgLower(c.title).find(q) != std::string::npos ||
                  CfgLower(c.desc).find(q) != std::string::npos) {
                filtered.push_back(c);
              }
            }
            cards.swap(filtered);
          }

          const float rowH = 52.0f;
          const float rowGap = 8.0f;
          const int n = (int)cards.size();

          // Columna de acciones (derecha): [ Cargar/Recargar ] [ basura ]
          const float trashW = 30.0f;
          const float loadW  = 88.0f;
          const float btnY   = 13.0f;
          const float btnH   = 26.0f;

          for (int idx = 0; idx < n; idx++) {
            Card& c = cards[idx];
            const bool isMain = (c.kind == 2);
            const bool isExternal = (c.kind == 3);
            const ImVec2 cp(gOrigin.x, gOrigin.y + idx * (rowH + rowGap));
            const ImVec2 cMax(gOrigin.x + cw, cp.y + rowH);
            char hid[32];
            snprintf(hid, sizeof(hid), "cfgrow%d", idx);
            float& ph = HoverAnim(hid);
            const bool hov = cfgTableHot && ImGui::IsMouseHoveringRect(cp, cMax);
            EaseHover(ph, hov, dtCfg);
            if (hov) Sound::Hover(hid);
            const float he = Smooth01(ph);

            // Fila = tarjeta oscura r7 con filo claro (lenguaje de las listas).
            gd->AddRectFilled(cp, cMax, hov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
            gd->AddRect(cp, cMax, hov ? SUB_EDGE_HOV : SUB_EDGE, 7.0f, 1.0f, 0);
            // Acento rojo del navbar a la izquierda mientras la fila esta en hover.
            if (he > 0.01f) {
              gd->AddRectFilled(ImVec2(cp.x + 1.0f, cp.y + 9.0f), ImVec2(cp.x + 3.0f, cMax.y - 9.0f),
                                FadeCol(SUB_RED, he), 1.0f);
            }

            const ImWchar rowFa = c.kind == 0 ? (ImWchar)0xf007
                                : isMain ? (ImWchar)0xf0c2 : (ImWchar)0xf07b;

            // Watermark de la fila: icono grande GIRADO a la derecha y recortado
            // por el encuadre, por detras de la columna de acciones.
            {
              const ImVec2 wc(cMax.x - 232.0f, (cp.y + cMax.y) * 0.5f);
              gd->PushClipRect(cp, cMax, true);
              if (g_iconFont) {
                DrawFontIcon(gd, g_iconFont, rowFa, wc, 56.0f,
                             C32(255, 255, 255, hov ? 34 : 20), ICON_ROT_MARK);
              }
              gd->PopClipRect();
            }

            // 1. Columna principal: mini icono + titulo + descripcion.
            {
              const ImVec2 mic(cp.x + 20.0f, cp.y + rowH * 0.5f);
              const ImU32 micCol = isMain ? SUB_RED : (hov ? SUB_LABEL_HOV : SUB_MUTED);
              if (g_iconFont) DrawFontIcon(gd, g_iconFont, rowFa, mic, 15.0f, micCol, 0.0f);
              else if (c.kind == 0) DrawIconPlayer(gd, mic, 14.0f, micCol);
              else DrawIconFolder(gd, mic, 14.0f, micCol);
            }
            if (g_boldFont) ImGui::PushFont(g_boldFont);
            gd->AddText(ImVec2(cp.x + 40.0f, cp.y + 9.0f), TXT,
                        CfgTruncText(c.title, cw - 400.0f, false).c_str());
            if (g_boldFont) ImGui::PopFont();
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            gd->AddText(ImVec2(cp.x + 40.0f, cp.y + 28.0f), SUB_MUTED,
                        CfgTruncText(c.desc, cw - 400.0f, false).c_str());
            if (g_smallFont) ImGui::PopFont();

            // 2. Botones de la fila.
            const ImVec2 x0(cMax.x - 14.0f - trashW, cp.y + btnY);
            const ImVec2 x1(cMax.x - 14.0f, x0.y + btnH);
            const ImVec2 l1(x0.x - 8.0f, x1.y);
            const ImVec2 l0(l1.x - loadW, l1.y - btnH);

            // 3. Metadata REAL (fecha + tamano) y chip de tipo, alineados a la derecha.
            if (g_monoFont) ImGui::PushFont(g_monoFont);
            {
              const float mr = l0.x - 14.0f;
              const ImVec2 wDate = ImGui::CalcTextSize(c.metaL.c_str());
              const ImVec2 wSize = ImGui::CalcTextSize(c.metaR.c_str());
              gd->AddText(ImVec2(mr - wSize.x, cp.y + 11.0f), DIM, c.metaR.c_str());
              gd->AddText(ImVec2(mr - wSize.x - 14.0f - wDate.x, cp.y + 11.0f), DIM, c.metaL.c_str());
              const char* kindLbl = c.kind == 0 ? T("PERFIL")
                                  : isMain ? "PRINCIPAL"
                                  : isExternal ? "SLINKY" : "LOCAL";
              const ImVec2 wKind = ImGui::CalcTextSize(kindLbl);
              gd->AddText(ImVec2(mr - wKind.x, cp.y + 29.0f), isMain ? SUB_RED : SUB_MUTED, kindLbl);
            }
            if (g_monoFont) ImGui::PopFont();
            // Boton principal de la fila: Cargar / Recargar.
            char lid[32];
            snprintf(lid, sizeof(lid), "cfgload%d", idx);
            float& lph = HoverAnim(lid);
            const bool lh2 = cfgTableHot && ImGui::IsMouseHoveringRect(l0, l1);
            EaseHover(lph, lh2, dtCfg);
            if (lh2) Sound::Hover(lid);
            if (isMain) {
              if (g_visualTheme.glow > 0.01f) {
                Visual::OuterGlow(gd, l0, l1, 5.0f,
                                  WithA(SUB_RED, (int)(58 * g_visualTheme.glow *
                                                             (0.45f + 0.55f * Smooth01(lph)))), 1.0f, 3.0f);
              }
              gd->AddRectFilled(l0, l1, SUB_RED, 6.0f);
              gd->AddRect(l0, l1, C32(0, 0, 0, 150), 6.0f, 1.0f, 0);
              gd->AddLine(ImVec2(l0.x + 4.0f, l0.y + 0.5f), ImVec2(l1.x - 4.0f, l0.y + 0.5f),
                          C32(255, 255, 255, 90), 1.0f);
            } else {
              gd->AddRectFilled(l0, l1, lh2 ? SUB_CARD_HOV : SUB_TRACK, 6.0f);
              gd->AddRect(l0, l1, lh2 ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
            }
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            {
              const char* lbl = isMain ? "Recargar" : T("Cargar");
              const ImU32 lcol = isMain ? C32(255, 255, 255, 255)
                                        : (lh2 ? SUB_LABEL_HOV : SUB_LABEL);
              const ImVec2 mic(l0.x + 15.0f, (l0.y + l1.y) * 0.5f);
              if (g_iconFont) DrawFontIcon(gd, g_iconFont, (ImWchar)0xf019, mic, 13.0f, lcol, 0.0f);
              else DrawIconDownload(gd, mic, 12.0f, lcol);
              gd->AddText(ImVec2(l0.x + 28.0f, l0.y + (btnH - ImGui::GetTextLineHeight()) * 0.5f), lcol, lbl);
            }
            if (g_smallFont) ImGui::PopFont();
            if (lh2 && ImGui::IsMouseClicked(0)) {
              if (c.kind == 0) {
                loadProfile(c.id);
              } else if (isMain) {
                Config::Load(s);
                s.menuOpen = true;
                s.menuKey = VK_RSHIFT;
                Sound::Play(Sound::Kind::Toggle);
                HUD::Notify(T("Config recargada"), "cloudclient.cfg", 2.5f, HUD::ToastKind::Success);
              } else {
                loadLocalFile(c.id);
              }
            }

            // Eliminar (solo archivos propios; nunca la config principal ni
            // los perfiles nativos de Slinky, que viven en su carpeta).
            if (c.deletable) {
              char xid[32];
              snprintf(xid, sizeof(xid), "cfgdel%d", idx);
              float& xph = HoverAnim(xid);
              const bool xh = cfgTableHot && ImGui::IsMouseHoveringRect(x0, x1);
              EaseHover(xph, xh, dtCfg);
              if (xh) Sound::Hover(xid);
              const float xe = Smooth01(xph);
              gd->AddRectFilled(x0, x1, xe > 0.01f ? FadeCol(DANGER_TRASH_FILL, xe) : SUB_TRACK, 6.0f);
              gd->AddRect(x0, x1, xe > 0.01f ? FadeCol(DANGER_TRASH_EDGE, xe) : SUB_TRACK_EDGE,
                          6.0f, 1.0f, 0);
              DrawIconTrash(gd, ImVec2((x0.x + x1.x) * 0.5f, (x0.y + x1.y) * 0.5f), 12.0f,
                            xe > 0.01f ? DANGER_TRASH_ICON : SUB_MUTED);
              if (xh && ImGui::IsMouseClicked(0)) {
                if (c.kind == 0) deleteProfile(c.id);
                else deleteLocalFile(c.id);
              }
            }
          }

          // Estado vacio compacto: no compite con la acción (el primario
          // T("Guardar actual") manda; el vacío solo orienta).
          if (n == 0) {
            const float eh = 64.0f;
            const ImVec2 e0(gOrigin.x, gOrigin.y + 4.0f), e1(gOrigin.x + cw, gOrigin.y + 4.0f + eh);
            const ImU32 dashCol = C32(255, 255, 255, 40);
            auto dashH = [&](float y, float x0, float x1) {
              float x = x0;
              while (x < x1) { float e2 = (std::min)(x + 4.0f, x1); gd->AddLine(ImVec2(x, y), ImVec2(e2, y), dashCol, 1.0f); x = e2 + 3.5f; }
            };
            auto dashV = [&](float x, float y0, float y1) {
              float y = y0;
              while (y < y1) { float e2 = (std::min)(y + 4.0f, y1); gd->AddLine(ImVec2(x, y), ImVec2(x, e2), dashCol, 1.0f); y = e2 + 3.5f; }
            };
            dashH(e0.y, e0.x + 5.0f, e1.x - 5.0f);
            dashH(e1.y, e0.x + 5.0f, e1.x - 5.0f);
            dashV(e0.x, e0.y + 5.0f, e1.y - 5.0f);
            dashV(e1.x, e0.y + 5.0f, e1.y - 5.0f);
            const char* msg = cfgSec == 0 ? T("Guarda tu primera config desde el panel de arriba.")
                            : T("No hay perfiles .json ni archivos .cfg compatibles.");
            if (s_cfgSearch[0]) msg = T("Sin resultados para tu busqueda.");
            if (g_bodyFont) ImGui::PushFont(g_bodyFont);
            const ImVec2 msz = ImGui::CalcTextSize(msg);
            gd->AddText(ImVec2((e0.x + e1.x - msz.x) * 0.5f, (e0.y + e1.y) * 0.5f - 7.0f), SUB_MUTED, msg);
            if (g_bodyFont) ImGui::PopFont();
          }

          // Altura total para que la rueda del raton haga scroll de la lista
          ImGui::Dummy(ImVec2(cw, (float)n * (rowH + rowGap) + 4.0f));
          ImGui::EndChild();
          ImGui::PopStyleVar();
          ImGui::PopStyleColor(4);
        }
      }
      // ---------- 5. Contorno del modal ----------
      // Mismo filo que el panel de las listas desplegables: blanco 22 (1px) +
      // outline gris oscuro 58,60,66,210 (1.5px), por encima de todo el contenido.
      d->AddRect(p0, p1, C32(255, 255, 255, 22), cfgRound, 1.0f, 0);
      d->AddRect(p0, p1, C32(58, 60, 66, 210), cfgRound, 1.5f, 0);

      if (ce < 0.999f) ImGui::EndDisabled();
      // Fundido del modal completo (placa, cabecera, sidebar, listas y controles).
      FadeVertsFrom(d, cfgVertexStart, ce);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
  }

// -------------------------------------------------------------------------
  // 14. BUSCADOR / COMMAND BAR (Ctrl+F / Dock)
  //     REDISENO 2026-09-18. Ya no es un modal centrado de vidrio: al pulsar
  //     BUSCAR se despliega una BARRA LARGA justo ENCIMA DEL NAVBAR y, al
  //     escribir, el panel de resultados crece HACIA ARRIBA desde la barra.
  //     Nada de glassmorphism: placa solida 8,8,8 + filo + outline 58,60,66,
  //     el mismo acabado que los modales.
  //     - Respeta el keep-out: la barra vive sobre el dock y el panel nunca
  //       invade la barra superior (ko.top).
  //     - Busqueda multi-palabra con puntuacion (AND de todos los terminos,
  //       nombre > id > categoria > descripcion) y resaltado del acierto.
  //     - Filtros reales: categoria (7 opciones) y estado (todas/activadas/
  //       desactivadas), con resumen y boton de reinicio.
  // -------------------------------------------------------------------------
  if (g_showSpotlight || AppearAnim("spotlight") > 0.001f) {
    const float dtSp = ImGui::GetIO().DeltaTime > 0.0f ? ImGui::GetIO().DeltaTime : 0.016f;
    const float se = Smooth01(EaseAppear("spotlight", g_showSpotlight, dtSp, 12.0f, 15.0f));

    // Estado de interfaz de la barra (solo sesion). Los filtros y su fila
    // viven a nivel de archivo: los resetean los puntos de entrada (dock y
    // Ctrl+F) para que el buscador nazca sin filtros.
    static float s_spPanelH = 0.0f;   // alto animado del panel (sube al buscar)

    const char* spCatNames[7] = { T("Todas"), T("Combate"), T("Movimiento"), "Player",
                                  T("Render"), T("Mundo"), T("Misc") };
    const char* spStateNames[3] = { T("Todas"), T("Activadas"), T("Desactivadas") };
    const char* catNamesEs[6] = { T("Combate"), T("Movimiento"), "Player", T("Render"), T("Mundo"), T("Misc") };
    const ImU32 catColors[6] = {
      C32(255, 107, 107, 255),  // Combate
      C32(51, 217, 178, 255),   // Movimiento
      C32(255, 177, 66, 255),   // Player
      C32(165, 94, 234, 255),   // Render
      C32(52, 152, 219, 255),   // Mundo
      C32(113, 128, 147, 255)   // Misc
    };

    // ---- Geometria: barra sobre el navbar, panel creciendo hacia arriba ----
    const BarKeepOut koSp = ComputeBarKeepOut(disp);
    const float barH = 46.0f;
    const float barW = (std::min)(820.0f, disp.x - 60.0f);
    const float barX = floorf((disp.x - barW) * 0.5f);
    const float barY = koSp.bottom - barH;          // justo encima del dock
    const float gapBH = 6.0f;
    const float maxPanelH = (std::max)(0.0f, (barY - gapBH) - koSp.top);

    const ImU32 TXT = C32(245, 248, 250, 255);
    const ImU32 SUB = C32(148, 155, 166, 255);
    const ImU32 MUTED = C32(100, 112, 128, 255);

    // ---- Filtrado + puntuacion (mejora real de la logica de busqueda) ----
    // Multi-palabra: TODAS las palabras deben aparecer en algun campo (AND), a
    // diferencia del "substring" unico anterior, que fallaba con "esp box".
    std::string q = CfgLower(s_spotlightSearch);
    const bool spSearching = (!q.empty() || s_spCat != 0 || s_spState != 0);

    struct SpItem {
      int index;
      int score;
      int cat;
      const char* catName;
      ImU32 catCol;
      int hitPos;      // posicion del primer acierto en el nombre (-1 = ninguna)
      int hitLen;
    };
    std::vector<SpItem> matches;
    matches.reserve(totalMods);

    auto scoreOf = [](const std::string& query, const std::string& name, const std::string& id,
                      const std::string& desc, const std::string& cat, int& hitPos, int& hitLen) -> int {
      hitPos = -1; hitLen = 0;
      if (query.empty()) return 1;
      int total = 0;
      size_t start = 0;
      while (start <= query.size()) {
        const size_t sp = query.find(' ', start);
        const std::string tok = query.substr(start, (sp == std::string::npos ? query.size() : sp) - start);
        start = (sp == std::string::npos) ? query.size() + 1 : sp + 1;
        if (tok.empty()) continue;
        int best = 0;
        const size_t pn = name.find(tok);
        if (pn != std::string::npos) {
          // Nombre: exacto > empieza por > contiene (y cuanto antes, mejor).
          best = (pn == 0) ? ((name == tok) ? 1200 : 900)
                           : (600 - (int)(std::min)(pn, (size_t)60) * 2);
          if (hitPos < 0) { hitPos = (int)pn; hitLen = (int)tok.size(); }
        }
        const size_t pi = id.find(tok);
        if (pi != std::string::npos) {
          best = (std::max)(best, (pi == 0) ? 700 : (420 - (int)(std::min)(pi, (size_t)60) * 2));
        }
        if (cat.find(tok) != std::string::npos) best = (std::max)(best, 260);
        if (desc.find(tok) != std::string::npos) best = (std::max)(best, 140);
        // Una palabra sin ninguna coincidencia descarta el modulo.
        if (best == 0) return 0;
        total += best;
      }
      if (name == query) total += 400;                 // nombre completo
      total += (int)(20 - (std::min)(name.size(), (size_t)20));  // nombres cortos primero
      return total;
    };

    for (int m = 0; m < totalMods; m++) {
      const auto& mod = allModules[m];
      const int cIdx = (mod.cat >= 0 && mod.cat < 6) ? mod.cat : 5;
      if (s_spCat != 0 && cIdx != s_spCat - 1) continue;   // filtro de categoria
      const bool en = *(mod.pEnabled);                     // filtro de estado
      if (s_spState == 1 && !en) continue;
      if (s_spState == 2 && en) continue;

      int hitPos = -1, hitLen = 0;
      const int score = scoreOf(q, CfgLower(mod.name), CfgLower(mod.id), CfgLower(mod.desc),
                                CfgLower(catNamesEs[cIdx]), hitPos, hitLen);
      if (score == 0) continue;
      matches.push_back({ m, score, cIdx, catNamesEs[cIdx], catColors[cIdx], hitPos, hitLen });
    }
    // Orden por relevancia; en empate se conserva el orden original (stable_sort).
    std::stable_sort(matches.begin(), matches.end(),
                     [](const SpItem& a, const SpItem& b) { return a.score > b.score; });
    const int matchCount = (int)matches.size();

    int activeCount = 0;
    for (int m = 0; m < totalMods; m++) if (*(allModules[m].pEnabled)) activeCount++;

    // ---- Alto del panel: compacto con la pista, abierto al buscar ----
    const float spFiltersH = 52.0f;
    const float spFootH = 26.0f;
    const float spRowH = 44.0f;
    const float spHintH = 56.0f;
    float wantH;
    if (!spSearching) {
      wantH = spHintH;
    } else {
      const float listH = (matchCount > 0) ? (float)matchCount * spRowH + 4.0f : 62.0f;
      wantH = (s_spFiltersOpen ? spFiltersH : 8.0f) + (std::min)(listH, 300.0f) + spFootH;
    }
    if (wantH > maxPanelH) wantH = maxPanelH;
    const float panelTarget = (g_showSpotlight && se > 0.01f) ? wantH : 0.0f;
    {
      const float sp = dtSp * 900.0f;
      s_spPanelH += (std::max)(-sp, (std::min)(sp, panelTarget - s_spPanelH));
      if (fabsf(panelTarget - s_spPanelH) < 0.5f) s_spPanelH = panelTarget;
      if (s_spPanelH < 0.5f) s_spPanelH = 0.0f;
    }
    const float panelH = s_spPanelH;

    // ---- Teclado: navegacion, alternar y limpiar ----
    // Se desactiva mientras hay una captura de tecla abierta (Keybinds): ahi
    // TODAS las teclas pertenecen al capturador.
    if (g_capturingKeyIdx < 0 && matchCount > 0 && ImGui::IsWindowFocused(ImGuiFocusedFlags_AnyWindow)) {
      int step = 0;
      if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) step = 1;
      if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) step = -1;
      if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) step = 8;
      if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) step = -8;
      if (step != 0) {
        s_spotlightSelectedIndex = (s_spotlightSelectedIndex + step) % matchCount;
        if (s_spotlightSelectedIndex < 0) s_spotlightSelectedIndex += matchCount;
      }
      if (ImGui::IsKeyPressed(ImGuiKey_Home)) s_spotlightSelectedIndex = 0;
      if (ImGui::IsKeyPressed(ImGuiKey_End)) s_spotlightSelectedIndex = matchCount - 1;
      if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) {
        const int mIdx = matches[(std::min)(s_spotlightSelectedIndex, matchCount - 1)].index;
        *(allModules[mIdx].pEnabled) = !*(allModules[mIdx].pEnabled);
        Sound::Play(Sound::Kind::Toggle);
        HUD::Notify(allModules[mIdx].name,
                    *(allModules[mIdx].pEnabled) ? T("Modulo activado") : T("Modulo desactivado"),
                    2.0f, *(allModules[mIdx].pEnabled) ? HUD::ToastKind::Success : HUD::ToastKind::Info);
      }
      // Ctrl+R: limpia texto y filtros de golpe.
      if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R)) {
        s_spotlightSearch[0] = '\0';
        s_spCat = 0;
        s_spState = 0;
        s_spotlightSelectedIndex = 0;
        Sound::Play(Sound::Kind::Click);
      }
    }
    if (matchCount == 0) s_spotlightSelectedIndex = 0;
    if (s_spotlightSelectedIndex >= matchCount) s_spotlightSelectedIndex = (std::max)(0, matchCount - 1);
    if (s_spotlightSelectedIndex < 0) s_spotlightSelectedIndex = 0;

// ---- Ventana unica: panel (arriba) + barra (abajo) ----
    const float winH = panelH + (panelH > 0.5f ? gapBH : 0.0f) + barH;
    const ImVec2 winPos(barX, barY - (panelH > 0.5f ? panelH + gapBH : 0.0f));
    ImGui::SetNextWindowPos(winPos);
    ImGui::SetNextWindowSize(ImVec2(barW, winH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGuiWindowFlags spFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                               ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                               ImGuiWindowFlags_NoBackground;
    if (ImGui::Begin("##spotlight_bar", nullptr, spFlags)) {
      ImDrawList* d = ImGui::GetWindowDrawList();
      const int spV0 = d->VtxBuffer.Size;   // marca para el fundido de entrada
      ImDrawList* bgd = ImGui::GetBackgroundDrawList();

      const ImVec2 barMin(winPos.x, winPos.y + winH - barH);
      const ImVec2 barMax(winPos.x + barW, barMin.y + barH);
      const ImVec2 panMin(winPos.x, winPos.y);
      const ImVec2 panMax(winPos.x + barW, winPos.y + panelH);
      const bool barHot = ImGui::IsMouseHoveringRect(barMin, barMax, false);
      const bool panHot = panelH > 1.0f && ImGui::IsMouseHoveringRect(panMin, panMax, false);
      // El buscador tiene que poder escribirse SIEMPRE: cualquier clic dentro de
      // la superficie del buscador (barra o panel) devuelve el foco al campo de
      // texto. Antes dependia de acertar justo encima del InputText y, cuando el
      // clic caia en la placa o lo consumia otra superficie, el campo no se
      // activaba: se podia "no dejar escribir" hasta abrir otro modal.
      if ((barHot || panHot) && ImGui::IsMouseClicked(0) && !ImGui::IsAnyItemActive()) {
        s_spotlightFocusInput = true;
      }

      // Sombra proyectada fuera del clip (esquinas limpias) + placas solidas.
      Visual::OuterGlow(bgd, barMin, barMax, 12.0f, FadeCol(C32(0, 0, 0, 158), se), 1.0f, 12.0f);
      if (panelH > 1.0f) {
        Visual::OuterGlow(bgd, panMin, panMax, 12.0f, FadeCol(C32(0, 0, 0, 150), se), 1.0f, 12.0f);
      }
      d->AddRectFilled(barMin, barMax, C32(8, 8, 8, 222), 12.0f);
      {
        const float bcut = Visual::BevelCut(12.0f);
        d->AddLine(ImVec2(barMin.x + bcut, barMin.y + 0.5f), ImVec2(barMax.x - bcut, barMin.y + 0.5f),
                   C32(255, 255, 255, 22), 1.0f);
      }
      if (panelH > 1.0f) {
        d->AddRectFilled(panMin, panMax, C32(8, 8, 8, 222), 12.0f);
        const float pcut = Visual::BevelCut(12.0f);
        d->AddLine(ImVec2(panMin.x + pcut, panMin.y + 0.5f), ImVec2(panMax.x - pcut, panMin.y + 0.5f),
                   C32(255, 255, 255, 22), 1.0f);
      }

      // ---------------- BARRA ----------------
      // Lupa: glifo FA del mismo orden que el resto de iconos de boton (antes
      // iba a 34px y se salia del encuadre).
      {
        const ImVec2 ic(barMin.x + 26.0f, (barMin.y + barMax.y) * 0.5f);
        d->PushClipRect(barMin, ImVec2(barMin.x + 52.0f, barMax.y), true);
        if (g_iconFont) {
          DrawFontIcon(d, g_iconFont, (ImWchar)0xf002, ic, 18.0f,
                       C32(255, 255, 255, 150), ICON_ROT_MARK);
        } else {
          DrawIconSearch(d, ic, 10.0f, C32(255, 255, 255, 150));
        }
        d->PopClipRect();
      }

      // Cluster derecho de la barra, calculado de DERECHA a IZQUIERDA:
      //   [ extremo: X de limpiar (con texto) o pill CTRL+F ]  8px  [ filtros ]
      // Antes el boton de filtros se anclaba con un margen fijo (barMax-80) y el
      // pill CTRL+F (barMax-62) se le echaba encima 12px.
      const float btnSz = 30.0f;
      const float rightPad = 12.0f;
      const float clusterGap = 8.0f;
      const bool spHasText = (s_spotlightSearch[0] != '\0');
      const float tailW = spHasText ? 24.0f : 44.0f;   // X circular (22px) o pill
      const float tailX = barMax.x - rightPad - tailW;
      const ImVec2 fBtnMax(tailX - clusterGap, barMin.y + (barH + btnSz) * 0.5f);
      const ImVec2 fBtnMin(fBtnMax.x - btnSz, fBtnMax.y - btnSz);
      const bool filtersOn = (s_spCat != 0 || s_spState != 0);

      // Entrada de texto: ocupa todo el ancho libre entre la lupa y los botones.
      {
        const float inX = barMin.x + 54.0f;
        const float inW = (fBtnMin.x - 12.0f) - inX;
        ImGui::SetCursorScreenPos(ImVec2(inX, barMin.y + (barH - 26.0f) * 0.5f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, C32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, C32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, C32(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, TXT);
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, MUTED);
        ImGui::PushStyleColor(ImGuiCol_Border, C32(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        if (g_boldFont) ImGui::PushFont(g_boldFont);
        if (s_spotlightFocusInput) {
          ImGui::SetKeyboardFocusHere();
          s_spotlightFocusInput = false;
        }
        ImGui::SetNextItemWidth(inW);
        static char s_prevQuery[64] = "";
        ImGui::InputTextWithHint("##spotlight_input", T("Buscar modulo o accion (killaura, esp box, fly)..."),
                                 s_spotlightSearch, sizeof(s_spotlightSearch));
        if (strcmp(s_prevQuery, s_spotlightSearch) != 0) {
          strncpy(s_prevQuery, s_spotlightSearch, sizeof(s_prevQuery) - 1);
          s_prevQuery[sizeof(s_prevQuery) - 1] = '\0';
          s_spotlightSelectedIndex = 0;
        }
        if (g_boldFont) ImGui::PopFont();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(6);
      }
      // Boton de filtros: glifo f0b0 girado y recortado + punto rojo si hay
      // filtros activos (mismo recurso que marca las acciones activas del dock).
      ImGui::SetCursorScreenPos(fBtnMin);
      ImGui::PushID("sp_filters_btn");
      ImGui::InvisibleButton("##spfb", ImVec2(btnSz, btnSz));
      const bool fHov = ImGui::IsItemHovered();
      if (fHov) Sound::Hover("sp_filters");
      ImGui::PopID();
      {
        float& fh = HoverAnim("spf_h");
        EaseHover(fh, fHov || filtersOn, dtSp);
        const float fhe = Smooth01(fh);
        d->AddRectFilled(fBtnMin, fBtnMax, fhe > 0.01f ? SUB_CARD_HOV : SUB_CARD, 7.0f);
        d->AddRect(fBtnMin, fBtnMax,
                   filtersOn ? WithA(SUB_RED, 200) : (fhe > 0.01f ? SUB_EDGE_HOV : SUB_TRACK_EDGE),
                   7.0f, 1.0f, 0);
        d->PushClipRect(fBtnMin, fBtnMax, true);
        const ImVec2 fc((fBtnMin.x + fBtnMax.x) * 0.5f, (fBtnMin.y + fBtnMax.y) * 0.5f);
        if (g_iconFont) {
          // Glifo de filtro CENTRADO y a escala del boton: antes se dibujaba a
          // 30px dentro de un boton de 30px y el embudo desbordaba el filo.
          DrawFontIcon(d, g_iconFont, (ImWchar)0xf0b0, ImVec2(fc.x + 1.0f, fc.y), 16.0f,
                       fHov ? TXT : SUB, ICON_ROT_MARK);
        } else {
          DrawIconSort(d, fc, 12.0f, fHov ? TXT : SUB);
        }
        d->PopClipRect();
        if (filtersOn) {
          d->AddCircleFilled(ImVec2(fBtnMax.x - 5.0f, fBtnMin.y + 5.0f), 4.0f, SUB_RED);
          d->AddCircle(ImVec2(fBtnMax.x - 5.0f, fBtnMin.y + 5.0f), 4.0f, C32(0, 0, 0, 160), 12, 1.2f);
        }
      }
      if (fHov && ImGui::IsMouseClicked(0)) {
        s_spFiltersOpen = !s_spFiltersOpen;
        Sound::Play(Sound::Kind::Click);
        s_spotlightFocusInput = true;
      }

      // Extremo derecho de la barra: X de limpiar (cuando hay texto) o el pill
      // del atajo CTRL+F. Se ancla a `tailX`, que ya deja el hueco del boton de
      // filtros a su izquierda.
      if (spHasText) {
        const ImVec2 clPos(tailX + tailW * 0.5f, (barMin.y + barMax.y) * 0.5f);
        const bool clHov = ImGui::IsMouseHoveringRect(ImVec2(clPos.x - 12.0f, clPos.y - 12.0f),
                                                     ImVec2(clPos.x + 12.0f, clPos.y + 12.0f));
        d->AddCircleFilled(clPos, 11.0f, clHov ? C32(255, 255, 255, 30) : C32(255, 255, 255, 14));
        DrawIconClose(d, clPos, 8.0f, clHov ? TXT : SUB);
        if (clHov && ImGui::IsMouseClicked(0)) {
          s_spotlightSearch[0] = '\0';
          s_spotlightSelectedIndex = 0;
          s_spotlightFocusInput = true;
          Sound::Play(Sound::Kind::Click);
        }
      } else {
        const ImVec2 e0(tailX, (barMin.y + barMax.y) * 0.5f - 10.0f);
        const ImVec2 e1(e0.x + tailW, e0.y + 20.0f);
        d->AddRectFilled(e0, e1, C32(255, 255, 255, 12), 5.0f);
        d->AddRect(e0, e1, C32(255, 255, 255, 24), 5.0f, 1.0f, 0);
        if (g_smallFont) ImGui::PushFont(g_smallFont);
        d->AddText(ImVec2(e0.x + 9.0f, e0.y + 3.0f), MUTED, "CTRL+F");
        if (g_smallFont) ImGui::PopFont();
      }

// ---------------- PANEL: crece HACIA ARRIBA ----------------
      if (panelH > 1.0f) {
        WindowState* catWins[6] = { &g_winClickGUI, &g_winMovement, &g_winPlayer,
                                    &g_winRender, &g_winWorld, &g_winMisc };
        // Carril compacto: pista hundida + segmento elegido en el color de accion
        // (mismo lenguaje que la barra de estado de las listas).
        auto spRail = [&](float x, float y, float w, const char* label, const char* id,
                          const char* const* items, int count, int* sel) {
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          d->AddText(ImVec2(x, y), MUTED, label);
          if (g_smallFont) ImGui::PopFont();
          const float ry = y + 15.0f;
          const float rh = 24.0f;
          d->AddRectFilled(ImVec2(x, ry), ImVec2(x + w, ry + rh), SUB_TRACK, 6.0f);
          d->AddRect(ImVec2(x, ry), ImVec2(x + w, ry + rh), SUB_TRACK_EDGE, 6.0f, 1.0f, 0);
          const float segW = w / (float)count;
          for (int i = 0; i < count; i++) {
            const ImVec2 s0(x + (float)i * segW, ry);
            const ImVec2 s1(s0.x + segW, ry + rh);
            char rid[48];
            snprintf(rid, sizeof(rid), "%s%d", id, i);
            ImGui::SetCursorScreenPos(s0);
            ImGui::PushID(rid);
            ImGui::InvisibleButton("##sprail", ImVec2(segW, rh));
            const bool sh = ImGui::IsItemHovered();
            if (sh) Sound::Hover(rid);
            if (ImGui::IsItemClicked(0)) { *sel = i; Sound::Play(Sound::Kind::Click); s_spotlightSelectedIndex = 0; }
            ImGui::PopID();
            if (i == *sel) {
              d->AddRectFilled(ImVec2(s0.x + 1.5f, s0.y + 1.5f), ImVec2(s1.x - 1.5f, s1.y - 1.5f), SUB_RED, 5.0f);
              d->AddRect(ImVec2(s0.x + 1.5f, s0.y + 1.5f), ImVec2(s1.x - 1.5f, s1.y - 1.5f),
                         C32(0, 0, 0, 140), 5.0f, 1.0f, 0);
            } else if (sh) {
              d->AddRectFilled(ImVec2(s0.x + 1.5f, s0.y + 1.5f), ImVec2(s1.x - 1.5f, s1.y - 1.5f),
                               C32(255, 255, 255, 14), 5.0f);
            }
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            const ImVec2 tsz = ImGui::CalcTextSize(items[i]);
            d->AddText(ImVec2(s0.x + (segW - tsz.x) * 0.5f, ry + (rh - tsz.y) * 0.5f - 1.0f),
                       i == *sel ? C32(255, 255, 255, 255)
                                 : (sh ? C32(215, 220, 226, 255) : SUB), items[i]);
            if (g_smallFont) ImGui::PopFont();
          }
        };

        float py = panMin.y + 8.0f;
        if (s_spFiltersOpen) {
          const float pad = 14.0f;
          // El boton de reinicio (26px) se RESERVA a la derecha: los carriles se
          // reparten el ancho que queda libre, asi el carril de ESTADO ya no
          // termina por debajo del boton (antes se solapaban).
          const float rsSize = 26.0f;
          const float railGap = 12.0f;
          const float resetW = filtersOn ? (rsSize + railGap) : 0.0f;
          const float availW = barW - pad * 2.0f - resetW;
          const float catW = (std::min)(460.0f, availW * 0.63f);
          spRail(panMin.x + pad, py, catW, "CATEGORIA", "spcat", spCatNames, 7, &s_spCat);
          spRail(panMin.x + pad + catW + 16.0f, py, availW - catW - 16.0f,
                 "ESTADO", "spst", spStateNames, 3, &s_spState);
          // Reinicio de filtros: glifo de reset a escala de la tarjeta (26px),
          // centrado verticalmente con la PISTA del carril.
          if (filtersOn) {
            const float railTrackY = py + 15.0f;   // = spRail: pista de 24px
            const ImVec2 rs0(panMax.x - pad - rsSize, railTrackY + (24.0f - rsSize) * 0.5f);
            const ImVec2 rs1(rs0.x + rsSize, rs0.y + rsSize);
            const bool rHov = ImGui::IsMouseHoveringRect(rs0, rs1);
            d->AddRectFilled(rs0, rs1, rHov ? SUB_CARD_HOV : SUB_CARD, 7.0f);
            d->AddRect(rs0, rs1, rHov ? SUB_EDGE_HOV : SUB_TRACK_EDGE, 7.0f, 1.0f, 0);
            d->PushClipRect(rs0, rs1, true);
            if (g_iconFont) {
              // Mismo criterio: el glifo cabe dentro de la tarjeta de 26px.
              DrawFontIcon(d, g_iconFont, (ImWchar)0xf0e2,
                           ImVec2((rs0.x + rs1.x) * 0.5f, (rs0.y + rs1.y) * 0.5f), 14.0f,
                           rHov ? TXT : SUB, ICON_ROT_MARK);
            } else {
              DrawIconReset(d, ImVec2((rs0.x + rs1.x) * 0.5f, (rs0.y + rs1.y) * 0.5f), 8.0f,
                            rHov ? TXT : SUB);
            }
            d->PopClipRect();
            if (rHov && ImGui::IsMouseClicked(0)) {
              s_spCat = 0;
              s_spState = 0;
              s_spotlightSelectedIndex = 0;
              Sound::Play(Sound::Kind::Click);
            }
          }
          py += 44.0f;
        }
// ---- Lista de resultados / estados vacios ----
        const float listTop = py;
        // Con busqueda activa el pie ocupa su franja; sin busqueda, la pista de
        // bienvenida usa todo el alto disponible.
        const float listBottom = spSearching ? (panMax.y - spFootH) : (panMax.y - 8.0f);
        const float listH = (std::max)(0.0f, listBottom - listTop);
        if (listH > 8.0f) {
          if (!spSearching) {
            // Pista: la barra esta desplegada pero todavia no hay busqueda.
            if (g_bodyFont) ImGui::PushFont(g_bodyFont);
            const char* hint1 = T("Escribe para buscar entre todos los modulos y acciones.");
            const ImVec2 h1sz = ImGui::CalcTextSize(hint1);
            d->AddText(ImVec2(panMin.x + (barW - h1sz.x) * 0.5f, listTop + listH * 0.5f - 16.0f),
                       C32(190, 196, 205, 255), hint1);
            if (g_bodyFont) ImGui::PopFont();
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            const char* hint2 = "Puedes combinar palabras: \"esp box\", \"kill aura\", \"sprint\"...";
            const ImVec2 h2sz = ImGui::CalcTextSize(hint2);
            d->AddText(ImVec2(panMin.x + (barW - h2sz.x) * 0.5f, listTop + listH * 0.5f + 2.0f), MUTED, hint2);
            if (g_smallFont) ImGui::PopFont();
          } else if (matchCount == 0) {
            // Sin resultados: se explica QUE esta recortando la lista.
            if (g_bodyFont) ImGui::PushFont(g_bodyFont);
            const char* nr = T("Sin resultados");
            const ImVec2 nrsz = ImGui::CalcTextSize(nr);
            d->AddText(ImVec2(panMin.x + (barW - nrsz.x) * 0.5f, listTop + listH * 0.5f - 18.0f),
                       C32(215, 220, 226, 255), nr);
            if (g_bodyFont) ImGui::PopFont();
            if (g_smallFont) ImGui::PushFont(g_smallFont);
            char why[160];
            if (filtersOn) {
              snprintf(why, sizeof(why), T("Revisa los filtros: categoria \"%s\" y estado \"%s\"."),
                       spCatNames[s_spCat], spStateNames[s_spState]);
            } else {
              snprintf(why, sizeof(why), T("Prueba con otro termino: killaura, sprint, reach, esp, world..."));
            }
            const ImVec2 wsz = ImGui::CalcTextSize(why);
            d->AddText(ImVec2(panMin.x + (barW - wsz.x) * 0.5f, listTop + listH * 0.5f + 2.0f), MUTED, why);
            if (g_smallFont) ImGui::PopFont();
          } else {
            ImGui::SetCursorScreenPos(ImVec2(panMin.x + 8.0f, listTop));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, C32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, C32(255, 255, 255, 40));
            ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, C32(255, 255, 255, 68));
            ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 5.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 2.0f));
            if (ImGui::BeginChild("##sp_list", ImVec2(barW - 16.0f, listH), false,
                                  ImGuiWindowFlags_NoBackground)) {
              ImDrawList* ld = ImGui::GetWindowDrawList();
              const float rowW = barW - 30.0f;
              float ry2 = ImGui::GetCursorScreenPos().y;

              for (int i = 0; i < matchCount; i++) {
                const auto& it = matches[i];
                const auto& m = allModules[it.index];
                const bool isSel = (i == s_spotlightSelectedIndex);
                const bool isOn = *(m.pEnabled);
                const ImVec2 r0(panMin.x + 14.0f, ry2);
                const ImVec2 r1(r0.x + rowW, ry2 + spRowH - 4.0f);
                const bool rHov = ImGui::IsMouseHoveringRect(r0, r1);
                // Hover = seleccion (como Spotlight): raton y flechas mueven el
                // mismo indice, nunca hay dos focos distintos.
                if (rHov && !isSel) s_spotlightSelectedIndex = i;

                ld->AddRectFilled(r0, r1, isSel ? SUB_CARD_HOV
                                                : (rHov ? C32(255, 255, 255, 10) : SUB_CARD), 8.0f);
                ld->AddRect(r0, r1, isSel ? WithA(SUB_RED, 190) : SUB_EDGE, 8.0f, 1.0f, 0);
                if (isSel) {
                  ld->AddRectFilled(ImVec2(r0.x + 4.0f, r0.y + 8.0f), ImVec2(r0.x + 7.0f, r1.y - 8.0f),
                                    SUB_RED, 2.0f);
                }

                // Punto de estado del modulo.
                const ImVec2 dotC(r0.x + 18.0f, (r0.y + r1.y) * 0.5f);
                ld->AddCircleFilled(dotC, 4.0f, isOn ? C32(92, 226, 156, 255)
                                                     : C32(95, 102, 115, 255), 16);
                if (isOn && g_visualTheme.glow > 0.01f) {
                  ld->AddCircleFilled(dotC, 7.0f, C32(92, 226, 156, (int)(38 * g_visualTheme.glow)), 16);
                }

                // Nombre (con el acierto resaltado) + descripcion recortada.
                const float nameW = rowW - 250.0f;
                const std::string nm = CfgTruncText(m.name, nameW, false);
                if (g_boldFont) ImGui::PushFont(g_boldFont);
                if (it.hitPos >= 0 && it.hitLen > 0 && it.hitPos < (int)nm.size()) {
                  const std::string pre = nm.substr(0, (size_t)it.hitPos);
                  const size_t midLen = (std::min)((size_t)it.hitLen, nm.size() - (size_t)it.hitPos);
                  const std::string mid = nm.substr((size_t)it.hitPos, midLen);
                  const float pw = ImGui::CalcTextSize(pre.c_str()).x;
                  const float mw = ImGui::CalcTextSize(mid.c_str()).x;
                  ld->AddRectFilled(ImVec2(r0.x + 30.0f + pw - 2.0f, r0.y + 5.0f),
                                    ImVec2(r0.x + 30.0f + pw + mw + 2.0f, r0.y + 23.0f),
                                    Visual::Accent(g_visualTheme, 0.22f), 4.0f);
                }
                ld->AddText(ImVec2(r0.x + 30.0f, r0.y + 6.0f),
                            isSel ? TXT : C32(235, 238, 242, 255), nm.c_str());
                if (g_boldFont) ImGui::PopFont();
                if (g_smallFont) ImGui::PushFont(g_smallFont);
                const std::string dsc = CfgTruncText(m.desc, nameW, false);
                ld->AddText(ImVec2(r0.x + 30.0f, r0.y + 24.0f),
                            isSel ? C32(178, 188, 198, 255) : SUB, dsc.c_str());
                if (g_smallFont) ImGui::PopFont();
// Chip de categoria: pulsarlo ABRE esa lista (integracion real con el
                // ClickGUI) en vez de solo informar.
                {
                  const ImVec2 c0(r1.x - 214.0f, r0.y + (spRowH - 4.0f - 18.0f) * 0.5f);
                  if (g_smallFont) ImGui::PushFont(g_smallFont);
                  const ImVec2 csz = ImGui::CalcTextSize(it.catName);
                  const ImVec2 c1(c0.x + csz.x + 14.0f, c0.y + 18.0f);
                  const bool cHov2 = ImGui::IsMouseHoveringRect(c0, c1);
                  if (cHov2) Sound::Hover("spcat_chip");
                  ld->AddRectFilled(c0, c1, FadeCol(it.catCol, cHov2 ? 0.26f : 0.15f), 5.0f);
                  ld->AddRect(c0, c1, FadeCol(it.catCol, cHov2 ? 0.70f : 0.45f), 5.0f, 1.0f, 0);
                  ld->AddText(ImVec2(c0.x + 7.0f, c0.y + 2.0f), FadeCol(it.catCol, 0.95f), it.catName);
                  if (g_smallFont) ImGui::PopFont();
                  const bool chipClick = cHov2 && ImGui::IsMouseClicked(0);
                  if (chipClick && CatMaintenance(it.cat)) {
                    // Categorias en mantenimiento: el chip no puede abrir su lista
                    // (no existe), asi que avisa en vez de no hacer nada.
                    HUD::Notify(T("Lista en mantenimiento"),
                                std::string(it.catName) + " - " + T("no disponible por ahora"),
                                2.4f, HUD::ToastKind::Warning);
                    Sound::Play(Sound::Kind::Toggle);
                  }
                  if (chipClick && !CatMaintenance(it.cat)) {
                    WindowState* target = catWins[it.cat];
                    target->open = true;
                    s_catCollapsed[it.cat] = false;
                    // Con la paginacion activa el modulo puede vivir en otra pagina:
                    // se salta a la suya (con su animacion) para que quede a la
                    // vista, porque el chip abre la lista PARA ese modulo.
                    if (s.catPagination) {
                      int pos = 0;
                      for (int mi2 = 0; mi2 < it.index; mi2++)
                        if (allModules[mi2].cat == it.cat) ++pos;
                      const int wantPage = pos / kCatPageSize;
                      if (wantPage != s_catPage[it.cat]) {
                        s_catPageDir[it.cat] = (wantPage > s_catPage[it.cat]) ? 1 : -1;
                        s_catPage[it.cat] = wantPage;
                        s_catPageAnim[it.cat] = 1.0f;
                        s_catPageScrollTop[it.cat] = true;
                      }
                    }
                    BringWindowToFront(*target);
                    g_showSpotlight = false;
                    Sound::Play(Sound::Kind::Open);
                    HUD::Notify(it.catName, m.name, 2.0f, HUD::ToastKind::Info);
                  }
                }

                // Chip de keybind configurado.
                if (m.pKey && *(m.pKey) != 0) {
                  const std::string kStr = KeyToStr(*(m.pKey), m.id);
                  if (g_smallFont) ImGui::PushFont(g_smallFont);
                  const ImVec2 ksz = ImGui::CalcTextSize(kStr.c_str());
                  const ImVec2 k0(r1.x - 96.0f - ksz.x - 10.0f, r0.y + (spRowH - 4.0f - 18.0f) * 0.5f);
                  const ImVec2 k1(k0.x + ksz.x + 10.0f, k0.y + 18.0f);
                  ld->AddRectFilled(k0, k1, C32(255, 255, 255, 12), 5.0f);
                  ld->AddRect(k0, k1, C32(255, 255, 255, 26), 5.0f, 1.0f, 0);
                  ld->AddText(ImVec2(k0.x + 5.0f, k0.y + 2.0f), MUTED, kStr.c_str());
                  if (g_smallFont) ImGui::PopFont();
                }

                // Pastilla ON / OFF.
                {
                  const ImVec2 sMin(r1.x - 74.0f, r0.y + (spRowH - 4.0f - 24.0f) * 0.5f);
                  const ImVec2 sMax(sMin.x + 52.0f, sMin.y + 24.0f);
                  if (isOn) {
                    ld->AddRectFilled(sMin, sMax, SUB_RED, 12.0f);
                    ld->AddRect(sMin, sMax, C32(0, 0, 0, 140), 12.0f, 1.0f, 0);
                    if (g_visualTheme.glow > 0.01f) {
                      Visual::OuterGlow(ld, sMin, sMax, 12.0f,
                                        WithA(SUB_RED, (int)(34 * g_visualTheme.glow)), 1.0f, 4.0f);
                    }
                    ld->AddCircleFilled(ImVec2(sMin.x + 11.0f, (sMin.y + sMax.y) * 0.5f), 6.0f,
                                        Visual::OnNav(IM_COL32(255, 255, 255, 240)), 16);
                    if (g_smallFont) ImGui::PushFont(g_smallFont);
                    ld->AddText(ImVec2(sMin.x + 22.0f, sMin.y + 5.0f),
                                Visual::OnNav(IM_COL32(255, 255, 255, 255)), "ON");
                    if (g_smallFont) ImGui::PopFont();
                  } else {
                    ld->AddRectFilled(sMin, sMax, SUB_TRACK, 12.0f);
                    ld->AddRect(sMin, sMax, SUB_TRACK_EDGE, 12.0f, 1.0f, 0);
                    ld->AddCircleFilled(ImVec2(sMin.x + 11.0f, (sMin.y + sMax.y) * 0.5f), 4.0f,
                                        C32(95, 102, 115, 255), 16);
                    if (g_smallFont) ImGui::PushFont(g_smallFont);
                    ld->AddText(ImVec2(sMin.x + 21.0f, sMin.y + 5.0f), C32(130, 137, 150, 255), "OFF");
                    if (g_smallFont) ImGui::PopFont();
                  }
                }

                // Clic en la fila: alterna el modulo.
                if (rHov && ImGui::IsMouseClicked(0)) {
                  s_spotlightSelectedIndex = i;
                  *(m.pEnabled) = !*(m.pEnabled);
                  Sound::Play(Sound::Kind::Toggle);
                  HUD::Notify(m.name,
                              *(m.pEnabled) ? T("Modulo activado") : T("Modulo desactivado"),
                              2.0f, *(m.pEnabled) ? HUD::ToastKind::Success : HUD::ToastKind::Info);
                }

                ry2 += spRowH;
              }

              ImGui::Dummy(ImVec2(1.0f, 6.0f));
              // La fila elegida con las flechas siempre queda a la vista.
              const float selY0 = (float)s_spotlightSelectedIndex * spRowH;
              if (selY0 < ImGui::GetScrollY()) {
                ImGui::SetScrollY(selY0);
              } else if (selY0 + spRowH > ImGui::GetScrollY() + listH) {
                ImGui::SetScrollY(selY0 + spRowH - listH);
              }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(3);
          }
        }
// ---- Pie del panel: contador real + resumen de filtros activos ----
        if (spSearching) {
          const float fy2 = panMax.y - spFootH;
          d->AddLine(ImVec2(panMin.x + 12.0f, fy2), ImVec2(panMax.x - 12.0f, fy2),
                     C32(255, 255, 255, 18), 1.0f);
          if (g_smallFont) ImGui::PushFont(g_smallFont);
          char cnt[128];
          snprintf(cnt, sizeof(cnt), T("%d de %d modulos   -   %d activos en total"),
                   matchCount, totalMods, activeCount);
          d->AddText(ImVec2(panMin.x + 16.0f, fy2 + (spFootH - 14.0f) * 0.5f), MUTED, cnt);

          // Resumen de filtros + atajos, alineados a la derecha.
          float rx = panMax.x - 16.0f;
          auto pill = [&](const char* txt, ImU32 col) {
            const ImVec2 tsz = ImGui::CalcTextSize(txt);
            const float w = tsz.x + 12.0f;
            const ImVec2 p0b(rx - w, fy2 + (spFootH - 18.0f) * 0.5f);
            const ImVec2 p1b(rx, p0b.y + 18.0f);
            d->AddRectFilled(p0b, p1b, FadeCol(col, 0.16f), 4.0f);
            d->AddRect(p0b, p1b, FadeCol(col, 0.45f), 4.0f, 1.0f, 0);
            d->AddText(ImVec2(p0b.x + 6.0f, p0b.y + 1.5f), FadeCol(col, 0.95f), txt);
            rx = p0b.x - 6.0f;
          };
          if (s_spotlightSearch[0] != '\0') pill("CTRL+R limpia", C32(255, 255, 255, 255));
          if (s_spState != 0) pill(spStateNames[s_spState], C32(92, 226, 156, 255));
          if (s_spCat != 0) pill(spCatNames[s_spCat], C32(255, 177, 66, 255));
          if (g_smallFont) ImGui::PopFont();
        }
      }

      // Clic fuera cierra la barra (sin scrim: el juego NO se oscurece). Se
      // ignora el frame de apertura, porque ese clic es el del dock.
      static bool s_spWasOpen = false;
      const bool spJustOpened = (g_showSpotlight && !s_spWasOpen);
      s_spWasOpen = g_showSpotlight;
      if (g_showSpotlight && !spJustOpened && !barHot && !panHot && ImGui::IsMouseClicked(0)) {
        g_showSpotlight = false;
        Sound::Play(Sound::Kind::Close);
      }

      // Fundido de entrada/salida de toda la superficie (barra + panel). Incluye
      // el cierre del menu completo, para que la barra se vaya con lo demas.
      FadeVertsFrom(d, spV0, se * menuFade);
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
  }

  s.clickGuiLayout = { g_winClickGUI.pos.x, g_winClickGUI.pos.y, g_winClickGUI.size.x, g_winClickGUI.size.y };
  s.movementLayout = { g_winMovement.pos.x, g_winMovement.pos.y, g_winMovement.size.x, g_winMovement.size.y };
  s.playerLayout = { g_winPlayer.pos.x, g_winPlayer.pos.y, g_winPlayer.size.x, g_winPlayer.size.y };
  s.renderLayout = { g_winRender.pos.x, g_winRender.pos.y, g_winRender.size.x, g_winRender.size.y };
  s.worldLayout = { g_winWorld.pos.x, g_winWorld.pos.y, g_winWorld.size.x, g_winWorld.size.y };
  s.miscLayout = { g_winMisc.pos.x, g_winMisc.pos.y, g_winMisc.size.x, g_winMisc.size.y };
  s.keybindLayout = { g_winKeybinds.pos.x, g_winKeybinds.pos.y, g_winKeybinds.size.x, g_winKeybinds.size.y };
  s.themeLayout = { g_winTheme.pos.x, g_winTheme.pos.y, g_winTheme.size.x, g_winTheme.size.y };
}

} // namespace Render
