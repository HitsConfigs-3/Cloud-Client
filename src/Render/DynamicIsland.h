#pragma once

#include "imgui.h"
#include "Render/HUD.h"
#include <string>

struct Settings;

namespace Render {
namespace DynamicIsland {

struct ActiveToastInfo {
  std::string title;
  std::string message;
  float duration;
  float elapsed;
  float anim;
  HUD::ToastKind kind;
};

// Renderiza la Dynamic Island en la parte superior central de la pantalla.
// Si activeToast != nullptr y s.dynamicIslandShowNotifications es true, muestra la notificacion expandida;
// de lo contrario, si s.dynamicIslandAlwaysOn es true, muestra la pildora compacta con texto, hora y ping.
void Draw(const Settings& s, float dt, const ImVec2& display,
          const ActiveToastInfo* activeToast = nullptr,
          const ActiveToastInfo* secondaryToast = nullptr,
          size_t queueCount = 0);

// Dibuja la Sheet lateral izquierda de configuración de la Dynamic Island.
void DrawSheet(Settings& s, float dt, const ImVec2& display);

void OpenSheet();
void CloseSheet();
bool IsSheetOpen();

// Alias de conveniencia y compatibilidad
inline void OpenConfig() { OpenSheet(); }
inline void CloseConfig() { CloseSheet(); }
inline bool IsConfigOpen() { return IsSheetOpen(); }

// Fallback de icono campana/notificacion si la fuente FontAwesome no estuviera disponible.
void DrawIconBell(ImDrawList* draw, ImVec2 center, float size, ImU32 color);

// Icono vectorial representativo de Dynamic Island (píldora con cámara / sensor)
void DrawIconDynamicIsland(ImDrawList* draw, ImVec2 center, float size, ImU32 color);

} // namespace DynamicIsland
} // namespace Render
