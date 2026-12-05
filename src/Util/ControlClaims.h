#pragma once
#include <windows.h>
#include <mutex>
#include <cstring>
#include <string>

namespace Util {

enum class ClaimType {
  PrimaryAction,    // Clic izquierdo / Ataque
  SecondaryAction,  // Clic derecho / Bloqueo / Uso de item / Colocar bloque
  Rotations,        // Control de Pitch/Yaw de la cámara
  MovementInput,    // Control de teclas WASD / Salto / Sneak
  Count
};

enum class ClaimPriority {
  Low = 0,
  Normal = 1,
  High = 2,
  Critical = 3
};

class ControlClaims {
public:
  static ControlClaims& Get() {
    static ControlClaims instance;
    return instance;
  }

  // Intenta reclamar una acción. Si el dueño actual tiene menor prioridad o ha expirado el timeout,
  // el nuevo dueño toma el control.
  bool TryClaim(ClaimType type, const char* ownerId, ClaimPriority priority, unsigned long long timeoutMs = 250) {
    if (!ownerId) return false;
    const int idx = static_cast<int>(type);
    if (idx < 0 || idx >= static_cast<int>(ClaimType::Count)) return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    const ULONGLONG now = GetTickCount64();
    ClaimState& state = m_claims[idx];

    // Si está reclamado y aún no expira
    if (state.active && now < state.expiresAt) {
      // Mismo dueño: renueva el timeout y prioridad si es mayor o igual
      if (std::strcmp(state.owner, ownerId) == 0) {
        state.priority = priority;
        state.expiresAt = now + timeoutMs;
        return true;
      }
      // Dueño diferente: solo se cede si la nueva prioridad es estrictamente mayor
      if (static_cast<int>(priority) <= static_cast<int>(state.priority)) {
        return false;
      }
    }

    // Adquirir el reclamo
    std::strncpy(state.owner, ownerId, sizeof(state.owner) - 1);
    state.owner[sizeof(state.owner) - 1] = '\0';
    state.priority = priority;
    state.expiresAt = now + timeoutMs;
    state.active = true;
    return true;
  }

  // Libera el reclamo si el módulo que lo solicita es el dueño actual
  void Release(ClaimType type, const char* ownerId) {
    if (!ownerId) return;
    const int idx = static_cast<int>(type);
    if (idx < 0 || idx >= static_cast<int>(ClaimType::Count)) return;

    std::lock_guard<std::mutex> lock(m_mutex);
    ClaimState& state = m_claims[idx];
    if (state.active && std::strcmp(state.owner, ownerId) == 0) {
      state.active = false;
      state.owner[0] = '\0';
      state.expiresAt = 0;
    }
  }

  // Comprueba si un tipo de acción está actualmente bajo reclamo activo por otro módulo
  bool IsClaimedByOther(ClaimType type, const char* callerId) {
    const int idx = static_cast<int>(type);
    if (idx < 0 || idx >= static_cast<int>(ClaimType::Count)) return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    const ULONGLONG now = GetTickCount64();
    ClaimState& state = m_claims[idx];

    if (!state.active || now >= state.expiresAt) {
      state.active = false;
      return false;
    }

    if (callerId && std::strcmp(state.owner, callerId) == 0) {
      return false; // Es el dueño actual
    }

    return true; // Está tomado por otro módulo activo
  }

  // Comprueba si el módulo es el dueño actual y activo del reclamo
  bool IsOwner(ClaimType type, const char* callerId) {
    if (!callerId) return false;
    const int idx = static_cast<int>(type);
    if (idx < 0 || idx >= static_cast<int>(ClaimType::Count)) return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    const ULONGLONG now = GetTickCount64();
    ClaimState& state = m_claims[idx];
    if (!state.active || now >= state.expiresAt) {
      state.active = false;
      return false;
    }
    return std::strcmp(state.owner, callerId) == 0;
  }

  // Obtiene el nombre del dueño actual (para depuración)
  std::string GetCurrentOwner(ClaimType type) {
    const int idx = static_cast<int>(type);
    if (idx < 0 || idx >= static_cast<int>(ClaimType::Count)) return "";

    std::lock_guard<std::mutex> lock(m_mutex);
    const ULONGLONG now = GetTickCount64();
    ClaimState& state = m_claims[idx];
    if (state.active && now < state.expiresAt) {
      return state.owner;
    }
    return "";
  }

private:
  ControlClaims() = default;

  struct ClaimState {
    char owner[32] = {};
    ClaimPriority priority = ClaimPriority::Low;
    ULONGLONG expiresAt = 0;
    bool active = false;
  };

  std::mutex m_mutex;
  ClaimState m_claims[static_cast<int>(ClaimType::Count)];
};

} // namespace Util
