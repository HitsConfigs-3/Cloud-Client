#pragma once
#include <cmath>
#include <vector>
#include <algorithm>

namespace Util {

struct Vec3D {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;

  Vec3D() = default;
  Vec3D(double _x, double _y, double _z) : x(_x), y(_y), z(_z) {}

  double DistanceSq(const Vec3D& o) const {
    const double dx = x - o.x, dy = y - o.y, dz = z - o.z;
    return dx * dx + dy * dy + dz * dz;
  }

  double Distance(const Vec3D& o) const {
    return std::sqrt(DistanceSq(o));
  }
};

struct Box3D {
  Vec3D min;
  Vec3D max;

  bool IntersectsRay(const Vec3D& origin, const Vec3D& dir, double maxDist) const {
    double tmin = 0.0;
    double tmax = maxDist;

    // Eje X
    if (std::abs(dir.x) < 1e-6) {
      if (origin.x < min.x || origin.x > max.x) return false;
    } else {
      const double ood = 1.0 / dir.x;
      double t1 = (min.x - origin.x) * ood;
      double t2 = (max.x - origin.x) * ood;
      if (t1 > t2) std::swap(t1, t2);
      tmin = (std::max)(tmin, t1);
      tmax = (std::min)(tmax, t2);
      if (tmin > tmax) return false;
    }

    // Eje Y
    if (std::abs(dir.y) < 1e-6) {
      if (origin.y < min.y || origin.y > max.y) return false;
    } else {
      const double ood = 1.0 / dir.y;
      double t1 = (min.y - origin.y) * ood;
      double t2 = (max.y - origin.y) * ood;
      if (t1 > t2) std::swap(t1, t2);
      tmin = (std::max)(tmin, t1);
      tmax = (std::min)(tmax, t2);
      if (tmin > tmax) return false;
    }

    // Eje Z
    if (std::abs(dir.z) < 1e-6) {
      if (origin.z < min.z || origin.z > max.z) return false;
    } else {
      const double ood = 1.0 / dir.z;
      double t1 = (min.z - origin.z) * ood;
      double t2 = (max.z - origin.z) * ood;
      if (t1 > t2) std::swap(t1, t2);
      tmin = (std::max)(tmin, t1);
      tmax = (std::min)(tmax, t2);
      if (tmin > tmax) return false;
    }

    return true;
  }
};

class ProjectileMath {
public:
  // Constantes físicas de proyectiles para Minecraft 1.8.9 (bloques/tick)
  static constexpr float kArrowVelocity = 3.0f;       // Arco totalmente cargado
  static constexpr float kArrowGravity = 0.05f;
  static constexpr float kArrowDrag = 0.99f;

  static constexpr float kRodVelocity = 1.5f;         // Anzuelo de caña de pescar
  static constexpr float kRodGravity = 0.04f;
  static constexpr float kRodDrag = 0.92f;

  static constexpr float kPearlVelocity = 1.5f;       // Perlas de ender / Bolas de nieve
  static constexpr float kPearlGravity = 0.03f;
  static constexpr float kPearlDrag = 0.99f;

  // -------------------------------------------------------------------------
  // Calcula el ángulo de elevación (Pitch) balístico cuadrático exacto
  // hacia un objetivo considerando la velocidad inicial y la gravedad de 1.8.9
  // -------------------------------------------------------------------------
  static bool CalculatePitch(const Vec3D& eye, const Vec3D& target, float velocity, float gravity, float& outPitch) {
    const double dx = target.x - eye.x;
    const double dy = target.y - eye.y;
    const double dz = target.z - eye.z;
    const double dist2D = std::sqrt(dx * dx + dz * dz);

    if (dist2D < 0.001) {
      outPitch = (dy > 0) ? -90.0f : 90.0f;
      return true;
    }

    const double v = velocity;
    const double v2 = v * v;
    const double v4 = v2 * v2;
    const double g = gravity;
    const double x = dist2D;
    const double y = dy;

    // Ecuación balística: tan(theta) = (v^2 +- sqrt(v^4 - g * (g*x^2 + 2*y*v^2))) / (g * x)
    const double discriminant = v4 - g * (g * x * x + 2.0 * y * v2);

    if (discriminant < 0.0) {
      // Fuera de alcance: usar ángulo de máximo alcance (~45 grados hacia arriba = -45 de pitch)
      outPitch = -45.0f;
      return false;
    }

    const double root = std::sqrt(discriminant);
    // Usamos el signo negativo (-) para la trayectoria directa y rasante (menor tiempo de vuelo)
    const double tanTheta = (v2 - root) / (g * x);
    const double angleRad = std::atan(tanTheta);

    // En Minecraft, el Pitch hacia arriba es negativo y hacia abajo positivo
    outPitch = static_cast<float>(-angleRad * (180.0 / 3.14159265358979323846));
    return true;
  }

  // -------------------------------------------------------------------------
  // Simula la trayectoria física paso a paso de un proyectil en 1.8.9
  // -------------------------------------------------------------------------
  static void SimulateTrajectory(Vec3D pos, Vec3D motion, float gravity, float drag,
                                 int maxTicks, std::vector<Vec3D>& outPath) {
    outPath.clear();
    outPath.reserve(maxTicks + 1);
    outPath.push_back(pos);

    for (int t = 0; t < maxTicks; ++t) {
      pos.x += motion.x;
      pos.y += motion.y;
      pos.z += motion.z;

      motion.x *= drag;
      motion.y = (motion.y * drag) - gravity;
      motion.z *= drag;

      outPath.push_back(pos);
    }
  }

  // -------------------------------------------------------------------------
  // Comprueba si un proyectil en vuelo colisionará con la caja de un objetivo
  // en los próximos maxTicks ticks
  // -------------------------------------------------------------------------
  static bool PredictHit(Vec3D pos, Vec3D motion, float gravity, float drag,
                         const Box3D& targetBox, int maxTicks, int& outHitTick) {
    for (int t = 1; t <= maxTicks; ++t) {
      const Vec3D prevPos = pos;
      pos.x += motion.x;
      pos.y += motion.y;
      pos.z += motion.z;

      const Vec3D stepDir(pos.x - prevPos.x, pos.y - prevPos.y, pos.z - prevPos.z);
      const double stepDist = prevPos.Distance(pos);

      if (targetBox.IntersectsRay(prevPos, stepDir, stepDist)) {
        outHitTick = t;
        return true;
      }

      motion.x *= drag;
      motion.y = (motion.y * drag) - gravity;
      motion.z *= drag;
    }
    return false;
  }
};

} // namespace Util
