#include "Modules/PacketEngine.h"

#include <algorithm>
#include <cmath>
#include <mutex>

// Exact ports of SlinkyFX's packet hooks (SlinkyNative/src/logic/...).
//
// Slinky calls each module's packet hook once per accepted packet (age 0) and
// once per 4 ms poll (age = now - added), then combines the per-module
// `verdict` field. The module hooks are stateful, so every rule below runs on
// every classify call exactly like the originals.
//
// Verdict combination: discard (2) wins over force (3), which wins over hold
// (1), which wins over pass (0). In Slinky the same effect comes from the
// module ordering + the fact that a "force" module (realtime damage, ping fix,
// backtrack target) is meant to bypass any hold.

namespace Packets {
namespace {

std::mutex g_mutex;

struct State {
  // ---- Blink -------------------------------------------------------------
  bool blinkEnabled = false;
  int blinkDirection = 0;  // 0 = In, 1 = Out, 2 = Both

  // ---- Fake Lag ----------------------------------------------------------
  bool fakeLagEnabled = false;
  int fakeLagMode = 0;
  float fakeLagInbound = 0.0f;
  float fakeLagOutbound = 0.0f;
  bool fakeLagRealtimeSetting = false;
  bool fakeLagRealtimeFlag = false;
  int fakeLagLastHurt = 0;
  int fakeLagLastState = 0;
  int fakeLagCooldown = 0;
  int fakeLagInboundCounter = 0;
  int fakeLagOutboundCounter = 0;
  bool fakeLagInboundOpen = false;
  bool fakeLagOutboundOpen = false;
  unsigned short fakeLagInboundBudget = 0;
  unsigned short fakeLagOutboundBudget = 0;

  // ---- No Item Release ---------------------------------------------------
  bool noItemReleaseEnabled = false;
  int noItemReleaseMode = 0;
  bool noItemReleaseLock = false;

  // ---- Ping Fix ----------------------------------------------------------
  bool pingFixEnabled = false;

  // ---- Backtrack ---------------------------------------------------------
  bool backtrackEnabled = false;
  int backtrackTarget = -1;
  int backtrackOwn = -1;
  long long backtrackMaxHold = 0;
  bool backtrackStopOnVelocity = false;
  int backtrackLastReleased = 0;
  int backtrackLastHeld = 0;

  // ---- Knockback Delay ---------------------------------------------------
  bool kbDelayEnabled = false;
  int kbDelayOwn = -1;
  long long kbDelayMax = 0;
  bool kbDelayAllowed = false;
  bool kbDelayAir = false;
  bool kbDelayHolding = false;
  int kbDelayHeldTransaction = 0;

  // ---- Criticals (packet mode) -------------------------------------------
  bool critEnabled = false;
  bool critArmed = false;
  bool critFalling = false;
  long long critMaxDelay = 0;
  int critCurrentHold = 0;
  int critLastSequence = 0;
  double critLastY = 0.0;

  // ---- Timer Range -------------------------------------------------------
  bool timerRangeHold = false;

  // ---- Knockback Displace ------------------------------------------------
  bool displaceHold = false;

  // ---- Lag Range ---------------------------------------------------------
  bool lagRangeEnabled = false;
  bool lagRangeActive = false;
  long long lagRangeMax = 0;
  bool lagRangeFlushAttack = false;
  bool lagRangeFlushSprint = false;
  bool lagRangeFlushMovement = false;
  bool lagRangeApproaching = false;
  int lagRangeLastSequence = 0;
  double lagStartX = 0.0, lagStartY = 0.0, lagStartZ = 0.0;
  double lagLatestX = 0.0, lagLatestY = 0.0, lagLatestZ = 0.0;

