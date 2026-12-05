#include "Modules/Modules.h"
#include "Util/Config.h"
#include "JNI_Bridge.h"
#include <windows.h>
#include <cmath>
#include <algorithm>

namespace Modules::Visual {

// ---------------------------------------------------------------------------
// Lote 1 de modulos VISUAL del JAR (net.enterprise.client.module.visual)
//
//  - CustomFOV: guarda el FOV original al activarse, escribe
//    gameSettings.fovSetting con "FOV" y, si "Dynamic sprint FOV" esta activo y
//    el jugador esprinta, suma "Sprint boost". Al apagarse restaura el original.
//    Cede el control a Zoom cuando Zoom esta activo (mutuo en el JAR).
//  - Zoom: al activarse guarda el original y baja a "Start FOV"; la rueda del
//    raton ajusta el FOV en pasos de "Scroll step" entre "Min FOV" y el FOV
//    original (clamp del JAR: max(minFov, min(originalFov, currentFov))) y la
//    rueda se consume (el juego no cambia de hotbar). Al apagarse restaura.
//  - NoBob: cameraYaw y prevCameraYaw del jugador a 0 cada tick.
// ---------------------------------------------------------------------------

// --- CustomFOV (spec JAR visual.CustomFOV) ---------------------------------
namespace CustomFov {
static bool s_active = false;
static float s_originalFov = 70.0f;
static ULONGLONG s_nextStep = 0;

void Update(const Settings& s) {
  if (!s.visualFovEnabled) {
    if (s_active) {
      JNI::SetFov(s_originalFov);   // onDisable del JAR
      s_active = false;
    }
    return;
  }
  if (s.menuOpen || JNI::IsInGui()) return;
  if (!s_active) {
    float cur = 70.0f;
    if (JNI::GetFov(cur)) s_originalFov = cur;
    s_active = true;
  }
  if (s.visualZoomEnabled) return;  // Zoom manda (el JAR hace lo mismo)
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;     // un paso por tick de juego
  s_nextStep = now + 50;
  float fov = s.visualFov;
  if (s.visualFovDynamic && JNI::IsSprinting()) fov += s.visualFovSprintBoost;
  JNI::SetFov(fov);
}
} // namespace CustomFov

// --- Zoom (spec JAR visual.Zoom) -------------------------------------------
namespace Zoom {
static bool s_active = false;
static float s_originalFov = 70.0f;
static float s_currentFov = 60.0f;
static ULONGLONG s_nextStep = 0;

void Update(const Settings& s) {
  if (!s.visualZoomEnabled) {
    if (s_active) {
      JNI::SetFov(s_originalFov);   // onDisable del JAR
      s_active = false;
    }
    return;
  }
  if (s.menuOpen || JNI::IsInGui()) return;
  if (!s_active) {
    float cur = 70.0f;
    if (JNI::GetFov(cur)) s_originalFov = cur;
    s_currentFov = s.visualZoomStartFov;   // onEnable: currentFov = startFov
    s_active = true;
  }
  if (s.visualFovEnabled) return;  // CustomFOV manda
  // La rueda se lee y se CONSUME en cada paso del bucle: si el juego la leyera
  // primero cambiaria de slot del hotbar (el JAR cancela el evento de raton).
  int wheel = 0;
  if (JNI::ConsumeMouseWheel(wheel) && wheel != 0) {
    const float dir = (wheel > 0) ? 1.0f : -1.0f;   // signum(dwheel)
    s_currentFov -= dir * s.visualZoomStep;
    const float hi = s_originalFov;
    const float lo = s.visualZoomMinFov;
    s_currentFov = (std::max)(lo, (std::min)(hi, s_currentFov));
  }
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;     // el FOV se reafirma una vez por tick
  s_nextStep = now + 50;
  JNI::SetFov(s_currentFov);
}
} // namespace Zoom

// --- NoBob (spec JAR visual.NoBob) -----------------------------------------
namespace NoBob {
static ULONGLONG s_nextStep = 0;

void Update(const Settings& s) {
  if (!s.visualNoBobEnabled) return;
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;
  s_nextStep = now + 50;
  JNI::ZeroCameraBob();
}
} // namespace NoBob

// --- FullBright (reescritura del id 'fullbright', spec JAR visual.FullBright) --
// Modo Gamma: escribe gameSettings.gammaSetting con "Level" (1..50) y restaura
// la gamma original al apagar. Modo Potion: aplica vision nocturna (id 16,
// 999999 ticks, amplificador 0) con las particulas segun "Potion Visible" y la
// quita al apagar.
namespace FullBright {
static bool s_active = false;
static float s_originalGamma = 0.0f;
static int s_lastMode = -1;

void Update(const Settings& s) {
  if (!s.fullbrightEnabled) {
    if (s_active) {
      if (s_lastMode == 1) JNI::RemoveNightVision();
      else JNI::SetGamma(s_originalGamma);
      s_lastMode = -1;
      s_active = false;
    }
    return;
  }
  if (!s_active) {
    float g = 0.0f;
    if (JNI::GetGamma(g)) s_originalGamma = g;
    s_active = true;
  }
  if (s_lastMode != s.visualBrightMode) {
    if (s_lastMode == 1) JNI::RemoveNightVision();
    else if (s_lastMode == 0) JNI::SetGamma(s_originalGamma);
    s_lastMode = s.visualBrightMode;
  }
  if (s.visualBrightMode == 1) JNI::AddNightVision(s.visualBrightPotionVisible);
  else JNI::SetGamma(s.visualBrightLevel);
}
} // namespace FullBright

// --- HurtCam (spec JAR visual.HurtCam) --------------------------------------
// player.hurtTime = 0 (quita el flash rojo y la sacudida de camara) y, con
// "No Death Cam", player.deathTime = 0 mientras sea > 0.
// OJO: es exactamente lo que hace el JAR; al dejar hurtTime a 0 los modulos que
// leen el daño local (Velocity "solo al dañado", JumpReset sin Max Power, etc.)
// dejan de verlo. Documentado.
namespace HurtCam {
static ULONGLONG s_nextStep = 0;

void Update(const Settings& s) {
  if (!s.visualHurtCamEnabled) return;
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;
  s_nextStep = now + 50;
  JNI::ZeroHurtTimes(s.visualHurtCamNoDeathCam);
}
} // namespace HurtCam

// --- Ambience (spec JAR visual.Ambience) ------------------------------------
// Hora del mundo (setWorldTime) y clima del WorldInfo (Rain/Thunder y sus
// temporizadores, como el JAR). El color de niebla del JAR necesita un hook de
// niebla propio: pendiente documentado en docs/jar/visual-port-plan.md.
namespace Ambience {
static ULONGLONG s_nextStep = 0;

void Update(const Settings& s) {
  if (!s.visualAmbienceEnabled) return;
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;
  s_nextStep = now + 50;   // un paso por tick de juego
  JNI::SetWorldTime((long long)s.visualAmbienceTime);
  const bool rain = (s.visualAmbienceWeather == 1 || s.visualAmbienceWeather == 2);
  const bool thunder = (s.visualAmbienceWeather == 2);
  JNI::SetWeather(rain, thunder);
}
} // namespace Ambience

// --- KillEffect (spec JAR visual.KillEffect) --------------------------------
// onPlayerTick del JAR (fase END, 1/tick): guarda el EntityLivingBase bajo la
// mira (`mc.objectMouseOver.entityHit`) y, cuando ese objetivo muere
// (`isDead()` / `getHealth() <= 0`) o desaparece de `loadedEntityList`, lanza
// `triggerEffect(...)` en su ultima posicion. Aqui el objetivo se identifica por
// entityId (no retenemos objetos JNI) y se cachea su ultima posicion, que es lo
// que el JAR conserva dentro del objeto ya eliminado.
namespace KillEffect {
// ---------------------------------------------------------------------------
// CAUSA REAL de "KillEffect no funciona" (2026-09-23)
// ---------------------------------------------------------------------------
// El modulo dependia de UNA sola via: el entityId del EntityLivingBase bajo la
// mira (`mc.objectMouseOver.entityHit`). Si esa lectura no resuelve en el jar del
// servidor (o si el objetivo deja de estar bajo la mira justo al morir: el cuerpo
// cae, la mira pasa a otro lado, aparece un drop...), `s_targetId` no se
// actualizaba y el efecto NUNCA se disparaba. El JAR usa la misma via, pero el
// nuestro no tiene su `EntityLivingBase` en un objeto Java retenido: aqui se
// reconstruye por id, asi que cualquier hueco en esa cadena mata el modulo.
//
// Ahora hay DOS vias, y basta con que una detecte el kill:
//   1) La del JAR: el EntityLivingBase bajo la mira muere o desaparece.
//   2) Seguimiento por NOMBRE de los jugadores cercanos (la lista que ya alimenta
//      el PlayerESP): si un jugador al que teniamos fichado en rango de pelea
//      pasa a vida <= 0 / deathTime > 0 / desaparece de la lista, se dispara en su
//      ultima posicion. Solo cuentan los que estaban a <= 5.5 m (cuerpo a cuerpo):
//      asi el rayo no salta por muertes del otro lado del mapa.
// Los efectos son exactamente los del JAR (SpawnKillEffect): rayo + 15 llamas +
// 50 particulas de bloque de redstone con sus sonidos.
static int s_targetId = 0;
static double s_lastX = 0.0, s_lastY = 0.0, s_lastZ = 0.0;
static ULONGLONG s_nextStep = 0;

static constexpr int kTrackMax = 64;
static constexpr double kMeleeRange = 5.5;      // "cuerpo a cuerpo"
static constexpr ULONGLONG kTrackKeepMs = 5000; // se olvida a los 5 s sin verlos
struct KillTrack {
  char name[32];
  float hp;
  double x, y, z, dist;
  ULONGLONG lastSeen;
  bool used;
};
static KillTrack s_track[kTrackMax] = {};

static KillTrack* TrackFind(const char* name, bool create) {
  int freeSlot = -1;
  for (int i = 0; i < kTrackMax; ++i) {
    if (s_track[i].used) {
      if (strcmp(s_track[i].name, name) == 0) return &s_track[i];
    } else if (freeSlot < 0) {
      freeSlot = i;
    }
  }
  if (!create || freeSlot < 0) return nullptr;
  KillTrack* t = &s_track[freeSlot];
  memset(t, 0, sizeof(*t));
  snprintf(t->name, sizeof(t->name), "%s", name);
  t->used = true;
  return t;
}

// Dispara los efectos con los flags del usuario.
static void Fire(const Settings& s, double x, double y, double z) {
  JNI::SpawnKillEffect(x, y, z, s.killEffectLightning, s.killEffectBlood,
                       s.killEffectExplosion, s.killEffectSoul, s.killEffectSoulMode,
                       s.killEffectSoulSound);
}

// Via 2: seguimiento por nombre sobre la lista del PlayerESP.
static void TrackPlayers(const Settings& s) {
  using JNI::EspPlayerInfo;
  const ULONGLONG now = GetTickCount64();
  EspPlayerInfo players[64];
  for (int i = 0; i < 64; ++i) players[i].dist = -1.0;
  const int n = JNI::GetEspPlayers(players, 64, 64.0f, true) ? 1 : 1;
  int count = 0;
  while (count < 64 && players[count].dist >= 0.0) ++count;

  // 1) Los que estan: se refresca ficha y se detecta el fallecimiento.
  for (int i = 0; i < count; ++i) {
    const EspPlayerInfo& p = players[i];
    if (p.name[0] == '\0') continue;
    KillTrack* t = TrackFind(p.name, true);
    if (!t) continue;
    const bool wasAlive = (t->hp > 0.0f) && (t->lastSeen != 0);
    if (wasAlive && (p.hp <= 0.0f || p.dead) && t->dist <= kMeleeRange) {
      Fire(s, t->x, t->y, t->z);
    }
    t->hp = p.hp;
    t->x = p.x; t->y = p.y; t->z = p.z;
    t->dist = p.dist;
    t->lastSeen = now;
  }

  // 2) Los que ya no estan: si estaban cerca y vivos, el kill es nuestro.
  for (int i = 0; i < kTrackMax; ++i) {
    KillTrack& t = s_track[i];
    if (!t.used || t.lastSeen == 0) continue;
    bool present = false;
    for (int k = 0; k < count && !present; ++k) {
      if (players[k].name[0] != '\0' && strcmp(players[k].name, t.name) == 0) present = true;
    }
    if (present) continue;
    const ULONGLONG age = now - t.lastSeen;
    if (age <= 1000 && t.hp > 0.0f && t.dist <= kMeleeRange) {
      Fire(s, t.x, t.y, t.z);
    }
    if (age > kTrackKeepMs) t.used = false;
  }
  (void)n;
}

void Update(const Settings& s) {
  if (!s.killEffectEnabled) {
    s_targetId = 0;            // onDisable del JAR: lastTarget = null
    for (int i = 0; i < kTrackMax; ++i) s_track[i].used = false;
    return;
  }
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;
  s_nextStep = now + 50;       // PlayerTickEvent START: un paso por tick
  if (s.menuOpen || JNI::IsInGui()) return;

  // --- Via 1: el objetivo bajo la mira (la del JAR) -------------------------
  const int cross = JNI::GetCrosshairLivingId();
  if (cross != 0) s_targetId = cross;
  if (s_targetId != 0) {
    float hp = 0.0f;
    bool isDead = false;
    double x = 0.0, y = 0.0, z = 0.0;
    if (!JNI::GetLivingById(s_targetId, hp, isDead, x, y, z)) {
      // Ya no esta en loadedEntityList: el JAR usa la posicion que conserva el
      // objeto, nosotros la ultima que leimos.
      Fire(s, s_lastX, s_lastY, s_lastZ);
      s_targetId = 0;
    } else {
      s_lastX = x; s_lastY = y; s_lastZ = z;
      if (isDead || hp <= 0.0f) {
        Fire(s, x, y, z);
        s_targetId = 0;
      }
    }
  }

  // --- Via 2: jugadores cercanos fichados por nombre -----------------------
  TrackPlayers(s);
}
} // namespace KillEffect

// --- ItemPhysics (spec JAR visual.ItemPhysics) ------------------------------
// `onUpdate` del JAR: recorre `loadedEntityList` y para cada `EntityItem` suma a
// `hoverStart` (field_70290_d) una tasa aleatoria guardada por entidad
// ((r1*2-1) * (0.02 + r2*0.06) * spinSpeed), normalizada a [0, 2PI). Se llama una
// vez por tick y al apagarse limpia el mapa de tasas (onDisable del JAR).
namespace ItemPhysics {
static ULONGLONG s_nextStep = 0;
static bool s_wasOn = false;

void Update(const Settings& s) {
  if (!s.itemPhysicsEnabled) {
    if (s_wasOn) {
      JNI::ResetItemPhysics();
      s_wasOn = false;
    }
    return;
  }
  s_wasOn = true;
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;
  s_nextStep = now + 50;   // un paso por tick de juego
  JNI::UpdateItemPhysics(s.itemPhysicsSpinSpeed);
}
} // namespace ItemPhysics

// --- NoHurtCam (spec JAR visual.NoHurtCam) ----------------------------------
// `onUpdate` del JAR: si `hurtTime > 0` lo pone a 0 y, con "Remove flash", tambien
// `maxHurtTime` (field_70738_aO), que es lo que dibuja el flash rojo. Se diferencia
// de HurtCam: aqui solo se toca cuando estas dañado y maxHurtTime es opcional.
namespace NoHurtCamMod {
static ULONGLONG s_nextStep = 0;

void Update(const Settings& s) {
  if (!s.visualNoHurtCamEnabled) return;
  const ULONGLONG now = GetTickCount64();
  if (now < s_nextStep) return;
  s_nextStep = now + 50;   // onUpdate: un paso por tick
  JNI::ZeroHurtOnDamage(s.visualNoHurtCamRemoveFlash);
}
} // namespace NoHurtCamMod

// Dispatcher (lotes 1, 2, 4g, 4i y 4j).
void Update(const Settings& s) {
  CustomFov::Update(s);
  Zoom::Update(s);
  NoBob::Update(s);
  FullBright::Update(s);
  HurtCam::Update(s);
  Ambience::Update(s);
  KillEffect::Update(s);
  ItemPhysics::Update(s);
  NoHurtCamMod::Update(s);
}

} // namespace Modules::Visual
