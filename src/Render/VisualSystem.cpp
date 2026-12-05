#include "Render/VisualSystem.h"
#include "Render/CloudIcon.h"
#include "Util/I18n.h"

#include "Util/Config.h"
#include "JNI_Bridge.h"
#include "Render/Hooks.h"   // matrices REALES del mundo (GL) para la proyeccion

#include <windows.h>   // GL/gl.h necesita los tipos de Win32
#include <GL/gl.h>
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F   // GL 1.2: el SDK trae la cabecera 1.1
#endif

#include <algorithm>
#include <cmath>
#include <string.h>

namespace Render::Visual {
namespace {

// Estado global del chroma (lo publica FromSettings cada frame): si esta
// activo y cuanto se ha desplazado la rampa. FillGradientCore lo lee para
// que TODOS los degradados fluyan (barras de accion, botones, previews),
// y ChromaU() aplica la MISMA fase a AccentAt/NavAt.
bool g_chromaOn = false;
float g_chromaShift = 0.0f;

// Modo de apariencia publicado por FromSettings (una vez por frame). Nace en
// OSCURO: si algo se dibuja antes del primer FromSettings, sale con el tema de
// fabrica.
bool g_lightMode = false;
bool g_blackMode = false;
// ¿El relleno de ACCION del tema es CLARO? (solo con color blanco puro lo es). Lo lee
// OnNav para decidir la tinta de lo que se dibuja encima.
bool g_navLightFill = false;

const ImVec4 kSwatches[] = {  { 0.027f, 0.031f, 0.039f, 1.0f }, { 0.063f, 0.075f, 0.094f, 1.0f },
  { 0.094f, 0.110f, 0.129f, 1.0f }, { 0.165f, 0.184f, 0.212f, 1.0f },
  { 0.553f, 0.576f, 0.612f, 1.0f }, { 0.718f, 0.737f, 0.765f, 1.0f },
  { 0.529f, 0.859f, 0.984f, 1.0f }, { 0.945f, 0.957f, 0.961f, 1.0f },
};

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float amount) {
  return ImVec4(a.x + (b.x - a.x) * amount, a.y + (b.y - a.y) * amount,
                a.z + (b.z - a.z) * amount, a.w + (b.w - a.w) * amount);
}

// ---------------------------------------------------------------------------
// TABLA DEL MODO CLARO: pareja de cada color literal del tema oscuro.
//
// El cliente esta pintado a mano con literales (Menu/HUD/Indicadores), asi que
// el modo claro se resuelve con UNA tabla en vez de con dos renders. Cada fila
// es una DECISION de diseno, no una inversion automatica:
//   - superficies (8,8,8 / 22,24,28 / 26,28,34...) -> blancos y grises de papel.
//   - tintas claras (255,255,255 / 241,244,245...) -> tinta oscura de papel.
//   - grises de etiqueta -> grises con contraste REAL sobre blanco (WCAG 4.5:1
//     en las etiquetas y ~3:1 en los textos secundarios).
//   - semanticos (verde/ambar/rojo/violeta/azul) -> mismo matiz, valor bajado
//     lo justo para leer sobre claro (un verde pastel se pierde en blanco).
//   - el ACENTO y sus derivadas (celeste de marca, tinta del navbar, danger
//     fill de los botones destructivos) NO se invierten: el usuario los eligio.
// La tabla se ordena sola una vez (Table(), primera llamada): anadir filas no
// exige mantener ningun orden, solo pensar la pareja clara.
// ---------------------------------------------------------------------------
struct LightMap { ImU32 dark; ImU32 light; };
// NOTA: los TELONES no estan aqui a proposito. El velo del menu (8,10,13 y
// 4,5,8), los velos de los modales (6,9,13 y 8,9,12), el tinte del blur y el
// de las capturas de los paneles se escriben con IM_COL32 DIRECTO en Menu.cpp:
// son el fondo (una captura del juego) y en claro se quedan igual que en el
// diseno, sin velo blanco. La interfaz que va ENCIMA de ellos si se traduce.
const LightMap kLightMap[] = {
  { 0x000000, 0x000000 },  // negro: sombras y contornos (alfa suavizado abajo)
  { 0x060709, 0xE6E8EC },  // pista hundida de los controles
  { 0x06080C, 0xE9EBEF },
  { 0x080808, 0xFAFAFB },  // placa solida de los modales
  { 0x0A0406, 0xFFFFFF },  // tinta oscura del outline del navbar -> claro
  { 0x0A0C10, 0xECEFF2 },
  { 0x0C0D0F, 0xF7F7F9 },
  { 0x0C0D10, 0xFFFFFF },  // contenedor de las subconfiguraciones
  { 0x0C1018, 0xEDF0F4 },
  { 0x0D0D0D, 0xFCFCFD },  // capsula del tooltip
  { 0x0D0E12, 0xF4F5F8 },
  { 0x101216, 0xF0F1F5 },
  { 0x10141A, 0xEAECF0 },
  { 0x121418, 0xF5F6F9 },  // tinte del vidrio sin blur (claro)
  { 0x12171D, 0xEDEFF3 },
  { 0x121820, 0xE7EAEE },
  { 0x131418, 0xF2F3F6 },
  { 0x14181E, 0xE9EBEF },
  { 0x16181C, 0xFFFFFF },  // tarjeta en reposo (subconfig)
  { 0x181A1F, 0xF6F7F9 },
  { 0x1A1C22, 0xF9FAFB },  // tarjeta de fila de las listas
  { 0x20252B, 0xE7E9ED },
  { 0x212329, 0xF0F2F5 },  // tarjeta en hover (subconfig)
  { 0x262930, 0xE3E5EA },
  { 0x3A3C42, 0xCBCED4 },  // outline gris de los modales
  { 0x485666, 0x96A0AF },
  { 0x4A5058, 0xAAB0B8 },
  { 0x4A788A, 0x4A788A },  // tinta del navbar (ya lee sobre relleno claro)
  { 0x5C6169, 0x808791 },
  { 0x5F6673, 0x78808E },
  { 0x60666E, 0x747C88 },
  { 0x647080, 0x6E7887 },
  { 0x6E747C, 0x696F78 },  // DIM de los modales: mantiene contraste en claro
  { 0x718093, 0x69768A },
  { 0x787E88, 0x626872 },
  { 0x7A808A, 0x606672 },
  { 0x7E848E, 0x5E646E },
  { 0x828996, 0x606774 },
  { 0x87DBFB, 0x87DBFB },  // celeste de marca (acento por defecto)
  { 0x8D939C, 0x666C76 },
  { 0x8E959F, 0x646B76 },
  { 0x8FF3D6, 0x129676 },  // menta espectral historica
  { 0x949BA5, 0x606772 },
  { 0x949BA6, 0x606772 },
  { 0x969BA4, 0x626872 },
  { 0x969CA6, 0x606670 },
  { 0x969DA8, 0x606772 },
  { 0xA55EEA, 0x7634C6 },
  { 0xA6ACB6, 0x626974 },
  { 0xA86CFF, 0x763AD6 },
  { 0xB0B6BE, 0x666E7A },
  { 0xB2BCC6, 0x6C7682 },
  { 0xBE5AFF, 0x8A30D6 },
  { 0xBEC4CD, 0x3A404A },
  { 0xC8C8C8, 0x383C42 },
  { 0xC8CDD5, 0x343A44 },
  { 0xD2D7DF, 0x2E343D },  // etiqueta en hover
  { 0xD6DBE3, 0x2A3039 },
  { 0xD7DCE2, 0x2A303A },
  { 0xDCDCDC, 0x32363C },
  { 0xDCE0E6, 0x2E343C },
  { 0xDFFDF5, 0x16362E },
  { 0xE2E6EC, 0x2C323A },
  { 0xE2E8EE, 0x2A3038 },
  { 0xE9E9E9, 0x24282E },
  { 0xEB5C5C, 0xC42C2C },
  { 0xEBEEF2, 0x20262E },
  { 0xEBF0F5, 0x1E242C },
  { 0xECF0F6, 0x1E242C },
  { 0xF0F0F5, 0x1C222A },
  { 0xF1F4F5, 0x161A20 },  // primario del sistema
  { 0xF5F5F5, 0x1A1E24 },
  { 0xF5F8FA, 0x161A20 },
  { 0xFFFFFF, 0x12151A },  // tinta primaria / filos y velos claros
  // --- Semanticos saturados: mismo MATIZ, valor bajado para leer sobre claro.
  // El acento del usuario (0x87DBFB) y su tinta (0x4A788A) quedan arriba, sin
  // tocar: aqui van solo los colores de ESTADO del diseno.
  { 0x32D232, 0x128C2D },  // verde
  { 0x33D9B2, 0x0A8E74 },  // turquesa
  { 0x3498DB, 0x1E76BC },  // azul
  { 0x3C1215, 0xFDECEE },  // relleno de PELIGRO (boton destructivo)
  { 0x3CFF78, 0x00963C },  // verde brillante
  { 0x3CFFF5, 0x009692 },  // cian
  { 0x32E6C8, 0x08927C },
  { 0x4678FF, 0x2158E0 },  // azul
  { 0x5CE29C, 0x149660 },  // verde
  { 0x6096FF, 0x2162E4 },
  { 0x6EA0FF, 0x2662DC },
  { 0x6ED6FF, 0x0878BE },
  { 0x6EDC96, 0x128C5A },
  { 0x78EBA0, 0x0E8C58 },
  { 0x962C32, 0xFAE0E2 },  // relleno de la papelera de PELIGRO
  { 0xF5A623, 0xC47806 },  // ambar de aviso (lista en mantenimiento)
  { 0xFF3030, 0xC61818 },
  { 0xFF3C28, 0xCB2212 },
  { 0xFF3C3C, 0xC62020 },
  { 0xFF6450, 0xCB3020 },
  { 0xFF6B6B, 0xCA2E2E },
  { 0xFF6E6E, 0xCA2E2E },
  { 0xFF6E76, 0xCB343E },  // filete de PELIGRO
  { 0xFF7880, 0xCD303C },
  { 0xFF8C92, 0xC63844 },
  { 0xFF969C, 0xC4303C },  // texto de PELIGRO
  { 0xFFA500, 0xBC6800 },
  { 0xFFAA5A, 0xBC621C },
  { 0xFFB142, 0xBA6C00 },
  { 0xFFBE28, 0xB67800 },
  { 0xFFC44D, 0xBC8808 },
  { 0xFFC832, 0xB07C00 },
  { 0xFFE63C, 0xA27C00 },
};

// Tabla ordenada por clave empaquetada (R<<16|G<<8|B) para la busqueda binaria.
// Se ordena UNA vez al cargar el DLL (no depende del modo) y se consulta en
// cada color que se crea: por eso el acceso es binario y no lineal.
struct LightTable {
  LightMap rows[sizeof(kLightMap) / sizeof(kLightMap[0])];
  int count;
  LightTable() : count((int)(sizeof(kLightMap) / sizeof(kLightMap[0]))) {
    for (int i = 0; i < count; i++) rows[i] = kLightMap[i];
    std::sort(rows, rows + count,
              [](const LightMap& a, const LightMap& b) { return a.dark < b.dark; });
  }
};
const LightTable kLight;

// Lumancia relativa de un RGB 0..255 (la misma que usa el resto del cliente).
float RgbLum(int r, int g, int b) {
  return (0.2126f * (float)r + 0.7152f * (float)g + 0.0722f * (float)b) / 255.0f;
}

// ---------------------------------------------------------------------------
// ACENTO SOBRE PAPEL: un acento CLARO (el celeste de marca #87dbfb, que es el
// de fabrica) sobre una superficie clara deja de leerse: el relleno de las
// barras de accion, la parte llena de un slider, el switch encendido y las
// barras de acento del arraylist se quedan en 1.4:1 contra el papel y la
// interfaz pierde justo lo que este modo tiene que conservar.
//
// La solucion es la de cualquier sistema de diseno claro: bajar el VALOR
// conservando MATIZ Y SATURACION hasta que el relleno lea sobre blanco (~3:1
// con la tinta blanca que va encima). Los acentos que YA son oscuros no se
// tocan: el rojo historico, un custom casi negro o un violeta profundo se
// quedan exactamente como el usuario los eligio.
// ---------------------------------------------------------------------------
ImVec4 DeepenForPaper(const ImVec4& color) {
  const float lum = color.x * 0.2126f + color.y * 0.7152f + color.z * 0.0722f;
  if (lum <= 0.32f) return color;   // ya lee sobre papel: no se toca
  float h, s, v;
  ImGui::ColorConvertRGBtoHSV(color.x, color.y, color.z, h, s, v);
  // Escalar V por k escala la luminancia por k^2.2: se busca ~0.32.
  const float k = powf((std::max)(0.05f, 0.32f / lum), 1.0f / 2.2f);
  float r, g, b;
  ImGui::ColorConvertHSVtoRGB(h, s, (std::max)(0.22f, v * k), r, g, b);
  return ImVec4(r, g, b, color.w);
}

} // namespace

