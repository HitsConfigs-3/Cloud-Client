#pragma once
#include <random>

namespace Random {
inline thread_local std::mt19937 rng{ std::random_device{}() };

inline float Float(float a, float b) {
  std::uniform_real_distribution<float> d(a, b);
  return d(rng);
}
inline int Int(int a, int b) {
  std::uniform_int_distribution<int> d(a, b);
  return d(rng);
}
// Box-Muller-ish humanization: valor centrado con variacion
inline float Humanized(float base, float spread) {
  return base + Float(-spread, spread);
}
} // namespace Random
