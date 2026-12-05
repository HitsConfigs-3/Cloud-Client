#include "Util/Stats.h"

#include "JNI_Bridge.h"
#include "Util/Config.h"
#include "Util/Diag.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <string>

#include "imgui.h"

namespace Stats {
namespace {

float s_fps = 0.0f;
float s_bps = 0.0f;
int s_ping = -1;

// ---------------------------------------------------------------------------
// Nombre del jugador
// ---------------------------------------------------------------------------
// Los launchers (el oficial, Lunar, Badlion...) arrancan el juego con
// "--username <nombre>": es la fuente mas fiable porque no depende ni de la
// version ni de la ofuscacion del jar. Despues se intenta por JNI y, como
// ultimo recurso, lo que haya en la config.
std::string s_name;
bool s_triedCmdLine = false;
double s_jniNameTimer = 0.0;

std::string CmdLineUsername() {
  const char* cmd = GetCommandLineA();
  if (!cmd) return {};
  const char* p = cmd;
  while ((p = strstr(p, "--username")) != nullptr) {
    p += 10;
    while (*p == '=' || *p == ' ' || *p == '\t') ++p;
    std::string name;
    if (*p == '"') {
      ++p;
      while (*p && *p != '"') name += *p++;
    } else {
      while (*p && *p != ' ' && *p != '\t' && *p != '"') name += *p++;
    }
    if (!name.empty() && name.size() <= 32) return name;
  }
  return {};
}

void UpdateName(const Settings& s, float dt) {
  if (!s_name.empty()) return;

  if (!s_triedCmdLine) {
    s_triedCmdLine = true;
    s_name = CmdLineUsername();
    if (!s_name.empty()) return;
  }

  // JNI: puede fallar al principio (el jugador no existe hasta entrar al
  // mundo), asi que se reintenta cada 2 s hasta que devuelva algo.
  if (JNI::IsMinecraftFound()) {
    s_jniNameTimer += dt;
    if (s_jniNameTimer >= 2.0) {
      s_jniNameTimer = 0.0;
      s_name = JNI::GetLocalPlayerName();
      if (!s_name.empty()) return;
    }
  }

  if (!s.username.empty()) s_name = s.username;   // lo escrito en la config
}

// ---------------------------------------------------------------------------
// BPS (bloques por segundo horizontales)
// ---------------------------------------------------------------------------
// Ventana de 1 s sobre la posicion del jugador: es la medida natural de la
// velocidad y no se dispara con el micro-jitter de la camara.
double s_bpsAccum = 0.0;
double s_bpsWindow = 0.0;
double s_lastX = 0.0, s_lastZ = 0.0;
bool s_haveLastPos = false;

void UpdateBps(float dt) {
  double x = 0.0, y = 0.0, z = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!JNI::GetLocalPlayer(x, y, z, yaw, pitch)) {
    s_haveLastPos = false;
    s_bpsAccum = 0.0;
    s_bpsWindow = 0.0;
    s_bps += (0.0f - s_bps) * (std::min)(1.0f, dt * 4.0f);
    return;
  }
  if (s_haveLastPos) {
    const double dx = x - s_lastX, dz = z - s_lastZ;
    const double dist = sqrt(dx * dx + dz * dz);
    // Un salto enorme es un teletransporte o un cambio de dimension: no cuenta
    // como velocidad.
    if (dist < 10.0) s_bpsAccum += dist;
  }
  s_lastX = x;
  s_lastZ = z;
  s_haveLastPos = true;

  s_bpsWindow += dt;
  if (s_bpsWindow >= 1.0) {
    const float measured = (float)(s_bpsAccum / s_bpsWindow);
    s_bps += (measured - s_bps) * 0.5f;
    s_bpsAccum = 0.0;
    s_bpsWindow = 0.0;
  }
}

// ---------------------------------------------------------------------------
// Ping
// ---------------------------------------------------------------------------
double s_pingTimer = 0.0;

void UpdatePing(float dt) {
  s_pingTimer += dt;
  // Mientras no resuelva se reintenta mas espaciado (es una cadena de
  // reflexion: no tiene sentido intentarlo 60 veces por segundo).
  const double interval = (s_ping < 0) ? 5.0 : 1.0;
  if (s_pingTimer < interval) return;
  s_pingTimer = 0.0;
  if (!JNI::IsMinecraftFound()) return;
  const int ms = JNI::GetPingMs();
  s_ping = (ms >= 0 && ms <= 2000) ? ms : -1;
}

} // namespace

void Update(const Settings& s) {
  const ImGuiIO& io = ImGui::GetIO();
  float dt = io.DeltaTime;
  if (!(dt > 0.0f) || dt > 1.0f) dt = 0.016f;

  // FPS: io.Framerate ya viene suavizado por ImGui (media movil de 60 frames).
  if (io.Framerate >= 1.0f && io.Framerate < 2000.0f) s_fps = io.Framerate;

  UpdateBps(dt);
  UpdatePing(dt);
  UpdateName(s, dt);

  // Diagnostico de campo (%TEMP%\cloudclient_diag.log): una linea por segundo con lo
  // que no se puede medir a ciegas (ver Util/Diag.h).
  Diag::Tick();
}

float Fps() { return s_fps; }
float Bps() { return s_bps; }
int Ping() { return s_ping; }
const char* Username() { return s_name.empty() ? "-" : s_name.c_str(); }

} // namespace Stats