  // ---- Velocity watch ----------------------------------------------------
  bool velocityEnabled = false;
  int velocityOwn = -1;
  bool velocityStrong = false;
  bool velocitySeen = false;
  double velocityExplosionThreshold = 0.05;
};

State g;

inline double DistSq(double ax, double ay, double az,
                     double bx, double by, double bz) {
  const double dx = ax - bx;
  const double dy = ay - by;
  const double dz = az - bz;
  return dx * dx + dy * dy + dz * dz;
}

// Blink: inbound status/health/sound and particles bypass, everything else is
// held; outbound is held whenever the direction includes "Out".
int Blink(const View& v) {
  if (!g.blinkEnabled) return Pass;
  if (v.outbound) return g.blinkDirection != 0 ? Hold : Pass;
  if (g.blinkDirection == 1) return Pass;  // direction "Out": inbound untouched
  switch (v.kind) {
    case Kind::S19:
    case Kind::S06:
    case Kind::S29:
    case Kind::S2A:
      return Force;
    default:
      return Hold;
  }
}

// Fake Lag: one shared handler for both directions, exactly like Slinky.
int FakeLag(const View& v) {
  if (!g.fakeLagEnabled) return Pass;

  unsigned short budget = 0;
  bool windowOpen = false;
  if (!v.outbound) {
    if (g.fakeLagRealtimeFlag) {
      if (v.kind == Kind::S19 || v.kind == Kind::S06 || v.kind == Kind::S29)
        return Force;
    }
    windowOpen = g.fakeLagInboundOpen;
    budget = g.fakeLagInboundBudget;
  } else {
    windowOpen = g.fakeLagOutboundOpen;
    budget = g.fakeLagOutboundBudget;
  }
  if (windowOpen) return Pass;

  long long remaining = v.ageMs - (long long)budget;
  if (remaining < 0) return Hold;
  return Pass;
}

// No Item Release: remember whether the C08 placement used an item whose use
// must not be released, then discard the C07 RELEASE_USE_ITEM (status 5).
int NoItemRelease(const View& v) {
  if (!g.noItemReleaseEnabled) return Pass;
  if (v.outbound && v.kind == Kind::C08) {
    bool lock = false;
    const int id = v.itemId;
    if (id >= 0) {
      bool compute = false;
      switch (id) {
        case 267: case 268: case 272: case 276: case 283:  // swords
          compute = g.noItemReleaseMode != 1;
          break;
        case 261: case 346:  // bow
          compute = false;
          break;
        default:
          compute = g.noItemReleaseMode != 0;
          break;
      }
      if (compute) lock = (id != 0x15a) && (id != 0x105);
    }
    g.noItemReleaseLock = lock;
    return Pass;
  }
  if (v.outbound && v.kind == Kind::C07 && g.noItemReleaseLock) {
    g.noItemReleaseLock = false;
    if (v.action == 5) return Discard;
  }
  return Pass;
}

// Backtrack: hold the target's inbound movement up to the budget, force
// status/health/sound through, stop on a teleport or our own velocity.
int Backtrack(const View& v) {
  if (v.outbound || !g.backtrackEnabled) return Pass;

  bool force = false;
  bool stopped = false;
  if (v.kind == Kind::S19) {
    if (v.entityId == g.backtrackTarget) force = true;
  } else if (v.kind == Kind::S06 || v.kind == Kind::S29) {
    force = true;
  } else if (v.kind == Kind::S12) {
    if (g.backtrackStopOnVelocity && v.entityId == g.backtrackOwn)
      stopped = true;
  } else if (v.kind == Kind::S08) {
    stopped = true;
  }

  if (force) return Force;
  if (stopped) {
    g.backtrackEnabled = false;
    return Pass;
  }
  if (v.ageMs <= g.backtrackMaxHold) {
    if (v.sequence > g.backtrackLastReleased) g.backtrackLastReleased = v.sequence;
    return Hold;
  }
  if (v.sequence > g.backtrackLastHeld) g.backtrackLastHeld = v.sequence;
  return Pass;
}

// Knockback Delay: hold inbound packets behind our own S12 velocity packet.
int KnockbackDelay(const View& v) {
  if (!g.kbDelayEnabled) return Pass;
  if (!v.outbound) {
    const bool mine = (v.kind == Kind::S12 && v.entityId == g.kbDelayOwn);
    bool act;
    if (g.kbDelayAir) {
      // Slinky quirk: only the initial accept (age 0) sees "allowed"; the first
      // poll clears the latch and releases the packet ~4 ms later.
      act = (v.ageMs == 0) ? g.kbDelayAllowed : false;
      g.kbDelayHolding = act;
    } else if (g.kbDelayAllowed && mine) {
      g.kbDelayHolding = true;
      act = true;
    } else {
      act = g.kbDelayHolding;
    }

    if (mine && act) {
      if (g.kbDelayHeldTransaction == 0) g.kbDelayHeldTransaction = v.sequence;
      else if (g.kbDelayHeldTransaction != v.sequence) {
        g.kbDelayHolding = false;
        g.kbDelayAllowed = false;
        g.kbDelayHeldTransaction = 0;
        return Pass;
      }
    } else if (!act) {
      return Pass;
    }

    if (v.ageMs > g.kbDelayMax) {
      g.kbDelayHolding = false;
      g.kbDelayAllowed = false;
      g.kbDelayHeldTransaction = 0;
      return Pass;
    }
    if (v.kind == Kind::S19 || v.kind == Kind::S06 || v.kind == Kind::S29)
      return Force;
    return Hold;
  }
  return Pass;
}

// Criticals packet mode: accumulate a hold budget while moving C03 packets show
// a descent and the module is armed, then hold all outbound packets for it.
int Criticals(const View& v) {
  if (!g.critEnabled) return Pass;
  if (v.outbound && v.kind == Kind::C03 && v.moving &&
      v.sequence > g.critLastSequence) {
    const double y = v.y;
    if (v.onGround || g.critLastY > y)
      g.critFalling = !v.onGround;

    int hold = 0;
    if (g.critArmed && g.critFalling) {
      hold = (int)(g.critMaxDelay / 5) + g.critCurrentHold;
      g.critCurrentHold = hold;
      if (hold > (int)g.critMaxDelay) {
        hold = (int)g.critMaxDelay;
        g.critCurrentHold = hold;
      }
    } else {
      g.critCurrentHold = 0;
    }
    g.critLastY = y;
    g.critLastSequence = v.sequence;
  }
  if (v.outbound && v.ageMs < (long long)g.critCurrentHold) return Hold;
  return Pass;
}

int ClassifyLocked(const View& v) {
  int verdict = Pass;

  auto merge = [&verdict](int candidate) {
    if (candidate == Discard) {
      verdict = Discard;
    } else if (candidate == Force) {
      if (verdict != Discard) verdict = Force;
    } else if (candidate == Hold) {
      if (verdict == Pass) verdict = Hold;
    }
  };

  // Ping Fix: keep-alives bypass every hold.
  if (g.pingFixEnabled) {
    if ((!v.outbound && v.kind == Kind::S00) ||
        (v.outbound && v.kind == Kind::C00)) {
      return Force;
    }
  }

  merge(Blink(v));
  merge(FakeLag(v));
  merge(NoItemRelease(v));
  merge(Backtrack(v));
  merge(KnockbackDelay(v));
  merge(Criticals(v));

  if (g.timerRangeHold && v.outbound) merge(Hold);
  if (g.displaceHold && v.outbound) merge(Hold);

  if (g.lagRangeEnabled && v.outbound) {
    if (v.sequence > g.lagRangeLastSequence) {
      if (g.lagRangeActive && v.kind == Kind::C03 && v.moving) {
        const double before =
            DistSq(g.lagStartX, g.lagStartY, g.lagStartZ,
                   g.lagLatestX, g.lagLatestY, g.lagLatestZ);
        const double after =
            DistSq(g.lagStartX, g.lagStartY, g.lagStartZ, v.x, v.y, v.z);
        g.lagRangeApproaching = before > after;
      }
      g.lagRangeLastSequence = v.sequence;
    }

    if (g.lagRangeActive && g.lagRangeApproaching && !g.lagRangeFlushAttack &&
        !g.lagRangeFlushMovement && !g.lagRangeFlushSprint &&
        v.ageMs < g.lagRangeMax) {
      merge(Hold);
    } else if (verdict == Pass) {
      if (v.kind == Kind::C03) {
        g.lagRangeFlushMovement = false;
        if (v.moving) {
          g.lagLatestX = v.x;
          g.lagLatestY = v.y;
          g.lagLatestZ = v.z;
        }
      } else if (v.kind == Kind::C02) {
        if (g.lagRangeFlushAttack) {
          g.lagRangeFlushAttack = false;
          g.lagRangeFlushMovement = true;
        }
      } else if (v.kind == Kind::C0B && g.lagRangeFlushSprint &&
                 v.action == 4) {
        g.lagRangeFlushSprint = false;
        g.lagRangeFlushMovement = true;
      }
    }
  }

  // Velocity only observes packets that would otherwise pass.
  if (g.velocityEnabled && verdict == Pass && !v.outbound) {
    if (v.kind == Kind::S12) {
      if (v.entityId == g.velocityOwn) g.velocityStrong = true;
    } else if (v.kind == Kind::S27) {
      g.velocityStrong =
          (v.x * v.x + v.z * v.z) > g.velocityExplosionThreshold;
    } else if (v.kind == Kind::S08) {
      g.velocitySeen = true;
    }
  }

  return verdict;
}

}  // namespace

int Classify(const View& view) {
  std::lock_guard<std::mutex> lock(g_mutex);
  return ClassifyLocked(view);
}

void Reset() {
  std::lock_guard<std::mutex> lock(g_mutex);
  g = State{};
}

void SetBlink(bool enabled, int direction) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.blinkEnabled = enabled;
  if (enabled) g.blinkDirection = direction;
}

