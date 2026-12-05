#pragma once

// Packet policy engine.
//
// Cloud Client installs a Netty ChannelDuplexHandler (CloudClientPacketHandler) in
// the play pipeline, before the vanilla `packet_handler`, exactly where SlinkyFX
// installs its own PacketPipeline. The handler calls the native classify() for
// every inbound/outbound message and applies the returned verdict:
//
//   0 = pass (when nothing is queued) / queue behind held packets
//   1 = hold
//   2 = discard
//   3 = send now, bypassing the queue
//
// The module update thread only publishes state here; the actual per-packet
// decisions happen on the Netty thread inside Classify(). All state is guarded
// by one mutex, which is cheap at network rates and keeps the two threads from
// racing on the module flags.

namespace Packets {

enum Verdict : int {
  Pass = 0,
  Hold = 1,
  Discard = 2,
  Force = 3,
};

// Packet classes the engine needs to identify. Keep in sync with the
// resolution table in JNI_Bridge.cpp.
enum class Kind {
  Unknown = 0,
  S00,   // S00PacketKeepAlive
  S06,   // S06PacketUpdateHealth
  S08,   // S08PacketPlayerPosLook
  S12,   // S12PacketEntityVelocity
  S19,   // S19PacketEntityStatus
  S27,   // S27PacketExplosion
  S29,   // S29PacketSoundEffect
  S2A,   // S2APacketParticles
  C00,   // C00PacketKeepAlive
  C02,   // C02PacketUseEntity
  C03,   // C03PacketPlayer
  C07,   // C07PacketPlayerDigging
  C08,   // C08PacketPlayerBlockPlacement
  C0B,   // C0BPacketEntityAction
};

struct View {
  Kind kind = Kind::Unknown;
  bool outbound = false;
  long long ageMs = 0;
  int sequence = 0;
  int entityId = -1;   // S12/S19/C02/C0B (and any class exposing getEntityId)
  int itemId = -1;     // C08 stack item id (Item.getIdFromItem)
  int action = -1;     // C07 status / C0B action
  bool moving = false; // C03
  bool onGround = false;
  double x = 0.0, y = 0.0, z = 0.0;  // C03 position / S27 velocity
};

// Called from the Netty thread. Never blocks for long and never throws.
int Classify(const View& view);

// ---------------------------------------------------------------------------
// State published by the module update thread.
// ---------------------------------------------------------------------------
void Reset();

// Blink: direction 0 = In, 1 = Out, 2 = Both.
void SetBlink(bool enabled, int direction);

// Fake Lag. Call once per game tick with the settings and the local state.
// `hasWorld` = mc.theWorld != null, `inputReady` = the game has input focus
// (Slinky's ClientContext.inputReady), `lastAttackerTime` =
// EntityLivingBase.getLastAttackerTime.
void FakeLagTick(bool enabled, int mode, float inboundMs, float outboundMs,
                 bool realtimeDamage, bool hasWorld, bool inputReady,
                 int lastAttackerTime, bool holdingWeapon, bool requireIngame,
                 bool requireWeapon, bool requireAttack);

// No Item Release: discards the C07 RELEASE_USE_ITEM that would end a use.
void SetNoItemRelease(bool enabled, int mode);

// Ping Fix: keep-alives always bypass the hold queue.
void SetPingFix(bool enabled);

// Backtrack: hold the target's inbound movement for up to maxHoldMs.
void SetBacktrack(bool active, int targetEntityId, int ownEntityId,
                  long long maxHoldMs, bool stopOnVelocity);
bool BacktrackActive();

// Knockback Delay: hold inbound packets around our own velocity packet.
void SetKnockbackDelay(bool enabled, int ownEntityId, long long maxDelayMs,
                       bool allowed, bool inAir, bool realtimeDamage);

// Criticals packet mode: hold outbound packets around a falling hit. `armed`
// comes from the module tick; the falling/budget state is updated internally
// from moving C03 packets, exactly like Slinky.
void SetCriticals(bool enabled, bool armed, long long maxDelayMs);

// Timer Range: hold outbound packets while the timer is frozen.
void SetTimerRangeHold(bool hold);

// Knockback Displace: hold outbound packets while the silent rotation is hidden.
void SetDisplaceHold(bool hold);

// Lag Range: hold outbound packets while the target walks towards us.
// Call once per game tick while the window is valid, plus SetLagRangeTarget
// with the target position (Cloud Client uses the FOV-best target as an
// approximation of Slinky's last server position). `flushAttack` = the hit
// landed this tick (target hurtTime < 5), `flushSprint` = sprint reset armed.
void SetLagRange(bool active, long long maxDelayMs, bool flushAttack,
                 bool flushSprint);
void SetLagRangeTarget(double x, double y, double z);

// Velocity: observe our own S12 / S27 / S08 without modifying them.
void SetVelocityWatch(bool enabled, int ownEntityId);
bool ConsumeStrongKnockback();   // own S12 or a strong S27 explosion
bool ConsumeOwnVelocitySeen();   // S08 position/look packet
void SetVelocityExplosionThreshold(double threshold);

}  // namespace Packets
