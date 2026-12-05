#pragma once

struct Settings;

namespace Modules::Movement {

void Update(const Settings& s);

// Submodulos (spec JAR net.enterprise.client.module.movement).
// Lote 1: Sprint, FastStop, Step, IceSpeed, SnapTap.
// Lote 2: Timer (reescritura), FastLadder, AntiPush.
namespace Sprint     { void Update(const Settings& s); }
namespace FastStop   { void Update(const Settings& s); }
namespace Step       { void Update(const Settings& s); }
namespace IceSpeed   { void Update(const Settings& s); }
namespace SnapTap    { void Update(const Settings& s); }
namespace Timer      { void Update(const Settings& s); }
namespace FastLadder { void Update(const Settings& s); }
namespace AntiPush   { void Update(const Settings& s); }
// Lote 2 (reescrituras de modulos que ya existian, movidos a MOVIMIENTO).
namespace KeepSprint { void Update(const Settings& s); }
namespace InvMove    { void Update(const Settings& s); }
// Lote 2 (nuevos).
namespace TerrainSpeed { void Update(const Settings& s); }
namespace Blink        { void Update(const Settings& s); }
namespace JumpReset    { void Update(const Settings& s); }

} // namespace Modules::Movement