void FakeLagTick(bool enabled, int mode, float inboundMs, float outboundMs,
                 bool realtimeDamage, bool hasWorld, bool inputReady,
                 int lastAttackerTime, bool holdingWeapon, bool requireIngame,
                 bool requireWeapon, bool requireAttack) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!enabled) {
    // on_toggle(off): drop the whole cycle.
    g.fakeLagEnabled = false;
    g.fakeLagInboundBudget = 0;
    g.fakeLagOutboundBudget = 0;
    g.fakeLagInboundOpen = false;
    g.fakeLagOutboundOpen = false;
    g.fakeLagInboundCounter = 0;
    g.fakeLagOutboundCounter = 0;
    g.fakeLagCooldown = 0;
    g.fakeLagLastHurt = 0;
    g.fakeLagLastState = 0;
    return;
  }
  g.fakeLagEnabled = true;
  g.fakeLagMode = mode;
  g.fakeLagInbound = inboundMs;
  g.fakeLagOutbound = outboundMs;
  g.fakeLagRealtimeSetting = realtimeDamage;

  // Pulse window: a 50 ms bucket that opens for one tick when it crosses zero.
  if (g.fakeLagCooldown > 0) --g.fakeLagCooldown;
  g.fakeLagRealtimeFlag = realtimeDamage;

  if (mode == 1) {
    int n = g.fakeLagInboundCounter;
    bool open;
    if (n > 0) {
      g.fakeLagInboundCounter = n - 50;
      open = (unsigned)n < 51;
    } else {
      g.fakeLagInboundCounter = (int)((float)n + inboundMs);
      open = false;
    }
    g.fakeLagInboundOpen = open;

    n = g.fakeLagOutboundCounter;
    if (n > 0) {
      g.fakeLagOutboundCounter = n - 50;
      open = (unsigned)n < 51;
    } else {
      g.fakeLagOutboundCounter = (int)((float)n + outboundMs);
      open = false;
    }
    g.fakeLagOutboundOpen = open;
  }

  if (hasWorld && (!requireIngame || inputReady)) {
    bool send;
    if (requireWeapon && !holdingWeapon) {
      g.fakeLagCooldown = 0;
      send = false;
    } else {
      send = !requireAttack || g.fakeLagCooldown != 0;
    }

    if (lastAttackerTime != g.fakeLagLastHurt) g.fakeLagCooldown = 20;
    g.fakeLagLastHurt = lastAttackerTime;
    g.fakeLagLastState = lastAttackerTime;

    if (send) {
      g.fakeLagInboundBudget = (unsigned short)((int)inboundMs & 0xffff);
      g.fakeLagOutboundBudget = (unsigned short)((int)outboundMs & 0xffff);
      return;
    }
  } else {
    g.fakeLagCooldown = 0;
  }
  g.fakeLagOutboundBudget = 0;
  g.fakeLagInboundBudget = 0;
}

