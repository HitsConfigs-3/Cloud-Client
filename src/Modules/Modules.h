#pragma once

struct Settings;

namespace Modules {

namespace Combat {
void Update(const Settings& s);
}

namespace Player {
void Update(const Settings& s);
}

// Spec JAR net.enterprise.client.module.movement (Sprint, FastStop, Step,
// IceSpeed, SnapTap, ...) — implementado en Modules/MovementModules.cpp.
namespace Movement {
void Update(const Settings& s);
}

// Spec JAR net.enterprise.client.module.visual (CustomFOV, Zoom, NoBob, ESP,
// Nametags, Watermark, ...) — implementado en Modules/VisualModules.cpp.
namespace Visual {
void Update(const Settings& s);
}

namespace Autoclicker {
void Update(const Settings& s);
}

namespace AimAssist {
void Update(const Settings& s);
}

namespace Velocity {
void Update(const Settings& s);
}

namespace Reach {
void Update(const Settings& s);
}

namespace FastPlace {
void Update(const Settings& s);
}

namespace RightClicker {
void Update(const Settings& s);
}

} // namespace Modules
