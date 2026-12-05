#pragma once
#include "Util/Config.h"

namespace InspectItem {

void Trigger();
void Cancel();
bool IsActive();
float GetProgress();

// Update llamado en cada frame para avanzar la animacion y cancelar si ataca/usa item
void Update(const Settings& s, float dt);

// Llamado desde el hook de glRotatef cuando el item de primera persona se renderiza
void OnItemTransform(const Settings& s);

// Instala el hook de OpenGL si aun no esta activo
void TryInstallHook();

} // namespace InspectItem
