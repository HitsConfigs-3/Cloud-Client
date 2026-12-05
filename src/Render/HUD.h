#pragma once
#include <string>

struct Settings;

namespace Render {
namespace HUD {

// Tipo de notificacion: determina el color del disco y el glifo de la tarjeta.
// Info  -> acento del tema, Enabled -> verde, Disabled -> rojo,
// Warning -> ambar, Error -> rojo con aspa, Success -> verde con check.
enum class ToastKind { Info, Enabled, Disabled, Warning, Error, Success };

void Draw(const Settings& s);
// Modulos VISUAL con dibujo de HUD (spec JAR module.visual): CoordsHUD,
// Watermark y (lote 4) los ESP. Se llama desde el hook de overlay, despues de
// Draw(), con el draw list de fondo ya listo.
void DrawVisualModules(const Settings& s);
struct ToastData {
  std::string title;
  std::string message;
  float duration = 0.0f;
  float elapsed = 0.0f;
  float anim = 0.0f;
  float progress = 0.0f; // 0..1 fracción de tiempo restante (elapsed / duration)
  ToastKind kind = ToastKind::Info;
};

bool GetActiveToast(ToastData& outData);
void Notify(const std::string& title, const std::string& message, float duration = 2.5f,
            ToastKind kind = ToastKind::Info);

} // namespace HUD
} // namespace Render