bool LightMode() { return g_lightMode; }
bool BlackMode() { return g_blackMode; }

ImU32 Mode(ImU32 darkColor) {
  if (g_blackMode) {
    const int a = (int)((darkColor >> IM_COL32_A_SHIFT) & 0xFF);
    if (a <= 0) return darkColor;
    const int r = (int)((darkColor >> IM_COL32_R_SHIFT) & 0xFF);
    const int g = (int)((darkColor >> IM_COL32_G_SHIFT) & 0xFF);
    const int b = (int)((darkColor >> IM_COL32_B_SHIFT) & 0xFF);
    const int mx = (std::max)(r, (std::max)(g, b));
    const int mn = (std::min)(r, (std::min)(g, b));
    const float sat = mx > 0 ? (float)(mx - mn) / (float)mx : 0.0f;
    const float lum = RgbLum(r, g, b);

    // Mapeo selectivo para modo negro OLED / Pitch Black:
    // Solo traduce superficies, paneles y pistas oscuras desaturadas (lum < 0.22f, sat < 0.22f)
    if (sat < 0.22f && lum < 0.22f) {
      int nr = 0, ng = 0, nb = 0;
      if (lum < 0.045f) {
        // Fondos base, pista hundida y modales (#060709, #080808) -> Negro puro #000000
        nr = ng = nb = 0;
      } else if (lum < 0.095f) {
        // Tarjetas en reposo y contenedores (#101216, #16181C) -> Negro OLED profundo
        nr = 4; ng = 4; nb = 6;
      } else if (lum < 0.155f) {
        // Tarjetas hover y filas activas (#1A1C22, #212329) -> Gris oscuro OLED
        nr = 10; ng = 10; nb = 14;
      } else {
        // Elevaciones secundarias
        nr = 16; ng = 16; nb = 20;
      }
      return ((ImU32)a << IM_COL32_A_SHIFT) | ((ImU32)nb << IM_COL32_B_SHIFT) |
             ((ImU32)ng << IM_COL32_G_SHIFT) | ((ImU32)nr << IM_COL32_R_SHIFT);
    }
    return darkColor;
  }
  if (!g_lightMode) return darkColor;
  const int a = (int)((darkColor >> IM_COL32_A_SHIFT) & 0xFF);
  if (a <= 0) return darkColor;   // invisible: no hay nada que traducir
  const int r = (int)((darkColor >> IM_COL32_R_SHIFT) & 0xFF);
  const int g = (int)((darkColor >> IM_COL32_G_SHIFT) & 0xFF);
  const int b = (int)((darkColor >> IM_COL32_B_SHIFT) & 0xFF);
  const ImU32 key = ((ImU32)r << 16) | ((ImU32)g << 8) | (ImU32)b;

  int nr = r, ng = g, nb = b;
  const LightMap* rows = kLight.rows;
  const int table = kLight.count;
  const LightMap* e = std::lower_bound(
      rows, rows + table, key,
      [](const LightMap& row, ImU32 k) { return row.dark < k; });
  if (e != rows + table && e->dark == key) {
    nr = (int)((e->light >> 16) & 0xFF);
    ng = (int)((e->light >> 8) & 0xFF);
    nb = (int)(e->light & 0xFF);
  } else {
    // FUERA DE LA TABLA: regla general. Los NEUTROS (sin saturacion) invierten
    // su luminancia -- las superficies oscuras quedan claras y las tintas
    // claras quedan oscuras. Los SATURADOS conservan el matiz y solo se bajan
    // de valor si quedarian ilegibles sobre blanco.
    const int mx = (std::max)(r, (std::max)(g, b));
    const int mn = (std::min)(r, (std::min)(g, b));
    const float sat = mx > 0 ? (float)(mx - mn) / (float)mx : 0.0f;
    const float lum = RgbLum(r, g, b);
    auto clamp255 = [](float v) {
      return (int)((std::max)(0.0f, (std::min)(255.0f, v)));
    };
    if (sat < 0.20f) {
      // Neutro: la luminancia se invierte. Con tope en 0.10/0.88 para no acabar
      // en negro o blanco puros (una superficie #f7f7f7 o una tinta #1a1a1a
      // leen mejor que los extremos).
      const float target = (std::max)(0.10f, (std::min)(0.88f, 1.0f - lum)) * 255.0f;
      if (lum < 0.02f) {
        nr = ng = nb = clamp255(target);
      } else {
        const float k = target / (lum * 255.0f);
        nr = clamp255((float)r * k);
        ng = clamp255((float)g * k);
        nb = clamp255((float)b * k);
      }
    } else if (lum > 0.55f) {
      const float k = 0.55f / lum;
      nr = clamp255((float)r * k);
      ng = clamp255((float)g * k);
      nb = clamp255((float)b * k);
    }
  }

  // ALFA: tres reglas del modo claro.
  //  1. Las sombras/contornos NEGROS se suavizan (sobre papel una sombra dura
  //     ensucia): mismo negro, menos densidad.
  //  2. Los filos claros muy tenues (blanco 6-56) suben porque al invertirse a
  //     tinta oscura desaparecerian sobre una superficie clara: son las lineas
  //     que definen bordes y estados.
  //  3. Las SUPERFICIES de papel ganan un poco de cuerpo: en claro la placa vive
  //     sobre un telon lavado y sin esa densidad el panel se confundiria con el
  //     fondo (en oscuro el contraste lo da el propio negro).
  int na = a;
  if (r == 0 && g == 0 && b == 0) {
    na = (int)((float)a * 0.62f);
  } else if (a < 64 && RgbLum(nr, ng, nb) < 0.45f) {
    na = (std::min)(255, (int)((float)a * 1.7f));
  } else if (a >= 96 && a <= 250 && RgbLum(nr, ng, nb) > 0.88f) {
    na = (std::min)(255, (int)((float)a * 1.12f));
  }
  if (na < 1) na = 1;
  return ((ImU32)na << IM_COL32_A_SHIFT) | ((ImU32)nb << IM_COL32_B_SHIFT) |
         ((ImU32)ng << IM_COL32_G_SHIFT) | ((ImU32)nr << IM_COL32_R_SHIFT);
}

