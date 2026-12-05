#pragma once

struct Settings;

namespace Modules::Player {

void Update(const Settings& s);

// Submódulos individuales (spec JAR net.enterprise.client.module.player)
namespace FastPlace     { void Update(const Settings& s); }
namespace SpeedMine     { void Update(const Settings& s); }
namespace AutoTool      { void Update(const Settings& s); }
namespace RightClicker  { void Update(const Settings& s); }
namespace LagRange      { void Update(const Settings& s); }
namespace BlinkFall     { void Update(const Settings& s); }
namespace LegitScaffold { void Update(const Settings& s); }
namespace Scaffold      { void Update(const Settings& s); }
namespace Clutch        { void Update(const Settings& s); }
namespace Safewalk {
void Update(const Settings& s);
// Diagnóstico temporal visible en el menú (qué puerta bloquea).
struct DebugState {
  bool enabled = false;   // módulo encendido
  bool jni = false;       // JNI enganchado (cualquier lectura base)
  bool gui = false;       // MC con pantalla abierta
  bool blocks = false;    // bloque en mano (o sin lectura: fail-open)
  int phys = -1;          // sneak físico (1/0/-1 sin resolver)
  float pitch = -999.0f;  // mirada actual
  bool ground = false;
  const char* edgeHow = "none";   // isAirBlock/material/none (via del borde JAR)
  bool edge = false;
  const char* sneakHow = "no";    // names/shape/fail/no
  bool holding = false;   // sneak aplicado ahora mismo
  bool press = false;     // tecla sneak EFECTIVA (pressed leido del KeyBinding)
  bool flag = false;      // Entity.isSneaking() (lo que ve el juego)
  const char* screenHow = "none";   // mcp/notch/shape/none
  const char* screenCls = "none";   // clase runtime del valor (o "null")
};
DebugState GetDebug(const Settings& s);
}
namespace BedAura       { void Update(const Settings& s); }
namespace NoSlow        { void Update(const Settings& s); }
namespace InventoryCleaner { void Update(const Settings& s); }
namespace ChestStealer  { void Update(const Settings& s); }
namespace Stasis        { void Update(const Settings& s); }
namespace NoFall        { void Update(const Settings& s); }
namespace BridgeAssist  { void Update(const Settings& s); int GetManualPlacedCount(); }
namespace AntiVoid      { void Update(const Settings& s); }
namespace AntiAfk       { void Update(const Settings& s); }
namespace AntiSuffocate { void Update(const Settings& s); }
namespace AutoBuff      { void Update(const Settings& s); }
namespace AutoHead      { void Update(const Settings& s); }
namespace AutoJump      { void Update(const Settings& s); }
namespace AutoPotion    { void Update(const Settings& s); }
namespace AutoPlace     { void Update(const Settings& s); }
namespace FastUse       { void Update(const Settings& s); }
namespace AutoRespawn   { void Update(const Settings& s); }
namespace NoJumpDelay   { void Update(const Settings& s); }
namespace NoRotate      { void Update(const Settings& s); }
namespace Potions       { void Update(const Settings& s); }
namespace MouseRawInput { void Update(const Settings& s); }
namespace NameHider     { void Update(const Settings& s); }
namespace InventorySync { void Update(const Settings& s); }

} // namespace Modules::Player
