#include "Render/Indicators.h"
#include "Render/ThemeMode.h"   // C32: traduccion de color al modo claro
#include "JNI_Bridge.h"
#include "Util/ProjectileMath.h"
#include "Util/Config.h"
#include "imgui.h"
#include <windows.h>
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstdio>

namespace Render::Indicators {

static float Wrap180(float a) {
  while (a > 180.0f) a -= 360.0f;
  while (a < -180.0f) a += 360.0f;
  return a;
}

void Render(ImDrawList* draw, const Settings& s, float screenW, float screenH) {
  if (!s.indicatorsEnabled || !draw) return;
  if (s.menuOpen) return;
  if (JNI::IsInGui()) return;

  double px = 0.0, py = 0.0, pz = 0.0;
  float pyaw = 0.0f, ppitch = 0.0f;
  if (!JNI::GetLocalPlayer(px, py, pz, pyaw, ppitch)) return;

  const float maxRange = (s.indicatorsRange > 5.0f) ? s.indicatorsRange : 48.0f;
  std::vector<JNI::ProjectileEntity> projs;
  if (!JNI::GetProjectiles(projs, maxRange)) return;

  // Bounding box del jugador para predicción de amenaza
  Util::Box3D playerBox;
  playerBox.min = Util::Vec3D(px - 0.45, py, pz - 0.45);
  playerBox.max = Util::Vec3D(px + 0.45, py + 1.9, pz + 0.45);

  const float cx = screenW * 0.5f;
  const float cy = screenH * 0.5f;
  const float baseRadius = (std::min)(screenW, screenH) * 0.32f;
  const ULONGLONG now = GetTickCount64();
  const float pulse = 0.8f + 0.2f * sinf((float)now * 0.008f);

  for (const auto& p : projs) {
    float gravity = 0.03f;
    float drag = 0.99f;
    const char* label = "PROYECTIL";
    ImU32 col = C32(255, 200, 50, 220);
    ImU32 glowCol = C32(255, 200, 50, 60);

    // Slinky solo considera flechas, bolas de fuego y perlas de ender.
    if (p.type != JNI::ProjectileType::Arrow &&
        p.type != JNI::ProjectileType::Fireball &&
        p.type != JNI::ProjectileType::EnderPearl) continue;
    // Filtros de tipo de Slinky (show_arrow / show_fireball / show_pearl).
    if (p.type == JNI::ProjectileType::Arrow && !s.indicatorsShowArrow) continue;
    if (p.type == JNI::ProjectileType::Fireball && !s.indicatorsShowFireball) continue;
    if (p.type == JNI::ProjectileType::EnderPearl && !s.indicatorsShowPearl) continue;

    if (p.type == JNI::ProjectileType::Fireball) {
      gravity = 0.0f;
      drag = 1.0f;
      label = "FIREBALL";
      col = C32(255, 60, 40, 240);
      glowCol = C32(255, 60, 40, 90);
    } else if (p.type == JNI::ProjectileType::Arrow) {
      gravity = Util::ProjectileMath::kArrowGravity;
      drag = Util::ProjectileMath::kArrowDrag;
      label = "FLECHA";
      col = C32(255, 190, 40, 230);
      glowCol = C32(255, 190, 40, 70);
    } else if (p.type == JNI::ProjectileType::EnderPearl) {
      gravity = Util::ProjectileMath::kPearlGravity;
      drag = Util::ProjectileMath::kPearlDrag;
      label = "PERLA";
      col = C32(50, 230, 200, 240);
      glowCol = C32(50, 230, 200, 80);
    }

    // Predicción de impacto (solo estetica de amenaza de Cloud Client; NO es el
    // filtro del modulo de Slinky).
    int hitTick = 0;
    const bool isThreat = Util::ProjectileMath::PredictHit(
        Util::Vec3D(p.x, p.y, p.z),
        Util::Vec3D(p.motionX, p.motionY, p.motionZ),
        gravity, drag, playerBox, 45, hitTick);

    // Slinky "Coming closer" (require_coming_closer): descarta el proyectil si
    // su distancia al jugador AHORA es mayor que en el tick anterior.
    if (s.indicatorsThreatOnly) {
      const double cdx = p.x - px, cdy = p.y - py, cdz = p.z - pz;
      const double pdx = p.prevX - px, pdy = p.prevY - py, pdz = p.prevZ - pz;
      const double curD2 = cdx * cdx + cdy * cdy + cdz * cdz;
      const double prvD2 = pdx * pdx + pdy * pdy + pdz * pdz;
      if (curD2 > prvD2) continue;   // se aleja
    }

    // Calcular ángulo relativo a la cámara del jugador
    const double dx = p.x - px;
    const double dz = p.z - pz;
    const float angleToTarget = (float)(atan2(dz, dx) * 180.0 / 3.141592653589793 - 90.0);
    const float relYaw = Wrap180(angleToTarget - pyaw);

    // Convertir a vector de pantalla (0 grados = arriba en la pantalla)
    const float rad = (relYaw - 90.0f) * (3.141592653589793f / 180.0f);
    const float dirX = cosf(rad);
    const float dirY = sinf(rad);

    const float r = baseRadius * s.indicatorsRadius;
    const ImVec2 pos(cx + dirX * r, cy + dirY * r);

    // Dibujar flecha triangular apuntando hacia afuera. `scale` de Slinky
    // controla el tamano del indicador (su valor por defecto es 2).
    const float uiScale = (s.indicatorsScale > 0.01f) ? s.indicatorsScale : 1.0f;
    const float arrowSize = (isThreat ? (14.0f * pulse) : 11.0f) * uiScale;
    const float fwdX = dirX, fwdY = dirY;
    const float rightX = -dirY, rightY = dirX;

    const ImVec2 tip(pos.x + fwdX * arrowSize, pos.y + fwdY * arrowSize);
    const ImVec2 left(pos.x - fwdX * (arrowSize * 0.6f) - rightX * (arrowSize * 0.7f),
                      pos.y - fwdY * (arrowSize * 0.6f) - rightY * (arrowSize * 0.7f));
    const ImVec2 right(pos.x - fwdX * (arrowSize * 0.6f) + rightX * (arrowSize * 0.7f),
                       pos.y - fwdY * (arrowSize * 0.6f) + rightY * (arrowSize * 0.7f));

    // Glow de amenaza
    if (isThreat) {
      draw->AddCircleFilled(pos, arrowSize * 1.8f, glowCol);
    }

    draw->AddTriangleFilled(tip, left, right, col);
    draw->AddTriangle(tip, left, right, C32(255, 255, 255, 200), 1.2f);

    // Etiqueta con distancia
    char distBuf[32];
    if (isThreat) {
      std::snprintf(distBuf, sizeof(distBuf), "! %s %.0fm", label, (double)p.distance);
    } else {
      std::snprintf(distBuf, sizeof(distBuf), "%s %.0fm", label, (double)p.distance);
    }

    const ImVec2 textSize = ImGui::CalcTextSize(distBuf);
    const ImVec2 textPos(pos.x - (textSize.x * 0.5f), pos.y + (fwdY > 0 ? 12.0f : -24.0f));

    // Fondo del texto
    draw->AddRectFilled(ImVec2(textPos.x - 4.0f, textPos.y - 2.0f),
                        ImVec2(textPos.x + textSize.x + 4.0f, textPos.y + textSize.y + 2.0f),
                        C32(10, 12, 16, 210), 4.0f);
    draw->AddRect(ImVec2(textPos.x - 4.0f, textPos.y - 2.0f),
                  ImVec2(textPos.x + textSize.x + 4.0f, textPos.y + textSize.y + 2.0f),
                  isThreat ? C32(255, 60, 40, 220) : C32(255, 255, 255, 40), 4.0f);
    draw->AddText(textPos, isThreat ? C32(255, 100, 80, 255) : C32(240, 240, 245, 230), distBuf);
  }
}

} // namespace Render::Indicators