ImU32 Pick(ImU32 darkColor, ImU32 lightColor) {
  return g_lightMode ? lightColor : darkColor;
}

ImU32 Raw(ImU32 color) { return color; }

ImU32 OutlineFor(ImU32 fill, ImU32 darkOutline) {
  if (!g_lightMode) return darkOutline;
  const int fr = (int)((fill >> IM_COL32_R_SHIFT) & 0xFF);
  const int fg = (int)((fill >> IM_COL32_G_SHIFT) & 0xFF);
  const int fb = (int)((fill >> IM_COL32_B_SHIFT) & 0xFF);
  const ImU32 a = darkOutline & IM_COL32_A_MASK;
  const ImU32 rgb = (RgbLum(fr, fg, fb) > 0.45f)
    ? (((ImU32)18 << 16) | ((ImU32)21 << 8) | (ImU32)26)      // tinta de papel
    : (((ImU32)255 << 16) | ((ImU32)255 << 8) | (ImU32)255);  // blanco de diseno
  return a | rgb;
}

ImU32 OnNav(ImU32 darkInk) {
  // En oscuro, o con un relleno de accion OSCURO, la tinta del diseno (blanca)
  // es la que lee. Solo con relleno claro Y modo claro hay que invertirla.
  if (!g_lightMode || !g_navLightFill) return darkInk;
  return Mode(darkInk);
}

Theme FromSettings(const Settings& settings) {
  const int swatch = (std::max)(0, (std::min)(7, settings.themeBaseColor));
  ImVec4 accent = settings.themeBaseColor == 8
    ? ImVec4(settings.customAccentColor[0], settings.customAccentColor[1], settings.customAccentColor[2], 1.0f)
    : kSwatches[swatch];
  // Si el acento elegido es neutro (negro / grafito / gris, saturación muy baja),
  // se preserva neutro sin contaminar con tonos verdosos ni saturación espuria.
  float accH, accS, accV;
  ImGui::ColorConvertRGBtoHSV(accent.x, accent.y, accent.z, accH, accS, accV);
  if (accS < 0.12f) {
    // Monocromático neutro: negro puro o grafito fiel a la selección del usuario
    accent = ImVec4(accent.x, accent.y, accent.z, 1.0f);
  } else if (accV < 0.28f) {
    // Si tiene color pero es excesivamente oscuro para distinguir su matiz,
    // elevar ligeramente su PROPIO valor sin alterar su matiz:
    accV = 0.28f;
    ImGui::ColorConvertHSVtoRGB(accH, accS, accV, accent.x, accent.y, accent.z);
  }
  // Modo arcoíris: rota el matiz del acento continuamente. Toda la interfaz
  // (menus, HUD, toasts) comparte este tema, así que el cambio es global.
  if (settings.uiRainbow) accent = RainbowShift(accent);

  // Color de ACCION (la barra del navbar). Se puede seguir el acento o tener
  // color propio; el arcoiris se aplica al que no venga ya rotado (si sigue al
  // acento, `accent` ya lo lleva y rotarlo otra vez seria doble giro).
  ImVec4 nav;
  if (settings.navFollowsAccent) {
    nav = accent;
  } else {
    nav = ImVec4((std::max)(0.0f, (std::min)(1.0f, settings.navColor[0])),
                 (std::max)(0.0f, (std::min)(1.0f, settings.navColor[1])),
                 (std::max)(0.0f, (std::min)(1.0f, settings.navColor[2])), 1.0f);
    if (settings.uiRainbow) nav = RainbowShift(nav);
    // Correcciones de LEGIBILIDAD sobre el color de accion, siempre
    // conservando el MATIZ elegido:
    {
      float hh, ss, vv;
      ImGui::ColorConvertRGBtoHSV(nav.x, nav.y, nav.z, hh, ss, vv);
      const float navLum = nav.x * .2126f + nav.y * .7152f + nav.z * .0722f;
      bool fix = false;
      if (ss < .12f) {
        // Tono monocromático neutro (negro / blanco / gris): no forzar saturación
        ss = 0.0f;
        fix = true;
      }
      else if (navLum < .10f) { if (ss < .25f) ss = .25f; vv = .45f; fix = true; }
      else if (ss < .35f && vv > .58f && navLum < 0.80f) { vv = .55f; fix = true; }
      if (fix) ImGui::ColorConvertHSVtoRGB(hh, ss, vv, nav.x, nav.y, nav.z);
    }
  }

  Theme theme;
  // MODO CLARO / OSCURO / NEGRO: se publica aqui porque FromSettings corre una vez por
  // frame ANTES de pintar (DrawMenuBackdrop / DrawMenu / HUD).
  g_lightMode = (settings.themeMode == 0 || !settings.themeDarkMode);
  g_blackMode = (settings.themeMode == 2);
  const bool light = g_lightMode;
  const bool black = g_blackMode;
  // En modo claro, el acento y el color de accion pasan por DeepenForPaper: el
  // celeste de marca es un tono PASTEL pensado para vivir sobre negro, y sobre
  // papel hay que bajarlo de valor (mismo matiz) para que los rellenos de accion,
  // los sliders, los switches y las barras de acento lean sobre blanco con la
  // tinta blanca que llevan encima. Los acentos ya oscuros no se tocan.
  if (light) {
    accent = DeepenForPaper(accent);
    nav = DeepenForPaper(nav);
  }
  // ¿Relleno de accion blanco puro? Lo lee Visual::OnNav para la tinta del navbar.
  g_navLightFill = NavPaletteOf(nav).lightFill;
  theme.accent = accent;
  theme.nav = nav;
  // Tintas y superficies del tema:
  theme.text = light ? ImVec4(.086f, .106f, .133f, 1.0f)
                     : ImVec4(.945f, .957f, .961f, 1.0f);
  theme.textMuted = light ? ImVec4(.376f, .408f, .443f, 1.0f)
                          : (black ? ImVec4(.60f, .63f, .66f, 1.0f) : ImVec4(.55f, .59f, .61f, 1.0f));
  // Vidrio neutro y denso:
  theme.surface = light
    ? ImVec4(.972f, .976f, .984f, (std::min)(1.0f, settings.glassOpacity * 1.18f))
    : (black ? ImVec4(0.0f, 0.0f, 0.0f, (std::min)(1.0f, settings.glassOpacity * 1.05f))
             : ImVec4(.105f, .120f, .138f, (std::min)(1.0f, settings.glassOpacity * 1.02f)));
  theme.surfaceAlt = light
    ? ImVec4(.902f, .914f, .933f, (std::min)(1.0f, settings.glassOpacity * 1.30f))
    : (black ? ImVec4(.035f, .035f, .045f, (std::min)(1.0f, settings.glassOpacity * 0.95f))
             : ImVec4(.150f, .168f, .190f, (std::min)(1.0f, settings.glassOpacity * 0.86f)));
  theme.border = light
    ? ImVec4(.145f, .165f, .196f, (std::min)(1.0f, settings.glassBorderOpacity * 1.15f))
    : (black ? ImVec4(.26f, .28f, .32f, settings.glassBorderOpacity * 0.95f)
             : ImVec4(.34f, .39f, .39f, settings.glassBorderOpacity * .85f));
  theme.opacity = settings.glassOpacity;
  theme.blur = settings.blurIntensity;
  theme.saturation = settings.glassSaturation;
  theme.glow = settings.uiGlow ? settings.glowIntensity / 55.0f : 0.0f;
  theme.shadow = settings.glassShadowIntensity;
  theme.rounding = settings.windowRounding;
  theme.motion = settings.uiAnimations && !settings.reduceMotion;
  // Degradado del tema: donde se aplica y con que segundo color / angulo.
  // Los knobs de "donde" son dos banderas para que el resto del render no tenga
  // que consultar el modo en cada punto.
  const int gradApply = (std::max)(0, (std::min)(2, settings.themeGradApply));
  theme.gradNav = settings.themeGradient && (gradApply == 0 || gradApply == 2);
  theme.gradAccent = settings.themeGradient && (gradApply == 1 || gradApply == 2);
  theme.accentB = ImVec4((std::max)(0.0f, (std::min)(1.0f, settings.themeGradB[0])),
                         (std::max)(0.0f, (std::min)(1.0f, settings.themeGradB[1])),
                         (std::max)(0.0f, (std::min)(1.0f, settings.themeGradB[2])), 1.0f);
  if (light) theme.accentB = DeepenForPaper(theme.accentB);   // misma regla que el acento
  theme.navB = theme.accentB;
  theme.gradAngle = settings.themeGradAngle;
  theme.chroma = settings.themeGradChroma && settings.themeGradient;
  // La velocidad del slider se multiplica por uiAnimSpeed (0.5x - 2x): el
  // chroma respira con el resto de las animaciones. FromSettings se evalua
  // cada frame, asi que el cambio del slider se ve al instante.
  theme.chromaSpeed = (std::max)(0.1f, (std::min)(2.0f, settings.themeGradChromaSpeed)) *
                      (std::max)(0.5f, (std::min)(2.0f, settings.uiAnimSpeed));
  // Publica el estado global: fase LINEAL 0..1 para flujo continuo en una
  // sola direccion (el muestreo ciclico c0->c1->c0 no tiene costura).
  // 0.22 ciclos/s a velocidad 1x. Con reduceMotion se congela en 0.
  g_chromaOn = theme.chroma && theme.motion;
  if (g_chromaOn) {
    g_chromaShift = fmodf((float)ImGui::GetTime() * 0.22f * theme.chromaSpeed, 1.0f);
    if (g_chromaShift < 0.0f) g_chromaShift += 1.0f;
  } else {
    g_chromaShift = 0.0f;
  }
  return theme;
}

