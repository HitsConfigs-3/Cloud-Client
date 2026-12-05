#pragma once

struct Settings;

// ---------------------------------------------------------------------------
//  ESTADISTICAS VIVAS DEL CLIENTE
// ---------------------------------------------------------------------------
// Alimenta la barra superior del menu (nombre, FPS, ping, BPS y version) y el
// resto de superficies que necesiten estos datos.
//
// Fuentes (nunca se inventa un valor):
//   - FPS : ImGui::GetIO().Framerate. El render hook corre una vez por frame
//           del juego, asi que es el FPS real, no una estimacion.
//   - BPS : delta de la posicion horizontal del jugador (JNI) por ventanas de
//           1 s. Bloques por segundo reales de movimiento.
//   - Ping: JNI best-effort (ver JNI_Bridge::GetPingMs). -1 = el mapping de la
//           version no lo expone; la interfaz lo pinta como "-".
//   - Nombre: linea de comandos del proceso ("--username ..."), luego JNI y por
//           ultimo lo que haya en la config.
// ---------------------------------------------------------------------------
namespace Stats {

// Version del cliente. Fuente UNICA: la barra superior, el watermark del HUD,
// el encabezado de Ajustes y el pie del Config Manager.
inline constexpr const char* kVersion = "1.0.0";

// Llamar UNA vez por frame desde el render hook, despues de ImGui::NewFrame().
void Update(const Settings& settings);

float Fps();             // fotogramas por segundo (0 = todavia sin medida)
float Bps();             // bloques por segundo horizontales
int Ping();              // ping en ms; -1 = desconocido
const char* Username();  // nombre del jugador; "-" si no se pudo leer

} // namespace Stats
