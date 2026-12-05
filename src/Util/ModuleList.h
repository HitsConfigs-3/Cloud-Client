#pragma once
// ---------------------------------------------------------------------------
//  TABLA MAESTRA DE MODULOS  (fuente unica)
// ---------------------------------------------------------------------------
// Antes existian DOS listas: `allModules[]` dentro del menu (52 entradas, la
// que se ve en el ClickGUI y en el buscador) y otra copia a mano en el
// arraylist del HUD con solo 22 modulos. Por eso los modulos que faltaban en
// la copia (LeftClicker, AimAssist, AutoBlock, Scaffold, Blink, Timer...) se
// activaban y NO aparecian en el arraylist.
//
// Ahora hay UNA sola tabla. `Menu.cpp` construye su vector de la UI a partir de
// ella y `HUD.cpp` la recorre para el arraylist, asi que es imposible que las
// dos vistas se desincronicen: activar un modulo lo hace aparecer siempre.
//
// Cada fila declara: id (estable, el mismo de cloudclient.cfg), nombre visible,
// descripcion, categoria (0 Combate · 1 Movimiento · 2 Player · 3 Render ·
// 4 Mundo · 5 Misc, iguales que las del ClickGUI) y los punteros a miembro de
// `Settings` que hacen de estado: el toggle, la tecla y el slider opcional.
//
// El ORDEN de esta tabla es el "orden de definicion" del arraylist y el de las
// listas del ClickGUI: anade los modulos nuevos al final de su categoria.
// ---------------------------------------------------------------------------
#include <cstring>
#include <string>

#include "Util/Config.h"

