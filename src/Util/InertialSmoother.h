#pragma once
#include <cmath>
#include <algorithm>

namespace Util {

// ---------------------------------------------------------------------------
// InertialFloatSmoother
// Adaptado de Vape 4.21 (gg/vape/utils/InertialFloatSmoother).
// Modela la aceleración física y fricción del ratón de un jugador real en lugar
// de una interpolación lineal fija (LERP), eliminando los picos de aceleración
// angular artificial detectados por anticheats modernos (Grim, Vulcan, Polar).
// ---------------------------------------------------------------------------
class InertialFloatSmoother {
public:
  InertialFloatSmoother(float responseFactor = 0.28f, float friction = 0.38f)
      : m_responseFactor(responseFactor), m_friction(friction), m_velocity(0.0f), m_currentValue(0.0f) {}

  void Reset(float initialValue = 0.0f) {
    m_currentValue = initialValue;
    m_velocity = 0.0f;
  }

  void SetParameters(float responseFactor, float friction) {
    m_responseFactor = std::clamp(responseFactor, 0.05f, 0.95f);
    m_friction = std::clamp(friction, 0.05f, 0.95f);
  }

  // Actualiza el suavizado inercial con un delta de entrada y paso de tiempo
  float Update(float inputDelta, float dtFactor = 1.0f) {
    // Aceleración proporcional al desvío con el factor de respuesta
    const float acceleration = inputDelta * m_responseFactor * dtFactor;
    m_velocity += acceleration;

    // Fricción / amortiguamiento del impulso
    m_velocity *= std::clamp(1.0f - (m_friction * dtFactor), 0.0f, 1.0f);

    m_currentValue += m_velocity;
    return m_velocity;
  }

  float GetVelocity() const { return m_velocity; }
  float GetCurrentValue() const { return m_currentValue; }

private:
  float m_responseFactor; // Reactividad al desvío
  float m_friction;       // Amortiguamiento
  float m_velocity;       // Velocidad angular actual
  float m_currentValue;
};

// ---------------------------------------------------------------------------
// InertialAngleSmoother
// Aplica el modelo inercial para rotaciones de cámara (Yaw y Pitch)
// gestionando el wrap-around de 360 grados en Yaw y el límite de [-90, 90] en Pitch.
// ---------------------------------------------------------------------------
class InertialAngleSmoother {
public:
  InertialAngleSmoother(float response = 0.32f, float friction = 0.40f)
      : m_yawSmoother(response, friction), m_pitchSmoother(response, friction),
        m_hasState(false), m_lastTargetYaw(0.0f), m_lastTargetPitch(0.0f) {}

  void Reset() {
    m_yawSmoother.Reset(0.0f);
    m_pitchSmoother.Reset(0.0f);
    m_hasState = false;
  }

  void SetParameters(float response, float friction) {
    m_yawSmoother.SetParameters(response, friction);
    m_pitchSmoother.SetParameters(response, friction);
  }

  static float Wrap180(float a) {
    while (a > 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
  }

  // Calcula el nuevo ángulo (curYaw, curPitch) hacia (targetYaw, targetPitch)
  // con inercia orgánica y factor de velocidad extra por strafe
  void Step(float& curYaw, float& curPitch, float targetYaw, float targetPitch,
            float speedMultiplier = 1.0f, float dtFactor = 1.0f) {
    if (!m_hasState) {
      m_lastTargetYaw = targetYaw;
      m_lastTargetPitch = targetPitch;
      m_hasState = true;
    }

    const float deltaYaw = Wrap180(targetYaw - curYaw);
    const float deltaPitch = targetPitch - curPitch;

    // Actualiza la velocidad inercial
    const float stepYaw = m_yawSmoother.Update(deltaYaw, dtFactor * speedMultiplier);
    const float stepPitch = m_pitchSmoother.Update(deltaPitch, dtFactor * speedMultiplier);

    curYaw = Wrap180(curYaw + stepYaw);
    curPitch = std::clamp(curPitch + stepPitch, -90.0f, 90.0f);

    m_lastTargetYaw = targetYaw;
    m_lastTargetPitch = targetPitch;
  }

private:
  InertialFloatSmoother m_yawSmoother;
  InertialFloatSmoother m_pitchSmoother;
  bool m_hasState;
  float m_lastTargetYaw;
  float m_lastTargetPitch;
};

} // namespace Util
