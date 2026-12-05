#include "Modules/InspectItem.h"
#include "JNI_Bridge.h"
#include "Client.h"
#include "MinHook.h"
#include <windows.h>
#include <gl/GL.h>
#include <math.h>

namespace InspectItem {

static bool s_active = false;
static float s_progress = 0.0f;
static bool s_hookInstalled = false;
static bool s_hookFailed = false;

typedef void (APIENTRY *glRotatef_t)(GLfloat angle, GLfloat x, GLfloat y, GLfloat z);
static glRotatef_t s_oGlRotatef = nullptr;

bool IsActive() { return s_active; }
float GetProgress() { return s_progress; }

void Trigger() {
  s_active = true;
  s_progress = 0.0f;
}

void Cancel() {
  s_active = false;
  s_progress = 0.0f;
}

void Update(const Settings& s, float dt) {
  if (!s.inspectItemEnabled) {
    if (s_active) Cancel();
    return;
  }

  if (s_active) {
    if (s.menuOpen || JNI::IsInGui()) {
      Cancel();
      return;
    }

    // Cancelar de inmediato si el jugador ataca o bloquea
    if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {
      Cancel();
      return;
    }

    if (s.inspectItemOnlySword && !JNI::IsHoldingSword()) {
      Cancel();
      return;
    }

    // Duracion base ~2.6 segundos, escalada por la velocidad configurada
    const float speed = (s.inspectItemSpeed > 0.1f) ? s.inspectItemSpeed : 1.0f;
    s_progress += dt * (1.0f / 2.6f) * speed;

    if (s_progress >= 1.0f) {
      Cancel();
    }
  }
}

void OnItemTransform(const Settings& s) {
  if (!s.inspectItemEnabled || !s_active || s_progress <= 0.0f || s_progress >= 1.0f) return;
  if (s.menuOpen || JNI::IsInGui()) return;
  if (s.inspectItemOnlySword && !JNI::IsHoldingSword()) return;

  const float p = s_progress;
  float rotX = 0.0f, rotY = 0.0f, rotZ = 0.0f;
  float transX = 0.0f, transY = 0.0f, transZ = 0.0f;

  if (p < 0.25f) {
    // Fase 1: Elevar espada e inclinar hacia la izquierda para ver cara A
    const float t = p / 0.25f;
    const float ease = sinf(t * 1.5707963f);
    rotX = ease * 16.0f;
    rotY = ease * -36.0f;
    rotZ = ease * 26.0f;
    transX = ease * -0.10f;
    transY = ease * 0.05f;
    transZ = ease * 0.07f;
  } else if (p < 0.65f) {
    // Fase 2: Giro suave sobre el filo para admirar contrafilo y cara B
    const float t = (p - 0.25f) / 0.40f;
    const float ease = 0.5f - 0.5f * cosf(t * 3.14159265f);
    rotX = 16.0f - ease * 10.0f;
    rotY = -36.0f + ease * 74.0f;
    rotZ = 26.0f - ease * 54.0f;
    transX = -0.10f + ease * 0.22f;
    transY = 0.05f - ease * 0.02f;
    transZ = 0.07f + sinf(t * 3.14159265f) * 0.05f;
  } else if (p < 0.85f) {
    // Fase 3: Pausa de admiracion del filo en angulo
    const float t = (p - 0.65f) / 0.20f;
    const float ease = sinf(t * 1.5707963f);
    rotX = 6.0f - ease * 4.0f;
    rotY = 38.0f - ease * 16.0f;
    rotZ = -28.0f + ease * 12.0f;
    transX = 0.12f - ease * 0.06f;
    transY = 0.03f;
    transZ = 0.07f;
  } else {
    // Fase 4: Retorno suave a la postura lista de combate
    const float t = (p - 0.85f) / 0.15f;
    const float ease = 1.0f - (0.5f - 0.5f * cosf(t * 3.14159265f));
    rotX = 2.0f * ease;
    rotY = 22.0f * ease;
    rotZ = -16.0f * ease;
    transX = 0.06f * ease;
    transY = 0.03f * ease;
    transZ = 0.07f * ease;
  }

  glRotatef(rotX, 1.0f, 0.0f, 0.0f);
  glRotatef(rotY, 0.0f, 1.0f, 0.0f);
  glRotatef(rotZ, 0.0f, 0.0f, 1.0f);
  glTranslatef(transX, transY, transZ);
}

static void APIENTRY HookedGlRotatef(GLfloat angle, GLfloat x, GLfloat y, GLfloat z) {
  if (s_oGlRotatef) s_oGlRotatef(angle, x, y, z);

  // La configuracion del item de primera persona en Minecraft 1.8.9 ejecuta glRotatef(45.0F, 0.0F, 1.0F, 0.0F)
  if (angle == 45.0f && x == 0.0f && y == 1.0f && z == 0.0f) {
    OnItemTransform(Client::Get().settings);
  }
}

void TryInstallHook() {
  if (s_hookInstalled || s_hookFailed) return;
  HMODULE gl = GetModuleHandleA("opengl32.dll");
  if (!gl) gl = LoadLibraryA("opengl32.dll");
  if (!gl) { s_hookFailed = true; return; }

  void* pRot = (void*)GetProcAddress(gl, "glRotatef");
  if (!pRot) { s_hookFailed = true; return; }

  if (MH_CreateHook(pRot, (void*)HookedGlRotatef, (void**)&s_oGlRotatef) == MH_OK) {
    if (MH_EnableHook(pRot) == MH_OK) {
      s_hookInstalled = true;
      return;
    }
    MH_RemoveHook(pRot);
    s_oGlRotatef = nullptr;
  }
  s_hookFailed = true;
}

} // namespace InspectItem