ImU32 Color(const ImVec4& color, float alpha) {
  ImVec4 adjusted = color;
  adjusted.w = (std::max)(0.0f, (std::min)(1.0f, adjusted.w * alpha));
  return ImGui::ColorConvertFloat4ToU32(adjusted);
}

ImU32 Accent(const Theme& theme, float alpha) { return Color(theme.accent, alpha); }
ImU32 Nav(const Theme& theme, float alpha) { return Color(theme.nav, alpha); }

// --- Rampas del tema con degradado -------------------------------------------
// Muestreo CICLICO c0->c1->c0 para el chroma: fluye SIEMPRE en la misma
// direccion sin la costura del bucle lineal (en v=0 y v=1 el color es c0,
// en v=0.5 es c1: banda continua en movimiento).
static ImU32 LerpRgbCycle(ImU32 c0, ImU32 c1, float v, float alpha) {
  v = fmodf(v, 1.0f);
  if (v < 0.0f) v += 1.0f;
  if (v < 0.5f) return LerpRgb(c0, c1, v * 2.0f, alpha);
  return LerpRgb(c1, c0, (v - 0.5f) * 2.0f, alpha);
}
float ChromaU(const Theme& theme, float u) {
  u = (std::max)(0.0f, (std::min)(1.0f, u));
  if (!theme.chroma || !theme.motion) return u;
  return u + g_chromaShift;
}
ImU32 LerpRgb(ImU32 a, ImU32 b, float t, float alpha) {
  t = (std::max)(0.0f, (std::min)(1.0f, t));
  const int ar = (int)((a >> IM_COL32_R_SHIFT) & 0xFF);
  const int ag = (int)((a >> IM_COL32_G_SHIFT) & 0xFF);
  const int ab = (int)((a >> IM_COL32_B_SHIFT) & 0xFF);
  const int aa = (int)((a >> IM_COL32_A_SHIFT) & 0xFF);
  const int br = (int)((b >> IM_COL32_R_SHIFT) & 0xFF);
  const int bg = (int)((b >> IM_COL32_G_SHIFT) & 0xFF);
  const int bb = (int)((b >> IM_COL32_B_SHIFT) & 0xFF);
  const int ba = (int)((b >> IM_COL32_A_SHIFT) & 0xFF);
  const int r = (int)((float)ar + ((float)br - (float)ar) * t + 0.5f);
  const int g = (int)((float)ag + ((float)bg - (float)ag) * t + 0.5f);
  const int bl = (int)((float)ab + ((float)bb - (float)ab) * t + 0.5f);
  int al = (int)(((float)aa + ((float)ba - (float)aa) * t) * alpha + 0.5f);
  al = (std::max)(0, (std::min)(255, al));
  return IM_COL32(r, g, bl, al);
}

ImU32 AccentAt(const Theme& theme, float u, float alpha) {
  if (!theme.gradAccent) return Accent(theme, alpha);
  u = (std::max)(0.0f, (std::min)(1.0f, u));
  if (theme.chroma && theme.motion)
    return LerpRgbCycle(Color(theme.accent, 1.0f), Color(theme.accentB, 1.0f),
                        u + g_chromaShift, alpha);
  return Color(Mix(theme.accent, theme.accentB, u), alpha);
}

ImU32 NavAt(const Theme& theme, float u, float alpha) {
  if (!theme.gradNav) return Nav(theme, alpha);
  u = (std::max)(0.0f, (std::min)(1.0f, u));
  if (theme.chroma && theme.motion)
    return LerpRgbCycle(Color(theme.nav, 1.0f), Color(theme.navB, 1.0f),
                        u + g_chromaShift, alpha);
  return Color(Mix(theme.nav, theme.navB, u), alpha);
}

// Oscurece un color en RGB (el alfa no cambia). El velo inferior de las barras
// de accion es una sombra INTERNA: el relleno es opaco y el resultado no debe
// depender del fondo que haya detras del panel.
static ImU32 DarkenRgb(ImU32 c, float f) {
  if (f >= 0.999f) return c;
  if (f < 0.0f) f = 0.0f;
  const ImU32 r = (ImU32)((float)((c >> IM_COL32_R_SHIFT) & 0xFF) * f + 0.5f);
  const ImU32 g = (ImU32)((float)((c >> IM_COL32_G_SHIFT) & 0xFF) * f + 0.5f);
  const ImU32 b = (ImU32)((float)((c >> IM_COL32_B_SHIFT) & 0xFF) * f + 0.5f);
  return (c & IM_COL32_A_MASK) | (r << IM_COL32_R_SHIFT) | (g << IM_COL32_G_SHIFT) |
         (b << IM_COL32_B_SHIFT);
}

// NUCLEO del relleno con rampa de dos colores (+ velo inferior opcional).
//
// Se compone por PIEZAS EXACTAS con color POR VERTICE en vez de trazar filas de
// 2px recortando el arco (como VerticalSheen): las filas dejaban las esquinas en
// escalera (~2px por escalon) y con la rampa encendida se veian "pixeladas",
// porque el relleno de la pieza ya no es un color plano que disimule el borde.
//   - 5 bandas rectas (centro + arriba/abajo + izquierda/derecha): quads con
//     color por esquina (interpolar entre los dos triangulos reproduce EXACTA
//     cualquier funcion lineal, asi que sirve para cualquier angulo);
//   - 4 esquinas: abanico de triangulos sobre el arco REAL de radio `rounding`,
//     con el color evaluado en cada vertice (el centro del abanico y cada punto
//     del arco comparten formula con la banda vecina -> casan sin costura);
//   - cada tramo del arco lleva un filo de 1px del color del arco a alfa 0 (el
//     mismo truco del relleno con AA de ImGui): borde suave, sin escalera.
// `shade` (0..1) oscurece el color del borde inferior (velo de volumen) EN EL
// MISMO vertice, asi que el velo respeta la silueta y el angulo como el relleno:
// antes se pintaba aparte con AddRectFilledMultiColor SIN redondeo y con la rampa
// encendida asomaba un cuadrado oscuro alrededor de cada esquina redondeada.
static void FillGradientCore(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
                             ImU32 c0, ImU32 c1, float angleDeg, float alpha, float shade) {
  if (!draw) return;
  const float w = max.x - min.x, h = max.y - min.y;
  if (w <= 1.0f || h <= 1.0f) return;
  const float rad = angleDeg * 3.14159265f / 180.0f;
  const float dx = cosf(rad), dy = sinf(rad);
  const float L = fabsf(dx) * w + fabsf(dy) * h;   // proyeccion del rect en la direccion
  const float r = (std::min)((std::max)(0.0f, rounding), (std::min)(w * 0.5f, h * 0.5f));
  if (L <= 0.001f) {
    draw->AddRectFilled(min, max, LerpRgb(c0, c1, 0.0f, alpha), r);
    return;
  }
  // Origen de la rampa: la esquina que queda mas atras en esa direccion.
  const float ox = (dx >= 0.0f) ? min.x : max.x;
  const float oy = (dy >= 0.0f) ? min.y : max.y;
  const float invH = 1.0f / h;
  // Color de un punto: MISMA formula en todas las piezas (rampa + velo).
  // Con chroma, muestreo ciclico: flujo continuo sin costura.
  auto colAt = [&](float x, float y) {
    float t = ((x - ox) * dx + (y - oy) * dy) / L;
    t = (std::max)(0.0f, (std::min)(1.0f, t));
    ImU32 c;
    if (g_chromaOn) c = LerpRgbCycle(c0, c1, t + g_chromaShift, alpha);
    else c = LerpRgb(c0, c1, t, alpha);
    if (shade > 0.0005f) {
      float u = (y - min.y) * invH;
      u = (std::max)(0.0f, (std::min)(1.0f, u));
      c = DarkenRgb(c, 1.0f - shade * u);
    }
    return c;
  };
  // Banda recta: un quad con el color de sus 4 esquinas (sin redondeo el rect
  // entero sale de una sola pasada).
  auto band = [&](float x0, float y0, float x1, float y1) {
    if (x1 - x0 <= 0.01f || y1 - y0 <= 0.01f) return;
    draw->AddRectFilledMultiColor(ImVec2(x0, y0), ImVec2(x1, y1),
                                  colAt(x0, y0), colAt(x1, y0), colAt(x1, y1), colAt(x0, y1));
  };
  if (r <= 0.5f) { band(min.x, min.y, max.x, max.y); return; }

  // El filo NO se saca hacia fuera. Las barras y botones llevan un contorno oscuro
  // de 1px CENTRADO en el filo (cubre +-0.5px): un filo anti-aliased que se extienda
  // hacia fuera (el truco habitual de ImGui) asoma POR ENCIMA del contorno y, como
  // los tramos rectos se pintan duros, ese "sobrante" de color solo aparece en las
  // CURVAS: se veia como una segunda esquina redondeada del color pegada a la de
  // verdad (y en los tramos rectos, nada). Tampoco se encoge el relleno: si se
  // encoge queda una linea del fondo asomando entre el contorno y el relleno. El
  // relleno llega EXACTAMENTE a la silueta y el contorno de encima da el borde
  // suave: ni color por fuera, ni hueco por dentro.
  const float gx0 = min.x, gy0 = min.y;
  const float gx1 = max.x, gy1 = max.y;
  const float gr = r;

  // ---- 5 bandas rectas del rect redondeado (rect interior + sus lados) ----
  band(gx0 + gr, gy0, gx1 - gr, gy0 + gr);         // arriba
  band(gx0 + gr, gy1 - gr, gx1 - gr, gy1);         // abajo
  band(gx0, gy0 + gr, gx0 + gr, gy1 - gr);         // izquierda
  band(gx1 - gr, gy0 + gr, gx1, gy1 - gr);         // derecha
  band(gx0 + gr, gy0 + gr, gx1 - gr, gy1 - gr);    // centro

  // ---- 4 esquinas: abanico con color por vertice + franja AA de 1px ----
  // La franja AA vive POR DENTRO de la silueta (borde exterior transparente,
  // 1px hacia adentro opaco): suaviza la curva sin asomar color por fuera del
  // contorno oscuro de 1px que se dibuja despues. Sin ella el arco queda en
  // escalera y con la rampa encendida se ve "pixeleado".
  const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
  const int segs = (std::max)(8, (std::min)(24, (int)ceilf(gr * 2.0f)));
  const float kPi = 3.14159265f;
  auto cornerFan = [&](float cx, float cy, float degFrom) {
    const float a0 = degFrom * kPi / 180.0f;
    ImVec2 pts[25];   // segs + 1 puntos (segs <= 24)
    for (int i = 0; i <= segs; i++) {
      const float a = a0 + (kPi * 0.5f) * (float)i / (float)segs;
      pts[i] = ImVec2(cx + cosf(a) * gr, cy + sinf(a) * gr);
    }
    // Relleno solido: abanico (centro + cada par de puntos) ENCOGIDO 1px hacia
    // adentro cuando hay franja AA: si el solido llegara hasta el arco, su borde
    // duro quedaria debajo de la franja transparente y la escalera seguiria
    // viendose. OJO: PrimVtx YA escribe el indice de cada vertice (equivale a
    // PrimWriteIdx + PrimWriteVtx), asi que no hay que escribir indices aparte:
    // hacerlo desborda el IdxBuffer y crashea.
    const bool useAA = gr > 1.5f;
    const float ri = useAA ? gr - 1.0f : gr;
    ImVec2 inPts[25];
    for (int i = 0; i <= segs; i++) inPts[i] = ImVec2(cx + (pts[i].x - cx) * (ri / gr),
                                                      cy + (pts[i].y - cy) * (ri / gr));
    const ImU32 cc = colAt(cx, cy);
    draw->PrimReserve(segs * 3, segs * 3);
    for (int i = 0; i < segs; i++) {
      draw->PrimVtx(ImVec2(cx, cy), uv, cc);
      draw->PrimVtx(inPts[i], uv, colAt(inPts[i].x, inPts[i].y));
      draw->PrimVtx(inPts[i + 1], uv, colAt(inPts[i + 1].x, inPts[i + 1].y));
    }
    // Franja AA interior de 1px: del arco - 1px (opaco) al arco (transparente).
    // Nada se extiende fuera de la silueta, asi que el contorno la tapa.
    if (useAA) {
      draw->PrimReserve(segs * 6, segs * 6);
      for (int i = 0; i < segs; i++) {
        const ImU32 cIn0 = colAt(inPts[i].x, inPts[i].y);
        const ImU32 cIn1 = colAt(inPts[i + 1].x, inPts[i + 1].y);
        const ImU32 cOut0 = colAt(pts[i].x, pts[i].y) & ~IM_COL32_A_MASK;
        const ImU32 cOut1 = colAt(pts[i + 1].x, pts[i + 1].y) & ~IM_COL32_A_MASK;
        // Tri 1: in0, in1, out1
        draw->PrimVtx(inPts[i], uv, cIn0);
        draw->PrimVtx(inPts[i + 1], uv, cIn1);
        draw->PrimVtx(pts[i + 1], uv, cOut1);
        // Tri 2: in0, out1, out0
        draw->PrimVtx(inPts[i], uv, cIn0);
        draw->PrimVtx(pts[i + 1], uv, cOut1);
        draw->PrimVtx(pts[i], uv, cOut0);
      }
    }
  };
  cornerFan(gx0 + gr, gy0 + gr, 180.0f);   // arriba-izquierda (180 -> 270)
  cornerFan(gx1 - gr, gy0 + gr, 270.0f);   // arriba-derecha   (270 -> 360)
  cornerFan(gx1 - gr, gy1 - gr,   0.0f);   // abajo-derecha    (0   -> 90)
  cornerFan(gx0 + gr, gy1 - gr,  90.0f);   // abajo-izquierda  (90  -> 180)
}

