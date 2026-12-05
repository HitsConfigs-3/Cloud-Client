#pragma once
#include "Util/Config.h"
#include "imgui.h"

namespace Render::Indicators {

// Renderiza las flechas y marcadores de proyectiles entrantes en el HUD
void Render(ImDrawList* draw, const Settings& s, float screenW, float screenH);

} // namespace Render::Indicators