void SetNoItemRelease(bool enabled, int mode) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.noItemReleaseEnabled = enabled;
  if (enabled) {
    g.noItemReleaseMode = mode;
  } else {
    g.noItemReleaseLock = false;
  }
}

void SetPingFix(bool enabled) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.pingFixEnabled = enabled;
}

void SetBacktrack(bool active, int targetEntityId, int ownEntityId,
                  long long maxHoldMs, bool stopOnVelocity) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.backtrackEnabled = active;
  if (active) {
    g.backtrackTarget = targetEntityId;
    g.backtrackOwn = ownEntityId;
    g.backtrackMaxHold = maxHoldMs;
    g.backtrackStopOnVelocity = stopOnVelocity;
  }
}

bool BacktrackActive() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g.backtrackEnabled;
}

void SetKnockbackDelay(bool enabled, int ownEntityId, long long maxDelayMs,
                       bool allowed, bool inAir, bool realtimeDamage) {
  (void)realtimeDamage;  // kept for API symmetry; S19/S06/S29 are forced anyway
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!enabled) {
    g.kbDelayEnabled = false;
    g.kbDelayHolding = false;
    g.kbDelayAllowed = false;
    g.kbDelayHeldTransaction = 0;
    return;
  }
  g.kbDelayEnabled = true;
  g.kbDelayOwn = ownEntityId;
  g.kbDelayMax = maxDelayMs;
  g.kbDelayAir = inAir;
  g.kbDelayAllowed = allowed;
}