// Relleno con la rampa de dos colores (sin velo).
void FillGradient(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
                  ImU32 c0, ImU32 c1, float angleDeg, float alpha) {
  FillGradientCore(draw, min, max, rounding, c0, c1, angleDeg, alpha, 0.0f);
}

// Igual, pero con el VELO INFERIOR de las barras de accion: el color se oscurece
// hasta `shade` (0..1) en el borde inferior, por vertice y dentro de la MISMA
// silueta. Con c0 == c1 sirve tambien para un relleno plano con velo.
void FillGradientShade(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
                       ImU32 c0, ImU32 c1, float angleDeg, float shade, float alpha) {
  FillGradientCore(draw, min, max, rounding, c0, c1, angleDeg, alpha, shade);
}

// ---------------------------------------------------------------------------
// Familia del color de accion derivada en HSV.
//
// Los literales del diseno original (base #f30910) eran: hover (255,45,55),
// velo (255,55,65), pulsado (214,8,14), filo (255,90,100) y tinta del icono
// (140,5,12). Todos se reproducen con estos multiplicadores:
//   hover  S*0.94 V*1.12   -> (255,24,24)  ~ (255,45,55)
//   deep   S*1.00 V*0.86   -> (209,8,14)   ~ (214,8,14)
//   edge   S*0.62 V*1.30   -> (255,103,103) ~ (255,90,100)
//   ink    S*1.00 V*0.55   -> (134,5,7)    ~ (140,5,12)
// Asi el look por defecto no cambia y cualquier otro matiz mantiene el mismo
// contraste entre estados.
NavPalette NavPaletteOf(const ImVec4& base) {
  float h, s, v;
  ImGui::ColorConvertRGBtoHSV(base.x, base.y, base.z, h, s, v);
  auto tone = [&](float sMul, float vMul) {
    float ss = s * sMul, vv = v * vMul;
    ss = (std::max)(0.0f, (std::min)(1.0f, ss));
    vv = (std::max)(0.0f, (std::min)(1.0f, vv));
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(h, ss, vv, r, g, b);
    return ImVec4(r, g, b, 1.0f);
  };
  NavPalette p;
  p.base = ImVec4(base.x, base.y, base.z, 1.0f);
  p.hover = tone(0.94f, 1.12f);
  p.veil = p.hover;
  p.deep = tone(1.00f, 0.86f);
  p.edge = tone(0.62f, 1.30f);
  p.ink = tone(1.00f, 0.55f);
  // Tinta de un relleno CLARO: mas profunda que la normal, porque sobre el
  // celeste de marca el reposo y el hover tienen que leerse de verdad.
  // Este comportamiento de adaptacion a tinta oscura aplica UNICAMENTE al color BLANCO.
  // Cualquier otro color claro (celeste, cian, menta, ambar, amarillo, etc.) conserva los
  // iconos en blanco nitido sobre el boton del navbar.
  const float lum = (base.x * 0.2126f + base.y * 0.7152f + base.z * 0.0722f);
  p.lightFill = (lum > 0.85f && s < 0.12f);
  return p;
}

ImU32 ScaleAlpha(ImU32 color, float factor) {
  const int a = (int)(((color >> IM_COL32_A_SHIFT) & 0xFF) * factor);
  return (color & ~IM_COL32_A_MASK) | (ImU32)((std::max)(0, (std::min)(255, a)) << IM_COL32_A_SHIFT);
}

void OuterGlow(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
               ImU32 color, float strength, float expand) {
  if (!draw || strength <= 0.0f || expand <= 0.0f) return;
  // Tres pasadas: halo amplio y tenue -> medio -> cercano y denso.
  // El escalado del alfa evita el "anillo duro" de una sola pasada.
  struct Layer { float k; float a; };
  const Layer layers[3] = { { 1.00f, 0.16f }, { 0.60f, 0.30f }, { 0.28f, 0.55f } };
  for (const Layer& ly : layers) {
    const float e = expand * ly.k;
    draw->AddRectFilled(ImVec2(min.x - e, min.y - e), ImVec2(max.x + e, max.y + e),
                        ScaleAlpha(color, ly.a * strength), rounding + e);
  }
}

ImVec4 RainbowShift(const ImVec4& color, float speed, float phase) {
  float h, s, v;
  ImGui::ColorConvertRGBtoHSV(color.x, color.y, color.z, h, s, v);
  // Fase global animada: todos los elementos que usan el tema rotan juntos.
  h = fmodf(h + (float)ImGui::GetTime() * speed + phase, 1.0f);
  ImVec4 out = color;
  ImGui::ColorConvertHSVtoRGB(h, s, v, out.x, out.y, out.z);
  return out;
}

void DrawGlow(ImDrawList* draw, const ImVec2& min, const ImVec2& max, const Theme& theme,
              float rounding, float strength) {
  if (!draw || theme.glow <= .01f) return;
  if (rounding < 0.0f) rounding = theme.rounding;
  const float alpha = .055f * theme.glow * strength;
  draw->AddRectFilled(ImVec2(min.x - 5.0f, min.y - 5.0f), ImVec2(max.x + 5.0f, max.y + 5.0f),
                      Accent(theme, alpha), rounding + 5.0f);
  draw->AddRectFilled(ImVec2(min.x - 2.0f, min.y - 2.0f), ImVec2(max.x + 2.0f, max.y + 2.0f),
                      Accent(theme, alpha * 1.25f), rounding + 2.0f);
}

