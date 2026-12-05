#pragma once

#include "imgui.h"
#include <string>

struct Settings;

// ---------------------------------------------------------------------------
// CLOUD MUSIC — interfaz del reproductor 2026-04-10.
//
// Tres superficies, el mismo lenguaje de la casa:
//   - DrawModal : modal de configuracion (portada, letras, progreso, controles,
//     cola y biblioteca). Se abre desde el submenu CLOUD MUSIC del navbar, con
//     SaveOpenStateAndCloseAll() antes, como los demas modales; solo se dibuja
//     con el menu abierto (se auto-cierra cuando el menu se cierra del todo).
//   - DrawSheet : la sheet VISUAL SETTINGS, identica a la del Dynamic Island
//     (misma geometria, scrim, cabecera y widgets compartidos de SheetUI).
//   - DrawWidget: la tarjeta flotante del HUD (portada, titulo, letra,
//     progreso y controles). Se arrastra con el modo "Mover en pantalla"
//     usando el mismo raw input de MOVER HUD.
//
// La integracion con la Dynamic Island vive en DynamicIsland.cpp y consume
// IslandActive / IslandPillWidth / DrawIslandPill de aqui.
// ---------------------------------------------------------------------------
namespace Render {
namespace MusicPlayer {

// Superficies (Hooks las consulta para dibujo y bloqueo de input).
void OpenModal();
void CloseModal();
bool IsModalOpen();
void OpenSheet();
void CloseSheet();
bool IsSheetOpen();

// --- Estado combinado de la fuente activa (archivos locales o Spotify) ------
// IsLive  : hay pista activa en la fuente elegida (estado del boton del dock).
// IsPlayingNow: la fuente activa esta reproduciendo (live activity de la isla).
bool IsLive(const Settings& s);
bool IsPlayingNow(const Settings& s);
std::string CurrentTitle(const Settings& s);
std::string CurrentArtist(const Settings& s);
float CurrentProgress(const Settings& s);

// Motor + tarjeta flotante del HUD. Se llama TODOS los frames desde el hook de
// render: el sondeo de fin de pista no depende de que el widget este visible.
void DrawWidget(const Settings& s, float dt, const ImVec2& display);

// Modal de configuracion de la musica y sus controles.
void DrawModal(Settings& s, float dt, const ImVec2& display);

// Sheet lateral de ajustes visuales del reproductor.
void DrawSheet(Settings& s, float dt, const ImVec2& display);

// --- Integracion con la Dynamic Island --------------------------------------
// Portada activa (con su capa de fundido pendiente) y animacion de cambio de
// pista: los datos que consume la capsula de la isla (misma fuente que el
// widget). fadeT == 1 significa "sin fundido pendiente".
struct CoverDisplay {
  unsigned int tex = 0;
  int w = 0, h = 0;
  unsigned int oldTex = 0;
  int oldW = 0, oldH = 0;
  float fadeT = 1.0f;
};
CoverDisplay GetCoverDisplay();
float TrackAnim();   // 0..1: animacion de cambio de pista (widget/modal/isla)
// Tick compartido de animaciones (crossfade de portada, cambio de pista y
// progreso suave). Idempotente por frame: pueden llamarlo widget, modal y la
// capsula de la Dynamic Island sin acelerar las animaciones entre si.
void Tick(const Settings& s, float dt);

// true si la pista actual debe ocupar la pildora (interruptor de ajustes).
bool IslandActive(const Settings& s);
// Ancho del bloque musica (portada + nombre + ondas) para la pildora.
float IslandPillWidth(const Settings& s, ImFont* fontBold, float scaleMul);
// Contenido de la pildora compacta: PORTADA del album (o nota si no hay arte)
// en lugar del icono, SOLO el nombre de la cancion como texto, las ondas a la
// derecha y el hairline de progreso al pie. `intro` 0..1 anima la entrada y
// salida de la actividad de musica. Devuelve la X donde continua el layout.
float DrawIslandPill(ImDrawList* draw, const Settings& s, float curX, const ImVec2& p0,
                     float renderW, float renderH, float midY, float scaleMul,
                     float effAlpha, ImFont* fontBold, float intro);

} // namespace MusicPlayer
} // namespace Render