void SetCriticals(bool enabled, bool armed, long long maxDelayMs) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.critEnabled = enabled;
  if (enabled) {
    g.critArmed = armed;
    g.critMaxDelay = maxDelayMs;
  } else {
    g.critArmed = false;
    g.critFalling = false;
    g.critCurrentHold = 0;
    g.critLastSequence = 0;
  }
}

void SetTimerRangeHold(bool hold) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.timerRangeHold = hold;
}

void SetDisplaceHold(bool hold) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.displaceHold = hold;
}

void SetLagRange(bool active, long long maxDelayMs, bool flushAttack,
                 bool flushSprint) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.lagRangeEnabled = active;
  if (!active) {
    // reject(): atendido por el tick; conserva `approaching`, como el JAR.
    g.lagRangeActive = false;
    g.lagRangeFlushMovement = false;
    g.lagRangeFlushAttack = false;
    g.lagRangeFlushSprint = false;
    return;
  }
  g.lagRangeActive = true;
  g.lagRangeMax = maxDelayMs;
  g.lagRangeFlushAttack = flushAttack;
  g.lagRangeFlushSprint = flushSprint;
}

void SetLagRangeTarget(double x, double y, double z) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.lagStartX = x;
  g.lagStartY = y;
  g.lagStartZ = z;
}

void SetVelocityWatch(bool enabled, int ownEntityId) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.velocityEnabled = enabled;
  if (enabled) {
    g.velocityOwn = ownEntityId;
  } else {
    g.velocityStrong = false;
    g.velocitySeen = false;
  }
}

bool ConsumeStrongKnockback() {
  std::lock_guard<std::mutex> lock(g_mutex);
  const bool value = g.velocityStrong;
  g.velocityStrong = false;
  return value;
}

bool ConsumeOwnVelocitySeen() {
  std::lock_guard<std::mutex> lock(g_mutex);
  const bool value = g.velocitySeen;
  g.velocitySeen = false;
  return value;
}

void SetVelocityExplosionThreshold(double threshold) {
  std::lock_guard<std::mutex> lock(g_mutex);
  g.velocityExplosionThreshold = threshold;
}

}  // namespace Packets