float CornerArcInset(float rounding, float dy) {
  if (rounding <= 0.0f) return 0.0f;
  if (dy <= 0.0f) return rounding;   // justo en el borde: la silueta empieza en el arco
  if (dy >= rounding) return 0.0f;   // ya en la zona recta del contorno
  const float d = rounding - dy;
  return rounding - sqrtf((std::max)(0.0f, rounding * rounding - d * d));
}

float BevelCut(float rounding) {
  // 0.5px de margen: las lineas de bisel viven a 0.5px del borde del panel.
  return (std::max)(2.0f, CornerArcInset(rounding, 0.5f) + 0.5f);
}

void VerticalSheen(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
                   float bandHeight, ImU32 topColor, ImU32 bottomColor) {
  if (!draw) return;
  const float w = max.x - min.x, h = max.y - min.y;
  if (w <= 2.0f || h <= 6.0f) return;
  // ImGui recorta el redondeo al tamano real del rect (PathRect).
  const float r = (std::min)((std::max)(0.0f, rounding), (std::min)(w * 0.5f, h * 0.5f));
  const float band = (std::min)(bandHeight, h);
  if (band <= 1.0f) return;

  const int topA = (int)((topColor & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT);
  const int botA = (int)((bottomColor & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT);
  const ImU32 rgb = topColor & ~IM_COL32_A_MASK;

  // 2px por fila: degradado continuo con muy pocos draw calls.
  const int rows = (std::max)(1, (int)ceilf(band / 2.0f));
  const float rowH = band / (float)rows;
  for (int i = 0; i < rows; i++) {
    const float y0 = min.y + rowH * (float)i;
    const float y1 = (i + 1 == rows) ? (min.y + band) : (y0 + rowH);
    // Fresnel: caida ease-out cubica (luz cenital real, no lineal).
    float t = (((y0 + y1) * 0.5f - min.y) / band);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    const float te = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    const int a = (int)(topA + (botA - topA) * te + 0.5f);
    if (a <= 1) continue;
    // Inset del arco en el punto mas estrecho de la fila: el relleno queda
    // siempre DENTRO de la silueta (nunca una esquina cuadrada por fuera).
    const float inset = (std::max)(CornerArcInset(r, y0 - min.y), CornerArcInset(r, max.y - y1));
    const ImVec2 q0(min.x + inset, y0), q1(max.x - inset, y1);
    if (q1.x - q0.x <= 0.5f) continue;
    draw->AddRectFilled(q0, q1, rgb | ((ImU32)a << IM_COL32_A_SHIFT));
  }
}

void DrawGlass(ImDrawList* draw, const ImVec2& min, const ImVec2& max, const Theme& theme,
               float rounding, bool alternate, bool highlight) {
  if (!draw) return;
  if (rounding < 0.0f) rounding = theme.rounding;
  const ImVec4 fill = alternate ? theme.surfaceAlt : theme.surface;
  if (highlight) DrawGlow(draw, min, max, theme, rounding, .70f);

  // 1. Tinte base translúcido del vidrio
  draw->AddRectFilled(min, max, Color(fill), rounding);

  // 2. Curvatura de reflexión líquida (Fresnel Sheen): degradado cenital sutil.
  // Se traza fila a fila siguiendo el arco de las esquinas: con el clip
  // rectangular de ImGui el degradado dejaba esquinas cuadradas de luz fuera
  // del contorno redondeado del panel.
  VerticalSheen(draw, min, max, rounding, (std::min)(38.0f, (max.y - min.y) * 0.55f),
                Mode(IM_COL32(255, 255, 255, highlight ? 32 : 20)), Mode(IM_COL32(255, 255, 255, 0)));

  // 3. Borde dual: corte oscuro exterior + filo de luz interior.
  // Elimina el "anillo lechoso" de un solo borde claro.
  draw->AddRect(min, max, Mode(IM_COL32(0, 0, 0, 110)), rounding, 1.0f, 0);
  const float borderAlpha = highlight ? 0.36f : (0.16f + theme.border.w * 0.5f);
  draw->AddRect(ImVec2(min.x + 1.0f, min.y + 1.0f), ImVec2(max.x - 1.0f, max.y - 1.0f),
                Color(ImVec4(0.88f, 0.94f, 1.0f, 1.0f), borderAlpha), (std::max)(0.0f, rounding - 1.0f), 1.0f, 0);

  // 4. Bisel Especular Cenital Apple (1px Top Fresnel Rim Highlight)
  // Curvo: centro brillante, caida hacia las esquinas (sin filo recto).
  // La luz física cenital incide en el canto superior del cristal tallado.
  const float cut = BevelCut(rounding);
  if (max.x - min.x > cut * 2.0f) {
    const float cx0 = min.x + cut;
    const float cx1 = max.x - cut;
    const float span = cx1 - cx0;
    const float q = span * 0.22f;
    const ImU32 specHi = highlight
        ? Color(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), 0.70f)
        : Color(ImVec4(0.96f, 0.98f, 1.0f, 1.0f), 0.42f);
    const ImU32 specLo = ScaleAlpha(specHi, 0.35f);
    draw->AddLine(ImVec2(cx0, min.y + 0.5f), ImVec2(cx0 + q, min.y + 0.5f), specLo, 1.0f);
    draw->AddLine(ImVec2(cx0 + q, min.y + 0.5f), ImVec2(cx1 - q, min.y + 0.5f), specHi, 1.0f);
    draw->AddLine(ImVec2(cx1 - q, min.y + 0.5f), ImVec2(cx1, min.y + 0.5f), specLo, 1.0f);

    // Sombra interior superior (profundidad del cristal, 1px bajo el filo).
    draw->AddLine(ImVec2(cx0 + 1.0f, min.y + 1.5f), ImVec2(cx1 - 1.0f, min.y + 1.5f),
                  Mode(IM_COL32(0, 0, 0, 26)), 1.0f);

    // Micro-rebote difuso inferior (subsurface bounce)
    draw->AddLine(ImVec2(min.x + cut, max.y - 0.5f),
                  ImVec2(max.x - cut, max.y - 0.5f),
                  Mode(IM_COL32(255, 255, 255, 16)), 1.0f);
  }
}

float EaseOut(const Theme& theme, float value) {
  value = (std::max)(0.0f, (std::min)(1.0f, value));
  if (!theme.motion) return value >= 1.0f ? 1.0f : 0.0f;
  const float inverse = 1.0f - value;
  return 1.0f - inverse * inverse * inverse;
}

// ---------------------------------------------------------------------------
// Glifo de icono con GIRO real (compartido por el Menu y el HUD).
// ---------------------------------------------------------------------------
void DrawIconGlyph(ImDrawList* draw, ImFont* font, ImWchar codepoint, const ImVec2& center,
                   float px, ImU32 color, float rotDeg) {
  if (!draw || !font || px <= 0.0f || !font->OwnerAtlas) return;
  // La fuente de iconos se hornea a 30px (Render::IconFont): se dibuja desde esa
  // talla y se escala, que es lo que mantiene el glifo nitido a cualquier tamaño.
  ImFontBaked* baked = font->GetFontBaked(30.0f);
  if (!baked || baked->Size <= 0.0f) return;
  ImFontGlyph* g = baked->FindGlyphNoFallback(codepoint);
  if (!g || !g->Visible) return;
  const float scale = px / baked->Size;
  const float w = (g->X1 - g->X0) * scale;
  const float h = (g->Y1 - g->Y0) * scale;
  if (w <= 0.0f || h <= 0.0f) return;
  const float x0 = center.x - w * 0.5f, x1 = center.x + w * 0.5f;
  const float y0 = center.y - h * 0.5f, y1 = center.y + h * 0.5f;

  const float rad = rotDeg * 3.14159265f / 180.0f;
  const float cs = cosf(rad), sn = sinf(rad);
  auto rot = [&](float x, float y) {
    const float dx = x - center.x, dy = y - center.y;
    return ImVec2(center.x + dx * cs - dy * sn, center.y + dx * sn + dy * cs);
  };
  const ImVec2 p0 = rot(x0, y0);
  const ImVec2 p1 = rot(x1, y0);
  const ImVec2 p2 = rot(x1, y1);
  const ImVec2 p3 = rot(x0, y1);
  const ImU32 c = g->Colored ? (color | ~IM_COL32_A_MASK) : color;
  draw->PushTextureID(font->OwnerAtlas->TexRef.GetTexID());
  draw->PrimReserve(6, 4);
  draw->PrimQuadUV(p0, p1, p2, p3, ImVec2(g->U0, g->V0), ImVec2(g->U1, g->V0),
                   ImVec2(g->U1, g->V1), ImVec2(g->U0, g->V1), c);
  draw->PopTextureID();
}

// ---------------------------------------------------------------------------
// Icono de la marca Cloud Client: las NUBES (reicon `clouds`, weight Outline).
// ---------------------------------------------------------------------------
// La mascara de alfa vive en Render/CloudIconData.h y se sube UNA vez como
// textura blanca; el tinte y el brillo los pone cada pantalla. `Texture()` se
// implementa en cada binario (OpenGL aqui, D3D11 en el launcher y el inyector).
void DrawCloudIcon(ImDrawList* draw, const ImVec2& center, float size, ImU32 color,
                   float rotDeg, ImU32 glow) {
  Render::CloudIcon::Draw(draw, center, size, color, rotDeg, glow);
}

// ---------------------------------------------------------------------------
// Barra de ACCION (navbar / encabezados de listas y modales / notificaciones).
// Transcribe el .nav-item del v8 usando la familia derivada del color de accion
// del tema, de modo que el HUD y el Menu dibujan exactamente lo mismo.
// ---------------------------------------------------------------------------
void DrawActionBar(ImDrawList* draw, const ImVec2& b0, const ImVec2& b1, const Theme& theme,
                   float hover, float alpha, float rounding) {
  if (!draw || b1.x <= b0.x || b1.y <= b0.y) return;
  const NavPalette pal = NavPaletteOf(theme.nav);
  const bool light = g_lightMode;
  // El relleno es el color de accion del tema tal cual: en modo claro ya viene
  // asentado desde FromSettings (DeepenForPaper), asi que aqui no se retoca el
  // color (un solo sitio decide el tono; el resto solo lo pinta).
  const ImU32 base = Color(pal.base);
  const ImU32 veil = Color(pal.veil);
  const ImU32 hov = Color(pal.hover);
  const ImU32 edge = Color(pal.edge);
  const float he = (std::max)(0.0f, (std::min)(1.0f, hover));

  // Sombra de contacto + relleno + velo inferior (da volumen sin vidrio). El
  // velo va DENTRO del relleno (FillGradientShade, por vertice): respeta las
  // esquinas redondeadas y el angulo. Antes se pintaba aparte con
  // AddRectFilledMultiColor SIN redondeo, y con la rampa encendida se veia un
  // cuadrado oscuro alrededor de cada esquina (T("esquinas redondeadas del color").
  //
  // CON RAMPA el velo va APAGADO: el oscurecimiento de hasta 7% en el borde
  // inferior, sobre la rampa morada (que abajo ya lleva el morado oscuro de
  // navB), crea una banda oscura que SIGUE EL ARCO de la esquina inferior y se
  // ve como una "segunda esquina redondeada" de otro morado (verificado
  // rasterizando la esquina real: con color plano el mismo velo es
  // imperceptible y se queda; la rampa ya da la variacion de tono por si sola).
  OuterGlow(draw, b0, b1, rounding, ScaleAlpha(Mode(IM_COL32(0, 0, 0, 122)), alpha), 1.0f, 4.0f);
  // Velo inferior mas marcado en claro (da el canto de la pastilla sin sombras
  // duras, que sobre papel se ensucian).
  const float kVeil = (light ? 30.0f : 17.0f) / 255.0f;
  if (theme.gradNav) {
    const NavPalette palB = NavPaletteOf(theme.navB);
    FillGradientShade(draw, b0, b1, rounding, base, Color(palB.base),
                      theme.gradAngle, light ? 12.0f / 255.0f : 0.0f, alpha);
  } else {
    const ImU32 flat = ScaleAlpha(base, alpha);
    FillGradientShade(draw, b0, b1, rounding, flat, flat, 0.0f, kVeil, alpha);
  }
  if (he > 0.01f) {
    draw->AddRectFilled(b0, b1, ScaleAlpha(ScaleAlpha(veil, 60.0f / 255.0f * he), alpha), rounding);
  }
  // Contorno: en claro es una linea OSCURA de verdad (sobre papel un contorno
  // negro al 55% desaparecia y la pastilla quedaba flotando).
  draw->AddRect(b0, b1, ScaleAlpha(Pick(IM_COL32(0, 0, 0, 140), IM_COL32(26, 30, 36, 200)), alpha),
                rounding, 1.0f, 0);
  if (he > 0.01f) {
    OuterGlow(draw, b0, b1, rounding, ScaleAlpha(ScaleAlpha(hov, 70.0f / 255.0f * he), alpha), 1.0f, 5.0f);
    draw->AddRect(b0, b1, ScaleAlpha(ScaleAlpha(edge, 230.0f / 255.0f * he), alpha), rounding, 1.0f, 0);
  }
  // Filo cenital: recortado con el arco de las esquinas para no asomar recto.
  const float bc = BevelCut(rounding);
  if (b1.x - b0.x > bc * 2.0f) {
    draw->AddLine(ImVec2(b0.x + bc, b0.y + 0.5f), ImVec2(b1.x - bc, b0.y + 0.5f),
                  ScaleAlpha(Pick(IM_COL32(255, 255, 255, 15), IM_COL32(255, 255, 255, 120)), alpha),
                  1.0f);
  }
}

// ---------------------------------------------------------------------------
// Proyeccion 3D -> 2D.
//
// Dos caminos, en este orden:
//  1) MATRICES REALES del frame (Render::GetWorldMatrices): la proyeccion y la
//     modelview que el juego acaba de usar para el mundo. Es la via EXACTA: trae
//     el zoom de OptiFine/Lunar (que no toca `fovSetting`), el bobbing de la
//     vista, la sacudida de dano y la tercera persona. Solo se usa si la muestra
//     CUADRA con la camara del frame, porque tambien pasan por GL pases que no
//     son el mundo (cielo, nubes, overlays a pantalla completa).
//  2) Matematica propia con la convencion de angulos del cliente (la misma que
//     usa el aim: targetYaw = atan2(dz,dx) - 90). forward = (-sin yaw, -sin pitch
//     con signo MC, cos yaw) * cos pitch; right = (-fz, 0, fx); up = right x fwd,
//     y FOV vertical de la camara del frame.
//
// En los dos caminos el ojo sale INTERPOLADO con partialTicks (+ getEyeHeight y,
// en tercera persona, el desplazamiento hacia atras) y el FOV del propio metodo
// del juego: ver JNI::GetViewCamera.
// ---------------------------------------------------------------------------

// La muestra capturada del GL sirve solo si es la del mundo: proyeccion en
// perspectiva y modelview de camara cuyo OJO implicado (ojo = -R^T * t) cae
// cerca del ojo de la camara del frame (tolerancia de 6 bloques: cubre el
// bobbing y la tercera persona) y que mira hacia donde mira la camara (eso
// descarta la identidad que dejan los pases 2D).
static bool MatricesMatchCamera(const float* p, const float* m,
                                double ex, double ey, double ez, float yaw, float pitch) {
  if (!(p[11] < 0.0f) || p[15] != 0.0f || !(p[5] > 0.01f)) return false;
  const float fov = 2.0f * atanf(1.0f / p[5]) * 57.29577951f;
  if (!(fov > 5.0f) || !(fov < 170.0f)) return false;
  if (fabsf(p[2]) > 1e-3f || fabsf(p[6]) > 1e-3f) return false;
  if (fabsf(m[3]) > 1e-3f || fabsf(m[7]) > 1e-3f || fabsf(m[11]) > 1e-3f) return false;
  if (fabsf(m[15] - 1.0f) > 1e-3f) return false;
  for (int i = 0; i < 3; ++i) {
    const float len = m[i] * m[i] + m[4 + i] * m[4 + i] + m[8 + i] * m[8 + i];
    if (len < 0.97f || len > 1.03f) return false;
  }
  const double cx = -((double)m[0] * m[12] + (double)m[1] * m[13] + (double)m[2] * m[14]);
  const double cy = -((double)m[4] * m[12] + (double)m[5] * m[13] + (double)m[6] * m[14]);
  const double cz = -((double)m[8] * m[12] + (double)m[9] * m[13] + (double)m[10] * m[14]);
  const double dx = cx - ex, dy = cy - ey, dz = cz - ez;
  if (dx * dx + dy * dy + dz * dz > 36.0) return false;   // 6 bloques
  // Direccion: el eje -Z de la camara en el mundo es -(columna 3 de R).
  const float fx = -m[2], fy = -m[6], fz = -m[10];
  const float yr = yaw * 3.14159265f / 180.0f;
  const float pr = pitch * 3.14159265f / 180.0f;
  const float cp = cosf(pr);
  const float wx = -sinf(yr) * cp, wy = -sinf(pr), wz = cosf(yr) * cp;
  return (fx * wx + fy * wy + fz * wz) > 0.75f;   // ~41 grados de margen
}

// clip = P * M * v, con el orden de columnas de OpenGL.
static void ProjectMatrices(const Camera& cam, double x, double y, double z,
                            float& cx, float& cy, float& cw) {
  const float* m = cam.model;
  const float* p = cam.proj;
  const float fx = (float)x, fy = (float)y, fz = (float)z;
  const float mvx = m[0] * fx + m[4] * fy + m[8] * fz + m[12];
  const float mvy = m[1] * fx + m[5] * fy + m[9] * fz + m[13];
  const float mvz = m[2] * fx + m[6] * fy + m[10] * fz + m[14];
  const float mvw = m[3] * fx + m[7] * fy + m[11] * fz + m[15];
  cx = p[0] * mvx + p[4] * mvy + p[8] * mvz + p[12] * mvw;
  cy = p[1] * mvx + p[5] * mvy + p[9] * mvz + p[13] * mvw;
  cw = p[3] * mvx + p[7] * mvy + p[11] * mvz + p[15] * mvw;
}

// NDC -> pantalla, con la Y hacia abajo (como el draw list de ImGui).
static void NdcToScreen(const Camera& cam, float ndcx, float ndcy, float& sx, float& sy) {
  sx = (ndcx * 0.5f + 0.5f) * (float)cam.w;
  sy = (1.0f - (ndcy * 0.5f + 0.5f)) * (float)cam.h;
}
bool ReadCamera(Camera& cam) {
  cam = Camera();
  cam.fov = 70.0f;
  cam.aspect = 16.0f / 9.0f;
  // 1) Camara REAL del frame: ojo INTERPOLADO con partialTicks + getEyeHeight y
  //    FOV del propio metodo del juego (getFovModifier -> zoom de OptiFine/Lunar,
  //    esprint, arco, camara suave).
  JNI::ViewCamera vc;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (JNI::GetViewCamera(vc)) {
    px = vc.x;
    py = vc.y;
    pz = vc.z;
    yaw = vc.yaw;
    pitch = vc.pitch;
    cam.fov = vc.fov;
    cam.partialTicks = vc.partialTicks;
    cam.thirdPersonView = vc.thirdPersonView;
    cam.fovFromGame = vc.fovFromGame;
  } else {
    // Respaldo historico: jugador local + 1,62 de ojos (posicion del tick).
    if (!JNI::GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
    py += 1.62;
    cam.fov = JNI::GetFov();
  }
  int w = 0, h = 0;
  if (!JNI::GetDisplaySize(w, h)) {
    // Respaldo: el viewport que ya usa el overlay (ImGui lo recibe del backend
    // al crear el contexto). Sin esto, un GetDisplaySize que no resuelve por
    // JNI (Lunar con loader aislado) dejaba sin dibujar TODOS los ESP/Chams.
    const ImGuiIO& io = ImGui::GetIO();
    w = (int)io.DisplaySize.x;
    h = (int)io.DisplaySize.y;
  }
  if (w <= 0 || h <= 0) return false;
  cam.x = px;
  cam.y = py;
  cam.z = pz;
  cam.yaw = yaw;
  cam.pitch = pitch;
  cam.w = w;
  cam.h = h;
  cam.aspect = (float)w / (float)h;
  // 2) Matrices REALES del mundo capturadas del GL: si la muestra cuadra con
  //    esta camara, la proyeccion pasa a ser EXACTA (zoom, bobbing, sacudida de
  //    dano y tercera persona incluidos, sin replicar nada).
  float proj[16] = { 0.0f };
  float model[16] = { 0.0f };
  unsigned long long ageMs = 0;
  if (Render::GetWorldMatrices(proj, model, ageMs) && ageMs < 250 &&
      MatricesMatchCamera(proj, model, px, py, pz, yaw, pitch)) {
    memcpy(cam.proj, proj, sizeof(cam.proj));
    memcpy(cam.model, model, sizeof(cam.model));
    cam.matrices = true;
    if (proj[5] > 0.0f) {
      const float f = 2.0f * atanf(1.0f / proj[5]) * 57.29577951f;
      if (f > 5.0f && f < 170.0f) {
        cam.fov = f;              // FOV con el que el juego dibujo el mundo
        cam.fovFromGame = true;
      }
    }
    if (proj[0] > 0.0f) cam.aspect = proj[5] / proj[0];
  }
  return true;
}

bool ProjectToScreen(const Camera& cam, double x, double y, double z,
                     float& sx, float& sy) {
  if (cam.w <= 0 || cam.h <= 0) return false;
  // Camino 1: matrices reales del frame (las que el juego uso para el mundo).
  if (cam.matrices) {
    float cx = 0.0f, cy = 0.0f, cw = 0.0f;
    ProjectMatrices(cam, x, y, z, cx, cy, cw);
    if (cw < 0.1f) return false;                 // detras o pegado al plano
    NdcToScreen(cam, cx / cw, cy / cw, sx, sy);
    return true;
  }
  const float yawR = cam.yaw * 3.14159265f / 180.0f;
  const float pitchR = cam.pitch * 3.14159265f / 180.0f;
  const float cp = cosf(pitchR);
  // forward (hacia donde mira)
  const float fx = -sinf(yawR) * cp;
  const float fy = -sinf(pitchR);
  const float fz = cosf(yawR) * cp;
  // right = (-fz, 0, fx) normalizado en el plano
  float rx = -fz, rz = fx;
  const float rl = sqrtf(rx * rx + rz * rz);
  if (rl < 1e-6f) return false;
  rx /= rl;
  rz /= rl;
  // up = right x forward, con right=(rx,0,rz):
  //   ux = -rz*fy, uy = rz*fx - rx*fz, uz = rx*fy
  const float ux = -rz * fy;
  const float uy = rz * fx - rx * fz;
  const float uz = rx * fy;
  const float dx = (float)(x - cam.x);
  const float dy = (float)(y - cam.y);
  const float dz = (float)(z - cam.z);
  const float cx = dx * rx + dz * rz;
  const float cy = dx * ux + dy * uy + dz * uz;
  const float cz = dx * fx + dy * fy + dz * fz;
  if (cz < 0.1f) return false; // detras o pegado al plano

  const float tanHalf = tanf((std::max)(5.0f, (std::min)(179.0f, cam.fov)) *
                             0.5f * 3.14159265f / 180.0f);
  const float aspect = (cam.aspect > 0.01f) ? cam.aspect : ((float)cam.w / (float)cam.h);
  sx = ((float)cam.w * 0.5f) * (1.0f + cx / (cz * tanHalf * aspect));
  sy = ((float)cam.h * 0.5f) * (1.0f - cy / (cz * tanHalf));
  return true;
}

// Igual que ProjectToScreen, pero NUNCA falla: si el punto esta detras del plano
// cercano se recorta sobre la misma recta que pasa por la camara hasta dejarlo a
// `kMinDepth` delante (proyeccion del punto tras el plano de recorte). Es lo que
// usa el ESP para las 8 esquinas de la caja: sin esto, con el rival pegado a ti
// media caja queda detras y la caja se deformaba/saltaba (o desaparecia).
bool ProjectToScreenClamped(const Camera& cam, double x, double y, double z,
                            float& sx, float& sy, float minDepth) {
  if (ProjectToScreen(cam, x, y, z, sx, sy)) return true;
  if (cam.w <= 0 || cam.h <= 0) return false;
  if (cam.matrices) {
    // El clipw es LINEAL sobre el rayo ojo->punto y vale 0 en el ojo, asi que
    // dividir por el clipw original ya devuelve el punto recortado contra el plano
    // cercano: misma recta, misma posicion en pantalla que el recorte real.
    float cx = 0.0f, cy = 0.0f, cw = 0.0f;
    ProjectMatrices(cam, x, y, z, cx, cy, cw);
    if (cw > -1e-4f) return false;               // degenerado
    NdcToScreen(cam, cx / cw, cy / cw, sx, sy);
    return true;
  }
  const float yawR = cam.yaw * 3.14159265f / 180.0f;
  const float pitchR = cam.pitch * 3.14159265f / 180.0f;
  const float cp = cosf(pitchR);
  const float fx = -sinf(yawR) * cp;
  const float fy = -sinf(pitchR);
  const float fz = cosf(yawR) * cp;
  float rx = -fz, rz = fx;
  const float rl = sqrtf(rx * rx + rz * rz);
  if (rl < 1e-6f) return false;
  rx /= rl;
  rz /= rl;
  const float ux = -rz * fy;
  const float uy = rz * fx - rx * fz;
  const float uz = rx * fy;
  const float dx = (float)(x - cam.x);
  const float dy = (float)(y - cam.y);
  const float dz = (float)(z - cam.z);
  const float cz = dx * fx + dy * fy + dz * fz;
  if (cz >= 0.0f) return false;          // delante pero sin proyectar: no forzar
  const float t = minDepth / cz;          // < 0: lleva el punto al otro lado del plano
  const float nx = dx * t, ny = dy * t, nz = dz * t;
  const float cx = nx * rx + nz * rz;
  const float cy = nx * ux + ny * uy + nz * uz;
  // Rango de cordura del FOV: [5, 179] y no [20, 110], porque el FOV REAL de un
  // zoom de OptiFine/Lunar baja mucho del minimo del slider y aplastarlo a 20
  // despegaba la silueta de nuevo (es justo el caso que se corrigio). El limite no
  // llega a 0 para no dividir por tan(0).
  const float tanHalf = tanf((std::max)(5.0f, (std::min)(179.0f, cam.fov)) *
                             0.5f * 3.14159265f / 180.0f);
  const float aspect = (cam.aspect > 0.01f) ? cam.aspect : ((float)cam.w / (float)cam.h);
  sx = ((float)cam.w * 0.5f) * (1.0f + cx / (minDepth * tanHalf * aspect));
  sy = ((float)cam.h * 0.5f) * (1.0f - cy / (minDepth * tanHalf));
  return true;
}

} // namespace Render::Visual

// ---------------------------------------------------------------------------
//  Subida a GPU de la mascara del icono, version OPENGL (el cliente)
// ---------------------------------------------------------------------------
// El cliente corre sobre el backend GL2 de ImGui, asi que aqui se crea la
// textura con GL. El launcher y el inyector (D3D11) definen la suya en su
// propio .cpp: cada binario sube la MISMA mascara por el camino de su backend.
namespace Render {
namespace CloudIcon {

ImTextureID Texture() {
  static ImTextureID s_tex = 0;
  if (s_tex != 0) return s_tex;
  const int side = kSide;
  const int n = side * side;
  unsigned char* alpha = new unsigned char[(size_t)n];
  DecodeAlpha(alpha, n);
  unsigned char* rgba = new unsigned char[(size_t)n * 4];
  for (int i = 0; i < n; i++) {
    rgba[i * 4 + 0] = 255;   // blanca: el color lo pone el tinte
    rgba[i * 4 + 1] = 255;
    rgba[i * 4 + 2] = 255;
    rgba[i * 4 + 3] = alpha[i];
  }
  GLuint id = 0;
  glGenTextures(1, &id);
  if (id) {
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindTexture(GL_TEXTURE_2D, 0);
    s_tex = (ImTextureID)(intptr_t)id;
  }
  delete[] rgba;
  delete[] alpha;
  return s_tex;
}

}  // namespace CloudIcon
}  // namespace Render