namespace ModList {

struct Mod {
  const char* id;
  const char* name;
  const char* desc;
  int cat;
  bool Settings::* pEnabled;
  int Settings::* pKey;
  bool hasSlider;
  const char* sliderLabel;
  float Settings::* pSlider;
  float lo, hi, step;
  const char* unit;
};

inline const Mod kItems[] = {
  // === COMBATE (cat 0) - solo modulos integrados de Slinky ===
  { "aimassist",     "Aim Assist",    "asistencia de apuntado gradual",           0, &Settings::aimAssistEnabled,     &Settings::aimAssistKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "autoblock",     "Auto Block",    "bloquea con espada al estar en rango",     0, &Settings::autoBlockEnabled,     &Settings::autoBlockKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "autoclicker",   "Auto Clicker",  "autoclicker del JAR (jitter/butterfly)",   0, &Settings::slinkyAutoClickerEnabled, &Settings::slinkyAutoClickerKey, false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "autoweapon",    "Auto Weapon",   "mejor espada al apuntar",                  0, &Settings::autoWeaponEnabled,   &Settings::autoWeaponKey,    false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "backtrack",     "Backtrack",     "retiene posicion previa del objetivo",     0, &Settings::backtrackEnabled,     &Settings::backtrackKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "criticals",     "Criticals",     "criticos en cada ataque",                  0, &Settings::criticalsModEnabled, &Settings::criticalsModKey, false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "hitselect",     "Hit Select",    "descarta ataques no optimos",              0, &Settings::hitSelectEnabled,     &Settings::hitSelectKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "hitboxes",      "Hitboxes",      "expande la caja de colision enemiga",      0, &Settings::hitboxesEnabled,      &Settings::hitboxesKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "knockbackdelay","Knockback Delay","retrasa el knockback entrante",            0, &Settings::kbDelayEnabled,      &Settings::kbDelayKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "knockbackdisplace","Knockback Displace","golpea desplazando el angulo",       0, &Settings::displaceEnabled,     &Settings::displaceKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "lagrange",      "Lag Range",     "retiene paquetes entrantes en rango",      0, &Settings::lagRangeEnabled,      &Settings::lagRangeKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "piercing",      "Piercing",      "atraviesa amigos, bots y no-jugadores",    0, &Settings::piercingEnabled,      &Settings::piercingKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "reach",         "Reach",         "extiende alcance de golpes y bloques",     0, &Settings::reachEnabled,         &Settings::reachKey,         false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "sprintreset",   "Sprint Reset",  "reinicio de sprint para maximizar KB",     0, &Settings::sprintResetEnabled,   &Settings::sprintResetKey,   false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "timerrange",    "Timer Range",   "congela el timer para alcanzar",           0, &Settings::slinkyTimerRangeEnabled, &Settings::slinkyTimerRangeKey, false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "velocity",      "Velocity",      "reduce o pospone el empuje recibido",      0, &Settings::velocityEnabled,      &Settings::velocityKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "weapons",       "Weapons",       "que items cuentan como arma",              0, &Settings::slinkyWeaponsEnabled, &Settings::slinkyWeaponsKey, false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "ghosthand",     "Ghost Hand",    "interactua con el bloque tras la entidad",  0, &Settings::ghostHandEnabled,     &Settings::ghostHandKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "noitemrelease", "No Item Release","no suelta el item al minar",               0, &Settings::noItemReleaseEnabled, &Settings::noItemReleaseKey, false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },

  // === MOVIMIENTO (cat 1) - solo modulos integrados de Slinky ===
  { "fastaccel",     "Fast Accel",    "acelera hacia el limite de velocidad",      1, &Settings::slinkyFastAccelEnabled, &Settings::slinkyFastAccelKey, false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "instantstop",   "Instant Stop",  "frena en seco al soltar W",                 1, &Settings::fastStopEnabled,     &Settings::fastStopKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "invwalk",       "Inv Walk",      "moverse con inventarios abiertos",          1, &Settings::invWalkEnabled,      &Settings::invWalkKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "keepsprint",    "Keep Sprint",   "conserva el impulso al golpear",             1, &Settings::keepSprintEnabled,   &Settings::keepSprintKey,    false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "nojumpdelay",   "No Jump Delay", "quita el retraso entre saltos",              1, &Settings::noJumpDelayEnabled,  &Settings::noJumpDelayKey,   false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "noslow",        "No Slow",       "sin ralentizacion al usar items",            1, &Settings::noSlowEnabled,       &Settings::noSlowKey,        false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "nullmove",      "Null Move",     "anula direcciones opuestas (SOCD)",          1, &Settings::slinkyNullMoveEnabled, &Settings::slinkyNullMoveKey, false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "speed",         "Speed",         "velocidad de movimiento",                    1, &Settings::speedEnabled,         &Settings::speedKey,         false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "sprint",        "Sprint",        "auto-sprint con condiciones",                1, &Settings::sprintEnabled,        &Settings::sprintKey,        false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "strafe",        "Strafe",        "redirige el movimiento lateral",             1, &Settings::slinkyStrafeEnabled,  &Settings::slinkyStrafeKey,  false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },

  // === PLAYER (cat 2) - solo modulos integrados de Slinky (categoria UTILITY) ===
  { "antibot",       "Anti Bot",      "descarta jugadores bot del cliente",         2, &Settings::antiBotsEnabled,      &Settings::antiBotsKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "autopot",       "Auto Pot",      "tira pociones de curacion al bajar vida",    2, &Settings::autoPotionEnabled,    &Settings::autoPotionKey,    false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "autorod",       "Auto Rod",      "usa la cana de pescar contra el objetivo",   2, &Settings::autoRodEnabled,       &Settings::autoRodKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "autosoup",      "Auto Soup",     "come sopa al bajar vida",                    2, &Settings::autoSoupEnabled,      &Settings::autoSoupKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "blink",         "Blink",         "retiene/movimiento de paquetes",             2, &Settings::blinkEnabled,         &Settings::blinkKey,         false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "blockin",       "Block In",      "se encierra con bloques",                    2, &Settings::blockInEnabled,       &Settings::blockInKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "bridgeassist",  "Bridge Assist", "eagle + auto place + pitch lock",            2, &Settings::bridgeAssistEnabled,  &Settings::bridgeAssistKey,  false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "cheststealer",  "Chest Stealer", "roba cofres automaticamente",                2, &Settings::chestStealerEnabled,  &Settings::chestStealerKey,  false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "clutch",        "Clutch",        "te salva de caidas colocando bloques",       2, &Settings::clutchEnabled,        &Settings::clutchKey,        false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "debug",         "Debug",         "avisos de estado en el chat",                2, &Settings::debugEnabled,         &Settings::debugKey,         false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "fakelag",       "Fake Lag",      "retrasa paquetes de entrada/salida",         2, &Settings::fakeLagEnabled,       &Settings::fakeLagKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "fastplace",     "Fast Place",    "elimina el retardo de colocacion",           2, &Settings::fastPlaceEnabled,     &Settings::fastPlaceKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "friends",       "Friends",       "marca jugadores como amigos",                2, &Settings::friendsEnabled,       &Settings::friendsKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "invmanager",    "Inv Manager",   "equipa armadura y ordena el inventario",     2, &Settings::invManagerEnabled,    &Settings::invManagerKey,    false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "nohitdelay",    "No Hit Delay",  "quita el retardo de golpe",                  2, &Settings::noHitDelayEnabled,    &Settings::noHitDelayKey,    false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "nousedelay",    "No Use Delay",  "quita el retardo entre usos de item",        2, &Settings::noUseDelayEnabled,    &Settings::noUseDelayKey,    false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "pingfix",       "Ping Fix",      "prioriza los keep-alive",                    2, &Settings::pingFixEnabled,       &Settings::pingFixKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "refill",        "Refill",        "rellena pociones y sopa del hotbar",         2, &Settings::refillEnabled,        &Settings::refillKey,        false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "teams",         "Teams",         "trata colores de equipo como aliados",       2, &Settings::teamsEnabled,         &Settings::teamsKey,         false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "timer",         "Timer",         "acelera el tick del cliente",                2, &Settings::timerEnabled,         &Settings::timerKey,         false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },

  // === RENDER (cat 3) ===
  // === RENDER (cat 3) - solo modulos integrados de Slinky (categoria RENDER) ===
  { "player_esp",    "Player ESP",    "cajas/health de jugadores por paredes",      3, &Settings::playersEnabled,        &Settings::playersKey,        false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "chest_esp",     "Chest ESP",     "resalta cofres y contenedores",              3, &Settings::chestEspEnabled,       &Settings::chestEspKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "item_esp",      "Item ESP",      "cajas de objetos en el suelo",               3, &Settings::itemEspEnabled,        &Settings::itemEspKey,        false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "block_esp",     "Block ESP",     "resalta bloques configurados",               3, &Settings::blockEspEnabled,       &Settings::blockEspKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "chams",         "Chams",         "cuerpo a traves de paredes",                 3, &Settings::chamsEnabled,          &Settings::chamsKey,          false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "nametags",      "Nametags",      "etiquetas propias con vida y equipo",        3, &Settings::nametagEnabled,        &Settings::nametagKey,        false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "name_tags",     "NametagsV2",    "etiquetas de Slinky (Name Tags)",            3, &Settings::slinkyNameTagsV2Enabled, &Settings::slinkyNameTagsV2Key, false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "trajectories",  "Trajectories",  "prediccion del arco al apuntar",             3, &Settings::trajectoriesEnabled,   &Settings::trajectoriesKey,   false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "indicators",    "Indicators",    "alerta perimetral de proyectiles",           3, &Settings::indicatorsEnabled,     &Settings::indicatorsKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "freelook",      "Free Look",     "mira libre sin cambiar direccion",           3, &Settings::freeLookEnabled,       &Settings::freeLookKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "nohurtcam",     "No Hurt Cam",   "quita el flash rojo al recibir dano",        3, &Settings::visualNoHurtCamEnabled,&Settings::visualNoHurtCamKey,false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "antidebuff",    "Anti Debuff",   "quita ceguera y nausea del cliente",         3, &Settings::antiDebuffEnabled,     &Settings::antiDebuffKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "pointers",      "Pointers",      "flechas hacia jugadores fuera de vista",     3, &Settings::pointersEnabled,       &Settings::pointersKey,       false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },

  // === MUNDO (cat 4) - solo modulos integrados de Slinky (categoria WORLD) ===
  { "safewalk",      "Safe Walk",     "factor de movimiento seguro en suelo",        4, &Settings::safewalkEnabled,      &Settings::safewalkKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "itemusefix",    "Item Use Fix",  "arregla el uso de item tras romper",          4, &Settings::itemUseFixEnabled,    &Settings::itemUseFixKey,    false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "autotool",      "Auto Tool",     "mejor herramienta al picar",                  4, &Settings::autoToolEnabled,      &Settings::autoToolKey,      false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },
  { "fastmine",      "Fast Mine",     "rompe bloques mas rapido",                    4, &Settings::fastBreakEnabled,     &Settings::fastBreakKey,     false, nullptr, nullptr, 0.0f, 0.0f, 0.0f, nullptr },

  // === MISC (cat 5) - vacio: el cliente solo conserva modulos de Slinky (+ Nametags) ===
};

// Numero de modulos de la tabla (fuente unica para el ClickGUI, el buscador, el
// Keybinds y el arraylist).
inline int Count() { return (int)(sizeof(kItems) / sizeof(kItems[0])); }

// Cuantos modulos hay ACTIVOS ahora mismo (mismo criterio en todas las vistas).
inline int ActiveCount(const Settings& s) {
  int n = 0;
  for (const Mod& m : kItems) if (s.*(m.pEnabled)) ++n;
  return n;
}

// Busca un modulo por id (nullptr si no existe).
inline const Mod* Find(const char* id) {
  if (!id) return nullptr;
  for (const Mod& m : kItems) if (std::strcmp(m.id, id) == 0) return &m;
  return nullptr;
}

// --- Modulos ocultos en el arraylist ---------------------------------------
// `Settings::alHiddenModules` es una lista de ids separados por '|' ("-" =
// ninguno). Se guarda como lista y NO como mascara de bits a proposito: el
// orden de la tabla puede cambiar entre versiones sin que se muevan las
// preferencias guardadas, y el .cfg se lee a mano sin descifrar nada.
inline bool IsHiddenInArrayList(const Settings& s, const char* id) {
  if (!id || !*id) return false;
  const std::string& list = s.alHiddenModules;
  const size_t n = std::strlen(id);
  size_t p = 0;
  while (p < list.size()) {
    size_t e = list.find('|', p);
    if (e == std::string::npos) e = list.size();
    if (e - p == n && list.compare(p, n, id) == 0) return true;
    p = e + 1;
  }
  return false;
}

inline void SetHiddenInArrayList(Settings& s, const char* id, bool hidden) {
  if (!id || !*id) return;
  const std::string& list = s.alHiddenModules;
  std::string out;
  bool already = false;
  size_t p = 0;
  while (p < list.size()) {
    size_t e = list.find('|', p);
    if (e == std::string::npos) e = list.size();
    const std::string tok = list.substr(p, e - p);
    p = e + 1;
    if (tok.empty() || tok == "-") continue;
    if (tok == id) {
      already = true;
      if (!hidden) continue;   // se quita de la lista
    }
    if (!out.empty()) out += '|';
    out += tok;
  }
  if (hidden && !already) {
    if (!out.empty()) out += '|';
    out += id;
  }
  s.alHiddenModules = out.empty() ? std::string("-") : out;
}

}  // namespace ModList
