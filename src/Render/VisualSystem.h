#pragma once

#include "imgui.h"

struct Settings;

namespace Render::Visual {

struct Theme {
  ImVec4 accent;
  // Color de ACCION: la barra del navbar y todo lo que la usa (botones de los
  // modales, switches activos, pastillas de pagina, chips, lineas de acento,
  // dots de estado). Es configurable desde Theme Studio > Acento.
  ImVec4 nav;
  ImVec4 text;
  ImVec4 textMuted;
  ImVec4 surface;
  ImVec4 surfaceAlt;
  ImVec4 border;
  float opacity;
  float blur;
  float saturation;
  float glow;
  float shadow;
  float rounding;
  bool motion;

  // --- Tema con DEGRADADO (Theme Studio > Degradado) --------------------------
  // El acento y/o el color de accion pueden pintarse como una RAMPA de dos
  // colores con angulo en vez de un color plano. `gradNav` y `gradAccent`
  // deciden donde se aplica (accion, acento o ambos); todas las barras de
  // accion del cliente (navbar, encabezados de listas y modales, botones,
  // notificaciones) y el arraylist respetan el degradado.
  bool gradNav = false;
  bool gradAccent = false;
  ImVec4 accentB;
  ImVec4 navB;
  float gradAngle = 0.0f;   // grados: 0 = izquierda->derecha, 90 = arriba->abajo
  // --- CHROMA (degradado en movimiento) ------------------------------------
  // Con chroma, la posicion `u` de la rampa avanza con el tiempo: todos los
  // degradados del cliente fluyen juntos. Congelado con reduceMotion.
  bool chroma = false;
  float chromaSpeed = 0.6f; // 0.1 - 2.0: ciclos por segundo (x uiAnimSpeed)
};

// Familia derivada del color de accion. Las cinco variantes se calculan en HSV
// a partir del color elegido, asi que CUALQUIER matiz conserva el lenguaje de la
// interfaz: hover luminoso, velo de hover, estado pulsado profundo, filo claro
// y tinta oscura para el icono que vive sobre el relleno.
struct NavPalette {
  ImVec4 base;
  ImVec4 hover;   // halo del hover
  ImVec4 veil;    // velo translucido del hover
  ImVec4 deep;    // pulsado / shade
  ImVec4 edge;    // filo brillante del hover
  ImVec4 ink;     // tinta del icono sobre el relleno
  ImVec4 inkDeep;  // tinta del icono en hover cuando el relleno es CLARO
  // Relleno CLARO (luminancia alta): el icono/texto blanco que el diseno pone
  // encima no leeria, asi que los glifos del navbar usan la tinta oscura. Es el
  // caso del CELESTE de marca por defecto (#87dbfb); con un color saturado
  // oscuro (el rojo historico) se queda en false y no cambia nada.
  bool lightFill;
};

NavPalette NavPaletteOf(const ImVec4& base);

Theme FromSettings(const Settings& settings);
ImU32 Color(const ImVec4& color, float alpha = 1.0f);
ImU32 Accent(const Theme& theme, float alpha = 1.0f);
// Color de accion del tema (navbar y todo lo que lo usa).
ImU32 Nav(const Theme& theme, float alpha = 1.0f);
// --- Rampas del tema con degradado -------------------------------------------
// `u` es la posicion 0..1 a lo largo de la rampa (el llamante decide que eje).
// Con el degradado apagado devuelven el color plano (misma API para todo).
// Con chroma, `u` avanza con el tiempo: la rampa fluye.
float ChromaU(const Theme& theme, float u);
ImU32 AccentAt(const Theme& theme, float u, float alpha = 1.0f);
ImU32 NavAt(const Theme& theme, float u, float alpha = 1.0f);
// Relleno de un rect con la RAMPA de dos colores, respetando las esquinas
// redondeadas: 5 bandas rectas con color por esquina + un abanico por esquina
// sobre el arco real con filo anti-aliased de 1px (nada de escaleras de 2px).
void FillGradient(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
                  ImU32 c0, ImU32 c1, float angleDeg, float alpha = 1.0f);
// Igual, pero con el VELO INFERIOR de las barras de accion: el color se oscurece
// en RGB hasta `shade` (0..1) en el borde inferior, aplicado POR VERTICE, asi que
// el velo respeta la silueta redondeada y el angulo (con c0 == c1 vale para un
// relleno plano con velo). Evita el cuadrado oscuro que dejaba pintar el velo
// aparte con AddRectFilledMultiColor sin redondeo.
void FillGradientShade(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
                       ImU32 c0, ImU32 c1, float angleDeg, float shade, float alpha = 1.0f);
// Interpola dos colores U32 en RGB y multiplica el alfa resultante.
ImU32 LerpRgb(ImU32 a, ImU32 b, float t, float alpha = 1.0f);
void DrawGlass(ImDrawList* draw, const ImVec2& min, const ImVec2& max, const Theme& theme,
               float rounding = -1.0f, bool alternate = false, bool highlight = false);
void DrawGlow(ImDrawList* draw, const ImVec2& min, const ImVec2& max, const Theme& theme,
              float rounding = -1.0f, float strength = 1.0f);
// Halo exterior multicapa (3 pasadas con alpha decreciente): el "bloom" de
// ghost client alrededor de ventanas, dock, botones activos, etc.
void OuterGlow(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
               ImU32 color, float strength = 1.0f, float expand = 6.0f);
// --- Geometria de esquinas redondeadas ---------------------------------------
// ImGui solo sabe recortar con rectangulos (PushClipRect no tiene redondeo), asi
// que cualquier relleno o linea que se recorte contra el rect del panel deja
// "esquinas cuadradas" asomando por fuera del contorno redondeado.
// Distancia horizontal a la que arranca la silueta redondeada a una distancia
// `dy` del borde (dy=0 justo en el borde, dy>=rounding ya en la zona recta).
float CornerArcInset(float rounding, float dy);
// Inset seguro para los biseles horizontales (trazos dibujados a 0.5px del
// borde): arranca dentro del arco para que el filo no sobresalga de la esquina.
float BevelCut(float rounding);
// Degradado vertical (Fresnel sheen) que RESPETA la silueta redondeada: se
// traza fila a fila recortando segun el arco de las esquinas. Con un clip
// rectangular, el degradado cenital asomaba como esquinas rectangulares de luz
// sobre paneles, dropdowns y modales redondeados.
void VerticalSheen(ImDrawList* draw, const ImVec2& min, const ImVec2& max, float rounding,
                   float bandHeight, ImU32 topColor, ImU32 bottomColor);

// Multiplica el canal alfa de un color U32 (para gradientes de intensidad).
ImU32 ScaleAlpha(ImU32 color, float factor);
// Rota el matiz de un color con el tiempo (modo arcoíris). speed = ciclos/seg.
ImVec4 RainbowShift(const ImVec4& color, float speed = 0.055f, float phase = 0.0f);
float EaseOut(const Theme& theme, float value);

// ---------------------------------------------------------------------------
// MODO CLARO / OSCURO (2026-09-27)
//
// El cliente nace en OSCURO (`Settings::themeDarkMode = true`) y el modo se
// publica UNA vez por frame en FromSettings. Aqui vive el UNICO traductor entre
// los dos temas: la interfaz entera (Menu + HUD + indicadores) esta pintada con
// literales del tema oscuro, y `Mode()` los convierte a su equivalente claro.
// Con eso el modo claro no duplica ni un solo punto de dibujo: cada literal del
// diseno tiene su pareja clara en la tabla de VisualSystem.cpp, y lo que no
// este en la tabla cae a una regla general (los neutros se invierten de
// luminancia, los colores saturados conservan el MATIZ y se oscurecen solo si
// no leerian sobre un fondo claro).
//
// `FromSettings` es quien publica el modo, asi que cualquier color creado
// DURANTE el frame ya lo ve resuelto (los que se crearon al cargar el DLL, como
// las constantes `static const ImU32` de Menu.cpp, se congelarian: por eso esas
// familias son macros de C32, no constantes).
// ---------------------------------------------------------------------------
bool LightMode();
bool BlackMode();
// Traduce un color literal del tema OSCURO al tema claro (identidad en oscuro).
ImU32 Mode(ImU32 darkColor);
// Elige entre dos colores explicitos del diseno segun el modo. Para los pocos
// sitios donde el par claro NO es una simple traduccion: contornos de accion y
// muestras del Theme Studio. Los DOS argumentos son colores YA resueltos
// (IM_COL32, no C32): el que no toca se descarta, pero si se pasara por C32 se
// traduciria antes de elegir y llegaria alterado.
//
// OJO: los TELONES y el BLUR no van por aqui ni por C32. Son una captura del
// juego: se pintan con IM_COL32 directo para que en los DOS modos se vean como
// en el diseno (en claro no se lavan de blanco).
ImU32 Pick(ImU32 darkColor, ImU32 lightColor);
// Sin traduccion: para lo que tiene que quedar igual en los dos modos (tintes
// de capturas de pantalla del juego, colores ya resueltos).
ImU32 Raw(ImU32 color);
// Contorno de un texto "sticker" (relleno + outline): en oscuro es el color del
// diseno (negro). En claro se elige SIEMPRE el CONTRARIO del relleno que va a
// llevar el texto -- relleno claro (blanco sobre una barra de accion) -> contorno
// oscuro; relleno oscuro (tinta de papel) -> contorno claro -- porque el contorno
// existe para que el texto lea sobre cualquier relleno, y con el mismo signo que
// el relleno se emborrona. Los dos colores que se le pasan son los literales SIN
// traducir (IM_COL32, no C32).
ImU32 OutlineFor(ImU32 fill, ImU32 darkOutline);
// Tinta de un texto o glifo que vive SOBRE el relleno de ACCION (barra del
// navbar, encabezados de listas y modales, pastillas de pagina, chips de tecla
// y botones con ese relleno). En oscuro devuelve el color del diseno tal cual
// (blanco). En claro mira la CLARIDAD DEL RELLENO ELEGIDO: si es claro -- el
// celeste de marca por defecto -- el blanco no leeria y devuelve la tinta
// oscura; si el usuario eligio un color de accion OSCURO (el rojo historico, un
// custom casi negro) se queda en BLANCO, que es lo que sigue leyendo encima.
// El color que se le pasa es el literal SIN traducir (IM_COL32, no C32).
ImU32 OnNav(ImU32 darkInk);

// --- Lenguaje visual compartido (Menu + HUD) --------------------------------
// Glifo de una fuente de iconos (Font Awesome) dibujado como quad con GIRO
// real: las 4 esquinas de su caja de tinta se rotan alrededor del centro.
// Angulo POSITIVO = grados hacia la DERECHA (horario en pantalla), sin
// cizallado: el glifo nace girado y se endereza al pasar el puntero. El giro es
// el lenguaje del diseno nuevo (navbar, encabezados de listas y modales), y las
// notificaciones del HUD lo comparten desde aqui en vez de duplicarlo.
// `font` es la fuente de iconos horneada a 30px (Render::IconFont()).
void DrawIconGlyph(ImDrawList* draw, ImFont* font, ImWchar codepoint, const ImVec2& center,
                   float px, ImU32 color, float rotDeg);

// --- Icono de la MARCA: las NUBES de Cloud Client ---------------------------
// Reemplaza a la estrella de Font Awesome que llevaban el watermark del HUD y la
// secuencia de arranque del launcher. Es el icono `clouds` (weight Outline) de
// reicon, rasterizado como mascara de alfa en Render/CloudIconData.h y pintado
// como textura con el tinte y el brillo que pida cada pantalla.
//
// Misma API que DrawIconGlyph: `size` es el LADO del icono y `rotDeg` POSITIVO
// gira hacia la DERECHA (horario en pantalla), de modo que sustituye al glifo en
// cualquier sitio sin tocar el layout ni el recorte. `glow` (opcional) pinta el
// BRILLO: una aureola del color que se le pase por debajo del icono.
void DrawCloudIcon(ImDrawList* draw, const ImVec2& center, float size, ImU32 color,
                   float rotDeg, ImU32 glow = 0);

// Barra de ACCION del diseno nuevo: la del navbar y los encabezados de los
// modales. Base con el color de accion del tema, sombra proyectada, degradado
// inferior, borde negro, y en hover vela + halo + filo brillante. Todas las
// variantes salen de NavPaletteOf(), asi que respeta el color elegido en
// Theme Studio. `hover` 0..1 (intensidad del estado) y `alpha` funde el bloque.
void DrawActionBar(ImDrawList* draw, const ImVec2& b0, const ImVec2& b1, const Theme& theme,
                   float hover = 0.0f, float alpha = 1.0f, float rounding = 7.0f);

// --- Proyeccion 3D -> 2D para overlays (wireframes de Hitboxes, etc.) -------
// Dos caminos, en este orden:
//  1) MATRICES REALES del frame (Render::GetWorldMatrices): la proyeccion y la
//     modelview que el juego acaba de usar para el mundo. Son EXACTAS: traen el
//     zoom de OptiFine/Lunar, el bobbing de la vista, la sacudida de dano y la
//     tercera persona, cosas que no se pueden reconstruir desde Java. Solo se
//     usan si la muestra cuadra con la camara del frame (`matrices`).
//  2) Matematica propia con la camara leida por JNI (posicion INTERPOLADA del
//     frame + yaw/pitch + FOV REAL del juego + tamano Display por LWJGL): no
//     depende del estado GL del frame, que al hacer swap ya es el GUI 2D.
//     `ReadCamera` cachea un frame (una lectura por dibujo).
struct Camera {
  double x, y, z;     // ojo (posicion del frame, interpolada)
  float yaw, pitch;   // grados MC
  float fov;          // vertical, grados (REAL: getFovModifier, no el slider)
  int w, h;           // viewport px
  float aspect;       // aspecto real del frame (de la proyeccion capturada)
  float partialTicks; // Timer.renderPartialTicks del frame
  int thirdPersonView;// 0/1/2
  bool fovFromGame;   // el FOV no es el slider (zoom/esprint/arco/camara suave)
  // Matrices REALES del mundo (Render::GetWorldMatrices) cuando `matrices`:
  // proyeccion y modelview tal cual las usa el juego. false = camino 2.
  bool matrices;
  float proj[16];
  float model[16];
};
bool ReadCamera(Camera& cam);
bool ProjectToScreen(const Camera& cam, double x, double y, double z,
                     float& sx, float& sy);
// Igual, pero recorta contra el plano cercano en vez de fallar: para las 8
// esquinas de una caja (ESP) cuando parte de ella queda detras de la camara.
bool ProjectToScreenClamped(const Camera& cam, double x, double y, double z,
                            float& sx, float& sy, float minDepth = 0.12f);

} // namespace Render::Visual
