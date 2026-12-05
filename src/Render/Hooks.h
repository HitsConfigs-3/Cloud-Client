#include "Util/I18n.h"
#pragma once
#include <windows.h>
// Hook de wglSwapBuffers para dibujar ImGui sobre Minecraft (OpenGL 1.8.9).
namespace Render {
bool InstallHooks();
void RemoveHooks();
bool IsMenuWanted();
// Ventana real del juego (la que enganchamos con SwapBuffers/WndProc). Es el
// criterio fiable de T("el juego esta en primer plano"): el titulo puede ser
// cualquier launcher y el nombre de clase no siempre es LWJGL.
HWND GameWindow();
bool IsGameForeground();
// Matrices REALES del mundo del frame (GL_PROJECTION_MATRIX y
// GL_MODELVIEW_MATRIX), capturadas cuando el juego cambia a la proyeccion 2D del
// HUD: en ese instante lo que sigue cargado en GL es la proyeccion/modelview del
// MUNDO. Son la via EXACTA de proyectar 3D->2D porque traen cosas que no se
// pueden reconstruir desde Java: el ZOOM de OptiFine/Lunar (que no toca
// `fovSetting`), el bobbing de la vista, la sacudida de dano y la tercera
// persona. `Visual::Camera` las usa cuando cuadran con la camara del frame y cae
// a su matematica propia cuando no (captura ausente o de otro pase).
// `ageMs` = antiguedad de la muestra; false si todavia no hay ninguna.
bool GetWorldMatrices(float proj[16], float model[16], unsigned long long& ageMs);
} // namespace Render
