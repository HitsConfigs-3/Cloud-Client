#pragma once
#include "imgui.h"
#include <string>

struct Settings;

namespace Render {

void DrawMenu(Settings& s);
void DrawMenuBackdrop(Settings& s);

// Cierre animado del menu: DrawMenu se sigue invocando unos frames despues de
// que menuOpen pase a false para que todas las superficies (telon, ventanas,
// dock, announce) se fundan en conjunto. El render hook consulta esto.
bool MenuFadeActive();

// Manejador de la tecla ESC en el menu: cierra modales/capturas y restaura
// el estado previo antes de cerrar el menu completo.
bool HandleMenuEscape();

// true mientras el modal de Keybinds espera una tecla ("Press key..."). El
// bucle de modulos lo consulta para no alternar un modulo con la tecla que se
// esta asignando, y el render lo publica en Client::uiKeyCapture.
bool IsCapturingKeybind();

// Fuentes de la UI
void SetTitleFont(ImFont* f);
ImFont* TitleFont();

void SetLogoFont(ImFont* f);
ImFont* LogoFont();

void SetItalicFont(ImFont* f);
ImFont* ItalicFont();

void SetBodyFont(ImFont* f);
ImFont* BodyFont();

void SetBoldFont(ImFont* f);
ImFont* BoldFont();

void SetSmallFont(ImFont* f);
ImFont* SmallFont();

void SetMonoFont(ImFont* f);
ImFont* MonoFont();

void SetMonoBoldFont(ImFont* f);
ImFont* MonoBoldFont();

void SetHeadFont(ImFont* f);
ImFont* HeadFont();

// Fuente de iconos Font Awesome Solid (IconFontCppHeaders): glifos reales
// para el navbar, nada dibujado a mano.
void SetIconFont(ImFont* f);
ImFont* IconFont();

// Rectangulo del menu del frame anterior
void SetMenuRect(const ImVec2& pos, const ImVec2& size);
ImVec2 MenuRectPos();
ImVec2 MenuRectSize();

// Textura de captura del juego para blur
void* BackdropTexId();
ImVec2 BackdropPos();
ImVec2 BackdropSize();

// Grano de ruido tileable para dithering del vidrio
void* NoiseTexId();

} // namespace Render
