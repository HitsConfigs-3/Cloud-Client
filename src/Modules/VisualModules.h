#pragma once

struct Settings;

namespace Modules::Visual {

// Modulos de RENDER (spec JAR net.enterprise.client.module.visual).
// Implementado en Modules/VisualModules.cpp.
// Lote 1: CustomFOV, Zoom, NoBob.
void Update(const Settings& s);

namespace CustomFov { void Update(const Settings& s); }
namespace Zoom      { void Update(const Settings& s); }
namespace NoBob     { void Update(const Settings& s); }
// Lote 2: FullBright (reescritura), HurtCam, Ambience.
namespace FullBright { void Update(const Settings& s); }
namespace HurtCam    { void Update(const Settings& s); }
namespace Ambience   { void Update(const Settings& s); }
// Lote 4g: KillEffect (tick, spec JAR visual.KillEffect).
namespace KillEffect { void Update(const Settings& s); }
// Lote 4i: ItemPhysics (tick, spec JAR visual.ItemPhysics).
namespace ItemPhysics { void Update(const Settings& s); }
// Lote 4j: NoHurtCam (tick, spec JAR visual.NoHurtCam).
namespace NoHurtCamMod { void Update(const Settings& s); }

} // namespace Modules::Visual
