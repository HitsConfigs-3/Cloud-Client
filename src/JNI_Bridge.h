#pragma once
#include <jni.h>
#include <string>
#include <vector>

// Puente JNI con la JVM de Minecraft.
//
// Minecraft Java corre en javaw.exe. La DLL inyectada debe:
//   1. Conseguir JavaVM* via JNI_GetCreatedJavaVMs
//   2. AttachCurrentThread para obtener JNIEnv*
//   3. Buscar clases/campos de Minecraft (version-dependiente)
//
// IMPORTANTE 1.8.9 (la version mas usada para PvP):
//   - En entorno MCP/Forge las clases son net.minecraft.client.Minecraft, etc.
//   - En vanilla oficial van ofuscadas (ave, aqu, etc.).
// Este puente intenta ambas y si falla devuelve false: los modulos
// que dependen de JNI se desactivan solos sin crashear, y Autoclicker
// sigue funcionando (no necesita JNI).
namespace JNI {

// Llama una vez desde el hilo principal del client.
bool Attach();
void Detach();

JavaVM* VM();
JNIEnv* Env();

// true si conseguimos enganchar a Minecraft (clase principal encontrada).
bool IsMinecraftFound();

// --- Compatibilidad Lunar Client (1.8.9 vanilla) ---
// Detecta si la JVM objetivo es Lunar (classpath/propiedades con "lunar").
// No cambia el flujo vanilla: solo selecciona el ClassLoader correcto y
// amplía los candidatos de clase/método. Si un mapping no resuelve, el
// módulo se desactiva solo (fail-open), nunca crashea.
bool IsLunar();
const char* LunarDetail();

// Intenta resolver mappings para la version actual. Llamar tras Attach.
bool ResolveMappings();

// --- Lecturas de alto nivel (todas null-safe, devuelven false si no disponible) ---
// Posicion y rotacion del jugador local.
bool GetLocalPlayer(double& x, double& y, double& z, float& yaw, float& pitch);

// Detecta si hay una interfaz abierta en Minecraft (inventario, chat, cofre, etc.)
bool IsInGui();

// Obtiene el contador hurtTime del jugador local (ticks desde el ultimo dano recibido)
int GetHurtTime();

// Factor de movimiento a pie (EntityLivingBase.landMovementFactor, ~0.1). Es el
// `speed` que el juego pasa a moveFlying; lo usa FastAccel. <0 si no resuelve.
float GetLandMovementFactor();

// ticksExisted del jugador local (contador de TICK del juego; -1 si no resuelve).
// Los modulos que editan motion necesitan aplicarlo UNA vez por tick: el hilo de
// modulos corre a ~500 Hz, asi que un contador por iteracion multiplica la
// edicion por ~10 dentro del mismo tick (velocidad imposible -> checks de
// prediccion tipo Simulation/AntiKB).
int GetLocalTicks();

// --- JumpReset (spec JAR) ---
// Atacante real (player.getAITarget) + estado: ticksExisted/hurtTime/entityId,
// getLastAttackerTime, distancia 3D, si golpea (swing), si lleva espada/hacha,
// si esprinta y si bloquea. false si no hay jugador local resoluble.
bool GetAttackInfo(int& ticksExisted, int& selfId, int& hurtTime, int& lastAttackerTime,
                   bool& hasAttacker, bool& attackerIsPlayer, double& dist3,
                   bool& attackerSwinging, bool& attackerHurtRecent,
                   bool& attackerWeapon, bool& attackerSprinting, bool& attackerBlocking);

// Entidad enemiga mas cercana dentro de rango y FOV. Devuelve su posicion y si es valida.
bool GetBestTarget(double& ex, double& ey, double& ez, float maxRange = 6.0f, float maxFov = 90.0f);

// --- Render 3D (Chams) ---
// Vuelve a invocar el renderer del JUEGO (RenderManager.renderEntityStatic) para
// cada jugador en rango. El JAR (visual.Chams) hace lo mismo desde
// `RenderPlayerEvent$Pre/Post`: activa GL_POLYGON_OFFSET_FILL con
// glPolygonOffset(1.0f, -1000000.0f) para que el modelo -con SU textura y SU
// iluminacion- se dibuje por delante del depth del mundo, o sea visible a traves
// de cualquier bloque. El estado GL lo pone el llamante (Hooks: pase 3D), aqui
// solo se re-renderiza. `includeInvisible` = opcion "Show invis" del modulo.
bool RenderPlayerModels(float maxRange, bool includeInvisible);
// Timer.renderPartialTicks del juego (interpolacion del frame): lo necesita el
// re-render de modelos y los efectos de mundo.
bool GetRenderPartialTicks(float& partialTicks);
// Deja las matrices de PROYECCION y MODELVIEW del mundo como las tiene el juego
// en su frame (llama al setupCameraTransform del EntityRenderer) y refresca el
// viewerPos del RenderManager con la posicion interpolada de la camara. Es el
// estado que necesitan los pases 3D propios (Chams, Explosions).
bool SetupCameraTransform(float partialTicks);
// FOV de la camara: gameSettings.fovSetting (field_74334_X).
bool GetFov(float& fov);
bool SetFov(float fov);
// NoBob: pone cameraYaw y prevCameraYaw del jugador a 0 (el balanceo de vista
// usa esos acumuladores en EntityRenderer.setupViewBobbing).
bool ZeroCameraBob();
// HurtCam/NoHurtCam (spec JAR visual.HurtCam): player.hurtTime = 0 y, con
// noDeathCam, player.deathTime = 0 mientras sea > 0.
bool ZeroHurtTimes(bool noDeathCam);
// Ambience (spec JAR visual.Ambience): hora del mundo y clima del WorldInfo.
bool SetWorldTime(long long timeTicks);
bool SetWeather(bool rain, bool thunder);
// FullBright (spec JAR visual.FullBright): gamma del GameSettings (modo Gamma)
// y vision nocturna (modo Potion, id 16).
bool GetGamma(float& gamma);
bool SetGamma(float gamma);
bool AddNightVision(bool visible);
bool RemoveNightVision();

// --- Visual lote 4 (ESP) ---
// Datos de un jugador para los ESP (los rellena GetEspPlayers).
struct EspPlayerInfo {
  double x, y, z;                 // posicion de los pies
  double dist;                    // distancia al jugador local
  float minX, minY, minZ;         // caja AABB
  float maxX, maxY, maxZ;
  float hp, maxHp, absorb;
  int hurtTime;
  float yaw;                      // rotationYaw (mira/techo): direccion de la cabeza
  float bodyYaw;                  // renderYawOffset: direccion del CUERPO (esprintar/tal)
  int skinTex;                    // id GL de la textura de skin (0 = sin resolver)
  bool invisible;
  bool visible;                   // canEntityBeSeen (para "Only Visible" / tracers)
  bool dead;
  bool bot;                       // fuera de la tab-list (Vape Chams "Hide Bots")
  bool friendly;                  // mismo equipo de scoreboard (isOnSameTeam)
  bool hasStrength;               // Potion.damageBoost activa (Vape 4.21 NameTags)
  bool hasSpeed;                  // Potion.moveSpeed activa (Vape 4.21 NameTags)
  bool hasRegen;                  // Potion.regeneration activa (Vape 4.21 NameTags)
  char heldItem[32];              // Nombre del item en mano (Vape 4.21 NameTags)
  // Armadura (para NameTags: Armor / Durability). armorDur[i] = 0..1 de durabilidad,
  // -1 si no hay pieza. Orden vanilla: 0=casco, 1=pecho, 2=piernas, 3=botas.
  float armorDur[4];
  // Nametags Cloud Client: tipo + encantamientos para iconos Webisso.
  // armorKind[i] = unlocalized corto ("diamond_helmet", "iron_chestplate", "" si vacio).
  // armorProt[i] = Protection 0..4 (0 = sin proteccion).
  // heldKind = unlocalized corto del objeto en mano ("diamond_sword", "bow", ...).
  // heldSharp = Filo/Sharpness 0..5 (0 = sin filo o no espada).
  char armorKind[4][24];
  int armorProt[4];
  // Color RGB del tinte si la pieza es cuero teñido, -1 si no (se lee del juego:
  // cubre TODOS los colores sin vender un PNG por color).
  int armorColor[4];
  int armorCount[4];              // tamano del stack por pieza (1 = sin contador)
  int heldCount;                  // tamano del stack en mano (x64, x6...)
  char heldKind[24];
  int heldSharp;
  int itemId;                     // Item.getIdFromItem (Weapons/extra items)
  bool isAxe;                     // ItemAxe (Weapons: axes)
  int enchSharp;                  // Sharpness level (0 = none)
  int enchKnockback;              // Knockback level (0 = none)
  int enchFireAspect;             // Fire Aspect level (0 = none)
  // Metadata del stack en mano (color de lana/bloque en 1.8), -1 si no se leyo.
  // heldIsBlock distingue p.ej. lana ("cloth" bloque) de armadura de cuero.
  int heldMeta;
  bool heldIsBlock;
  int heldColor;
  char name[32];                  // getName (sin colores)
  char displayName[64];           // getDisplayName().getFormattedText() sin §
};
// Rellena `out` con los jugadores en rango (con invisibles si el flag es true) y
// devuelve cuantos escribio (<= maxOut). false si no hay mundo/jugador local.
// `withArmor` = true lee tambien el inventario de armadura (NameTags); PlayerESP/
// Tracers lo dejan en false para no pagar el coste.
// `includeSelf` = true incluye al jugador local (Name Tags con show_own_name_tag
// en tercera persona); el resto de ESP nunca lo quieren.
bool GetEspPlayers(EspPlayerInfo* out, int maxOut, float maxRange, bool includeInvisible,
                   bool withArmor = false, bool includeSelf = false);

// NameTags: oculta la etiqueta de nombre VANILLA de los jugadores del mundo.
// El JAR lo hace en su render3d de Mode2 con `entityPlayer.func_174805_g(false)`
// (Entity.setCustomNameVisible). Sin esto se ven las DOS etiquetas superpuestas.
bool SetVanillaNameTagsHidden(bool hidden);

// Tile entities para ChestESP/SignESP. kind: 1=cofre, 2=hopper, 3=dispensador/
// dropper, 4=cartel.
struct EspTileInfo {
  double x, y, z, dist;
  float minX, minY, minZ, maxX, maxY, maxZ;
  int kind;                        // 1 cofre, 2 tolva, 3 dispensador/dropper,
                                   // 4 cartel, 5 cofre de ender, 6 cofre trampa,
                                   // 7 beacon
  char lines[4][24];              // carteles (kind 4): texto sin formato
};
// Rellena `out` con las tile entities en rango (hasta maxOut).
bool GetEspTileEntities(EspTileInfo* out, int maxOut, float maxRange);

// Bloques sueltos (camas de BedESP: en 1.8 BlockBed NO es tile entity).
struct EspBlockInfo {
  int x, y, z;
  double dist;
};
// Escanea el cubo de `range` bloques alrededor del jugador (y +-5) buscando camas.
bool FindBedBlocks(float range, int maxOut, EspBlockInfo* out);

// Block ESP: escanea bloques de mineral (BlockOre) y obsidiana en el cubo de
// `range` alrededor del jugador, entre y-yDown y y+yUp. `kind`: 1 diamante,
// 2 oro, 3 hierro, 4 carbon, 5 esmeralda, 6 redstone, 7 lapis, 8 cuarzo,
// 9 obsidiana, 0 desconocido. Devuelve el numero de bloques escritos.
struct OreBlockInfo {
  int x, y, z;
  double dist;
  int kind;
};
int FindOreBlocks(float range, int maxOut, OreBlockInfo* out, int yDown, int yUp);

// --- Lote 4g: KillEffect (spec JAR visual.KillEffect) ----------------------
// El JAR guarda el EntityLivingBase bajo la mira (mc.objectMouseOver.entityHit)
// y lanza el efecto cuando isDead() / getHealth() <= 0 / ya no esta en
// loadedEntityList. Aqui se identifica por entityId para no retener refs JNI.
int GetCrosshairLivingId();       // entityId del EntityLivingBase bajo la mira (0 = ninguno)
// Datos del EntityLivingBase con ese id (busca en `loadedEntityList`).
bool GetLivingById(int id, float& hp, bool& isDead, double& x, double& y, double& z);
// triggerEffect() del JAR: rayo (EntityLightningBolt + addWeatherEffect), sangre
// (BLOCK_CRACK de redstone x50), explosion (FLAME x15) y almas (PORTAL + ENCHANT) con sus sonidos.
bool SpawnKillEffect(double x, double y, double z, bool lightning, bool blood, bool explosion,
                     bool soul = false, int soulMode = 0, bool soulSound = true);

// --- Lote 4i: Trajectories / Explosions / ItemPhysics ----------------------
// Posicion de los ojos del jugador local (posX/Y/Z + getEyeHeight).
bool GetEyePosition(double& x, double& y, double& z);
// EntityLivingBase.getItemInUseDuration() (func_71052_bv): ticks usando el item.
int GetItemInUseCount();
// El bloque en esa posicion (BlockPos(double,double,double) = floor) es aire.
bool IsAirAtBlock(double x, double y, double z);
// ItemPhysics: `hoverStart` (field_70290_d) de cada EntityItem, con la tasa
// aleatoria por entidad del JAR ((r1*2-1) * (0.02 + r2*0.06) * spinSpeed).
bool UpdateItemPhysics(float spinSpeed);
void ResetItemPhysics();

// --- Lote 4j: NoHurtCam / BedPlates ----------------------------------------
// NoHurtCam del JAR: solo si `hurtTime > 0` pone hurtTime = 0 y, con Remove flash,
// tambien `maxHurtTime` (field_70738_aO), que es lo que dibuja el flash rojo.
bool ZeroHurtOnDamage(bool removeFlash);
// Info de un bloque para BedPlates: nombre sin ofuscar (getUnlocalizedName),
// metadata (getMetaFromState) y si es aire.
struct BlockInfo {
  bool air = true;
  int meta = 0;
  bool valid = false;
  char name[64] = { 0 };
};
bool GetBlockInfoAt(int x, int y, int z, BlockInfo& out);
// Aplica `hoverStart` con la tasa del JAR sobre los items del suelo.

// --- Visual lote 3 (HUD) ---
// FPS que muestra el juego (Minecraft.debugFPS).
bool GetFps(int& fps);
// Nombre del bioma en la posicion del jugador (world.getBiomeGenForCoords).
bool GetBiomeName(std::string& name);

// Entidades para MobESP/ItemESP/Chams. kind: 0=jugador, 1=hostil, 2=pasivo,
// 3=item, 5=TNT, 6=soporte de armadura, 7=proyectil (flecha, bola de nieve,
// huevo, perla de ender, ...), 8=bola de fuego.
struct EspEntityInfo {
  double x, y, z, dist;
  float minX, minY, minZ, maxX, maxY, maxZ;
  int kind;
  bool invisible;
  int fuse;                       // TNT (kind 5): mecha en ticks
  // Luz del mundo en la entidad (Entity.getBrightness, 0..1). 1.0 = sin lectura
  // del mapping (fail-open): el Chams pinta a brillo maximo, nunca a negro.
  float brightness = 1.0f;
  // rotationYaw / renderYawOffset: orientacion de la cabeza y del CUERPO. La
  // silueta del Chams gira las partes del jugador con bodyYaw.
  float yaw = 0.0f, bodyYaw = 0.0f;
  // canEntityBeSeen (linea de vision real). Solo se rellena si el llamante pide
  // `withVisibility` (cuesta un raycast por entidad).
  bool visible = false;
  // Solo EntityItem (kind 3): cantidad e id del item para "Show count" del
  // Item ESP (Slinky agrupa pilas cercanas del mismo item).
  int itemCount = 0;
  int itemId = 0;
};
// Rellena `out` con mobs/items/jugadores en rango (hasta maxOut).
// `withVisibility` = true anade canEntityBeSeen por entidad: lo pide el Chams
// para distinguir objetivo ocluido (silueta solida) de objetivo a la vista.
// `withItemMeta` = true lee stackSize/id de los EntityItem (solo Item ESP con
// "Show count"; evita ese coste en el resto de llamantes).
bool GetEspEntities(EspEntityInfo* out, int maxOut, float maxRange, bool includeInvisible,
                    bool withVisibility = false, bool withItemMeta = false);

// Rueda del raton acumulada (LWJGL Mouse.getDWheel, que la consume: el juego ya
// no cambia de slot de hotbar mientras se hace zoom, como el JAR al cancelar el
// evento). Devuelve false si no hay rueda este paso.
bool ConsumeMouseWheel(int& dwheel);

// --- AimAssist (spec JAR) ---
// getEnemy del JAR, pero con el "Target Mode" de Vape 4.21:
//   targetMode 0 = Distance  (el mas cercano en 3D)
//   targetMode 1 = Yaw       (el de MENOR |fov|: comportamiento historico del JAR)
//   targetMode 2 = Health    (el de menos vida)
//   targetMode 3 = Armor     (el de menos armadura)
//   targetMode 4 = Threat    (prioriza quien te apunta / lleva arma / te encara)
// `lockedId` (entityId, 0 = ninguno) mantiene el objetivo fijado mientras siga
// dentro de distancia/angulo: es el "Require mouse down" de Vape 4.21 (el primer
// objetivo encontrado se queda enfocado hasta soltar el raton). `outId` devuelve
// el entityId elegido para poder fijarlo en la llamada siguiente.
// Devuelve ademas la caja AABB ya transformada como el JAR
// (expand(-0.05,-0.9,-0.1).offset(0,0.405,0)), la posicion del enemigo, su
// altura de ojos, si es el entityHit del objectMouseOver (Aim while on target)
// y el fov FIRMADO (wrap(yawJugador - yawAlEnemigo)).
bool GetAimTargetBox(float distance, float maxAngle, bool throughBlock, bool ignoreTeammates,
                     float& minX, float& minY, float& minZ,
                     float& maxX, float& maxY, float& maxZ,
                     double& ex, double& ey, double& ez, float& eyeHeight,
                     bool& mouseOver, float& fov, int targetMode = 1,
                     int lockedId = 0, int* outId = nullptr,
                     bool ignoreInvisible = false, bool ignoreBots = false);
// Progreso de swing del jugador enemigo mas cercano dentro de rango y angulo
// (Vape 4.21 BlockHit > Mode "Predict": golpear por adelantado cuando el rival
// YA ha empezado a atacar). `progress`: 0 = no esta golpeando, 1..6 = swing en
// curso (isSwingInProgress / swingProgressInt de EntityLivingBase). Devuelve
// false si no hay ningun jugador en rango/angulo.
bool GetTargetSwing(float maxRange, float maxAngle, int& progress);
// MouseHelper.deltaX/deltaY del tick (Strafe increase del JAR).
bool GetMouseDelta(int& dx, int& dy);

// Aplica Reach editando el campo de distancia de ataque si el mapping existe.
bool ApplyReach(float distance);

// Aplica Velocity escalando motionX/Z del jugador. Solo se ejecuta si onlyHurt es false o hurtTime > 0.
bool ApplyVelocity(float horizontalPct, float verticalPct, float chance = 100.0f, bool onlyHurt = true);

// Modifica rightClickDelayTimer para FastPlace (colocacion ultra rapida de bloques)
bool SetRightClickDelay(int delayTicks);

// Detecta si la mira del jugador esta sobre una entidad valida (para Triggerbot)
bool IsLookingAtEntity();
// rotationYaw (yaw del cuerpo) de la entidad en la mira (objectMouseOver.entityHit).
// false si no hay entidad. Lo usa KnockbackDisplace "require_facing_away".
bool GetLookedEntityYaw(float& yaw);
// Ghost Hand: clasifica la entidad en la mira. `isPlayer` = EntityOtherPlayerMP
// (jugador remoto, excluye al propio jugador), con `bot` (fuera de la tab-list) y
// `friendly` (mismo equipo) cuando es jugador. Devuelve false si no hay entidad.
bool GetLookedEntityFlags(bool& isPlayer, bool& bot, bool& friendly);

// Detecta si la mira esta sobre un BLOQUE alcanzable (objectMouseOver.typeOfHit
// == BLOCK). Solo el tipo: no lee posicion ni nombre del bloque. Lo usa el
// autoclicker para "Break Blocks" (ver el comentario del .cpp).
bool IsLookingAtBlock();

// Control de captura de raton en Minecraft/LWJGL
bool SetMouseGrabbed(bool grabbed);
bool IsMouseGrabbed();
// Congela la camara en el ORIGEN: con freeze=true, Mouse.getDX()/getDY()
// devuelven SIEMPRE 0 (override nativo via RegisterNatives), sin importar
// el orden en que LWJGL acumule los deltas o cuando lea Minecraft.
bool SetMouseFrozen(bool freeze);
// Consume los deltas acumulados (getDX/getDY) para que la camara no se mueva
// mientras el menu esta abierto. Llamar periodicamente con menuOpen=true.
bool DrainMouseDeltas();

// Establece rotacion (yaw, pitch) del jugador local
bool SetPlayerAngles(float yaw, float pitch);

// FreeLook (Slinky): cambia GameSettings.thirdPersonView (0/1/2).
bool SetThirdPersonView(int view);
// FreeLook (Slinky): fija renderYawOffset / rotationYawHead para congelar el
// modelo del cuerpo mientras la camara sigue al raton.
bool SetBodyAngles(float bodyYaw, float headYaw);

// FreeLook (Slinky): camara independiente del cuerpo. Usa una entidad dummy
// como Minecraft.renderViewEntity; el cuerpo conserva su rotacion y por tanto
// los paquetes al servidor no cambian. Begin crea y activa el dummy; Update
// sincroniza posicion/rotacion de la camara; End restaura la vista original.
bool BeginFreeLookCamera();
bool UpdateFreeLookCamera(float yaw, float pitch);
void EndFreeLookCamera();
// Captura de deltas del raton: getDX/getDY devuelven 0 a Minecraft y los
// deltas reales se acumulan para Free Look. Tiene menos prioridad que el
// congelado del menu (SetMouseFrozen).
bool SetMouseCapture(bool capture);
bool ConsumeMouseDelta(int& dx, int& dy);

// Velocidad de tick / timer de Minecraft
bool SetTimerSpeed(float speed);

// Manipulacion de aceleracion y movimiento
bool SetMotion(double mx, double my, double mz);
bool GetMotion(double& mx, double& my, double& mz);

// Estado de fisica y movimiento
bool IsOnGround();
bool IsSprinting();
bool SetSprinting(bool sprint);
bool IsSneaking();
bool SetSneaking(bool sneak);
double GetFallDistance();

// Hotbar e inventario
int GetCurrentItemIndex();
bool SetCurrentItemIndex(int slot);

// Acciones e items
bool SwingItem();
// Swing SIN paquete (C0A): solo la animacion del cliente. Para los golpes que el
// modulo CANCELA o para efectos puramente visuales. Ver el comentario del .cpp:
// llamar a SwingItem() desde el hilo de modulos envia un C0A fuera del orden del
// tick y Grim lo marca con el check "Post" ("failed Post animation v1.8").
bool SwingItemVisual();
bool IsHoldingWeapon();
// Arma estricta (ItemSword/ItemAxe, sin fallback): AimAssist "Weapon only".
bool IsHoldingSwordAxe();
bool IsHoldingSword();
bool IsHoldingFood();
bool IsHoldingPotion();
bool IsHoldingBlock();
bool IsHoldingTool();
// Que tipo de item hay en la mano (arma / herramienta / bloque). Misma
// lectura para las tres preguntas: evita triple reflexion por tick.
void GetHeldKind(bool& weapon, bool& tool, bool& block);

// --- Combate directo (Forge/MCP: clases deobfuscadas; en vanilla ofuscado
// devuelven false sin tocar nada) ---
// Golpea a la entidad mas cercana al punto (x,y,z) dentro de maxDist usando
// PlayerControllerMP.attackEntity: registra el golpe aunque la mira vanilla
// (limitada a 3.0 m) no lo alcance. Base de Reach, KillAura, Piercing y
// AntiFireball.
bool AttackEntityAt(double x, double y, double z, float maxDist);
// Golpea a TODAS las entidades vivas en rango (jugadores + criaturas).
// mode 0=HurtTime (omite objetivos en cooldown profundo), 1=Health (los de
// menos vida primero). ignoreBots omite muertos/invisibles, ignoreFriends
// omite companeros de scoreboard (best-effort, fail-open). Devuelve a
// cuantos golpeo, -1 si el mapping no esta disponible.
int AttackNearby(float range, int mode, bool ignoreBots, bool ignoreFriends,
                 bool includeNonPlayers = true);
// hurtTime del jugador enemigo mas cercano (para HitSelect/SprintReset).
// false si no hay objetivo en rango.
bool GetTargetHurtTime(float maxRange, int& hurt);
// Proyectil (bola de fuego, calavera, arrojadizo) mas cercano en rango y FOV.
bool GetBestProjectile(double& x, double& y, double& z, float maxRange, float maxFov);

enum class ProjectileType {
  Unknown = 0,
  Arrow,
  Fireball,
  EnderPearl,
  Throwable
};

struct ProjectileEntity {
  double x = 0.0, y = 0.0, z = 0.0;
  double prevX = 0.0, prevY = 0.0, prevZ = 0.0;
  double motionX = 0.0, motionY = 0.0, motionZ = 0.0;
  ProjectileType type = ProjectileType::Unknown;
  float distance = 0.0f;
  bool isThreat = false;
};

// Obtiene todos los proyectiles en vuelo en rango (para el radar Indicators)
bool GetProjectiles(std::vector<ProjectileEntity>& outList, float maxRange);
// Expande width/height de entidades cercanas (Hitboxes). mode 0=enemigos
// (0.6+H, 1.8+V), 2=Self (encoge la propia). includeMobs suma criaturas.
// Guarda las medidas originales por entityId y RestoreHitboxes las devuelve
// (no asume 0.6/1.8 por si el servidor ya las tocaba).
bool ApplyHitboxExpand(float hExpand, float vExpand, int mode, bool includeMobs);
bool RestoreHitboxes();
// Anula objectMouseOver.entityHit del tick (GhostHand: el juego pica el
// bloque que hay detras en vez de golpear a la entidad de delante).
bool SuppressEntityHit();
// true si el PlayerController esta rompiendo un bloque ahora mismo.
bool IsHittingBlock();
// Slots del hotbar (0-8, -1 si no hay): arma (espada/hacha) y material de
// quemado (cubo de lava / mechero / carga ignea). method: 0=solo lava,
// 1=solo fuego, 2=ambos (lava primero).
int FindHotbarWeapon();
int FindHotbarWeaponExcluding(int excludeSlot);
int FindBurnSlot(int method);
// Arma con mejor encantamiento para el golpe (Knockback > Fire Aspect >
// Sharpness; a igual tipo, mayor nivel). -1 si no hay candidata.
int FindHotbarEnchanted();
// Arco en el hotbar (AimBot Auto Shoot). -1 si no hay.
int FindHotbarBow();
// Estado fisico del jugador local (HitSelect: los criticos exigen no estar en
// agua ni en escalera, como el test vanilla).
bool IsInWater();
bool IsOnLadder();
// isCollidedHorizontally (field_70123_F): FastLadder solo empuja con pared.
bool IsCollidedHorizontally();
// Lava: el JAR lo usa como gate de FastStop (isInLava()).
bool IsInLava();
// entityCollisionReduction (float 0..1): frenado que aplica el juego cuando otra
// entidad te empuja. AntiPush del JAR la sube (0.5 / 1.0 con Max Power) y al
// apagar deja el valor original.
bool GetEntityCollisionReduction(float& value);
bool SetEntityCollisionReduction(float value);
// true si el jugador enemigo mas cercano ya esta ardiendo (AutoBurn no
// gasta un segundo item en el).
bool GetTargetBurning(float maxRange, bool& burning);
// --- Capa de red (sin handlers nuevos en el pipeline: invisible a los
// channel-checks de Grim) ---
// Congela (hold=true) o reanuda la LECTURA entrante de TCP via
// ChannelConfig.setAutoRead: el servidor deja de actualizarte (posiciones,
// velocidad, animaciones) hasta liberar. Base de Velocity Delay y del
// BackTrack real. Con contador interno: varios modulos pueden retener a la
// vez y solo se libera al soltar todos. ResetIncomingHold libera todo (eject).
bool SetIncomingHeld(bool hold);
void ResetIncomingHold();
// --- Motor de paquetes (interceptacion real del pipeline Netty) ---
// Instala/retira CloudClientPacketHandler (clon de PacketPipeline de SlinkyFX)
// antes de "packet_handler". Los modulos publican su estado en PacketEngine.
// Falla abierto: si algo no resuelve, no toca el pipeline.
bool EnsurePacketHandler();
void RemovePacketHandler();
// --- Camara para proyeccion 3D->2D (overlay) ---
bool GetDisplaySize(int& w, int& h); // Display LWJGL (siempre fiable)
float GetFov();                      // fovSetting vertical (70 si no resuelve)

// --- Camara REAL del frame (la que usa el juego para dibujar el mundo) ------
// Es distinta de la de arriba en las TRES cosas que hacian que el Chams/los ESP
// no quedaran pegados al modelo:
//   * ojo = render view entity INTERPOLADO con partialTicks (lastTickPos -> pos,
//     la formula de RenderManager) + getEyeHeight, y en tercera persona 4 bloques
//     por detras del ojo (el juego hace ademas un raycast para no meterse en la
//     pared: esa parte no se replica aqui, la via exacta es la captura de
//     matrices GL de Render/Hooks.h);
//   * yaw/pitch del frame (no del tick);
//   * fov = EntityRenderer.getFovModifier(partialTicks, true), que es el FOV con
//     el que el juego construye la proyeccion: incluye esprint, arco tensado,
//     camara suave y el ZOOM de OptiFine/Lunar. NINGUNO de esos escribe
//     `fovSetting`, y usar el slider era la causa de que el Chams se saliera de
//     los jugadores al hacer zoom.
struct ViewCamera {
  double x, y, z;        // ojo interpolado (grados MC, mundo)
  float yaw, pitch;      // grados MC
  float fov;             // vertical, grados (del juego; respaldo fovSetting)
  float partialTicks;    // Timer.renderPartialTicks del frame
  int thirdPersonView;   // 0/1/2 (GameSettings.thirdPersonView)
  bool fovFromGame;      // el FOV sale del metodo del juego, no del slider
};
// false solo si no hay jugador/mundo resoluble (el llamante cae a GetLocalPlayer).
bool GetViewCamera(ViewCamera& cam);
// --- Envio de paquetes (construir + addToSendQueue; sin interceptar nada) ---
// Hace visibles al servidor los cambios de slot por campo (C09), el bloqueo
// Grim (setItemInUse + C09), la liberacion (C07), los criticos silenciosos
// (doble C04) y el disparo de arco a plena carga (stopUsingItem). Todo
// MCP/SRG (Forge); en vanilla ofuscado devuelven false.
bool SendHeldChange(int slot);   // C09PacketHeldItemChange
bool SetItemInUse(int useTicks); // EntityPlayerSP.setItemInUse(hand, ticks)
bool ClearItemInUse();           // playerController...clearItemInUse
bool SendReleaseUse();           // C07 RELEASE_USE_ITEM
// C08PacketPlayerBlockPlacement(ItemStack): el paquete que manda el cliente
// vanilla al EMPEZAR a usar un item (PlayerControllerMP.sendUseItem). Se envia
// SOLO al servidor: el estado del cliente no se toca, asi que el juego no genera
// el C07 de liberacion y el servidor queda "bloqueado" hasta que lo cerremos
// nosotros con SendReleaseUse(). Es la base del modo Lag de BlockHitV3 (el
// mecanismo del Vape 4.21: su BlockHit cancela el C07 saliente).
bool SendUseItemBlock();
bool SendCritPackets();          // C04(y+0.0625) + C04(y) en el sitio
bool StopUsingItem();            // playerController.onStoppedUsingItem
bool GetBowCharge(int& ticks);   // ticks de tensado del arco en mano (-1 no)
// --- Teclas de movimiento (WTap/STap reales: sueltan/pulsan la tecla, no el
// flag de sprint). down=false restaura al estado fisico del teclado.
bool SetForwardKey(bool down);
bool SetBackKey(bool down);
// Laterales (InvMove las necesita para moverse con un menu abierto).
bool SetLeftKey(bool down);
bool SetRightKey(bool down);
// Tecla de salto (TerrainSpeed la suelta como el JAR en su rama Watchdog).
bool SetJumpKey(bool down);
// Teletransporte del jugador (Blink "Teleport on disable"): escribe posX/Y/Z
// (y las previas, para que no haya interpolacion visual).
bool SetPlayerPosition(double x, double y, double z);
// true si el bloque en la celda es instancia de la clase dada (por nombre
// binario, p.ej. "net/minecraft/block/BlockStairs"): TerrainSpeed en
// escaleras/losas con la misma comprobacion que el JAR.
bool IsBlockInstanceAt(int x, int y, int z, const char* className);
// Tecla SNEAK real (keyBindSneak + KeyBinding.setKeyBindState, como el JAR):
// atraviesa movementInput -> fisica de sigilo + paquetes C0B al servidor.
// setSneaking(Z) solo NO sirve (solo voltea el flag visual del cliente: sin
// C0B, sin freno 0.3x real y el servidor no te ve agachado). Al soltar,
// restaura al estado fisico del teclado (estilo JAR).
bool SetSneakKey(bool down);
// --- MOVEMENT (spec JAR net.enterprise.client.module.movement) --------------
// Tecla SPRINT real (KeyBinding.setKeyBindState sobre keyBindSprint): es como el
// JAR hace el auto-sprint (Sprint) y el re-armado de KeepSprint/SprintReset.
bool SetSprintKey(bool down);
// Tecla de USO real (KeyBinding.setKeyBindState sobre keyBindUseItem): la usa
// NoUseDelay para soltar el boton derecho un tick y reiniciar el item en uso.
bool SetUseKey(bool down);
// Estado FISICO de una tecla BINDEADA (LWJGL Keyboard.isKeyDown del keyCode):
// 1 pulsada, 0 suelta, -1 sin resolver. Para restaurar al soltar.
int BoundKeyPhysicalState(const char* mcpField, const char* srgField);
// Nivel de comida del jugador (player.getFoodStats().getFoodLevel(), 0-20).
// -1 = sin lectura (el llamador no debe vetar).
float GetFoodLevel();
// Entrada CRUDA de movimiento (movementInput.moveForward / moveStrafe).
bool GetMoveInput(float& forward, float& strafe);
// Altura de escalada del jugador (Entity.stepHeight) para el modulo Step.
bool GetStepHeight(float& height);
bool SetStepHeight(float height);
// Bloque "normal cube" (Block.isBlockNormalCube) en la celda dada: el Step del
// JAR solo sube si el bloque de enfrente es cubo completo.
bool IsNormalCubeAt(int x, int y, int z);
// Deslizamiento global del hielo (Block.slipperiness de Blocks.ice y, si
// packedIce, tambien Blocks.packed_ice). Restore devuelve el vanilla 0.98.
bool SetIceSlipperiness(float value, bool packedIce);
bool ResetIceSlipperiness();
// Estado EFECTIVO de la tecla sneak (pressed del KeyBinding: fisico + pulsos).
bool IsSneakKeyDown();
// Estado FISICO de la tecla bindeada a sneak vía LWJGL Keyboard.isKeyDown
// (respeta rebinds, como el JAR): 1 pulsada, 0 suelta, -1 sin resolver (el
// llamador usa GetAsyncKeyState como respaldo).
int SneakPhysicalState();
// Diagnóstico SafeWalk (qué vía resolvió cada pata; para cloudclient_safewalk.log):
// sneak: "no" (sin intentar) / "names" (MCP-SRG) / "shape" (ofuscado) /
// "fail"; edge: "scan" (mundo) / "math" (fallback) / "none".
const char* SneakHow();
const char* EdgeHow();
// Sonda currentScreen: CÓMO resolvió el campo ("mcp"/"notch"/"shape"/"none")
// y el nombre REAL en runtime de la clase del valor (sin mappings: revela el
// nombre Lunar/ofuscado tal cual). Si con la cruz visible dice non-null con
// una clase que no es pantalla, el campo es un falso positivo.
const char* ScreenHow();
const char* ScreenClass();
// --- Anti-aimcheck: delays de golpe vanilla por campo ---
bool ClearClickDelay(); // mc.leftClickCounter = 0 (NoHitDelay)
int GetLeftClickCounter(); // mc.leftClickCounter (NoHitDelay: guarda el modo 1)
bool ClearBlockDelay(); // playerController.blockHitDelay = 0
// blockHitDelay del playerController (FastMine).
bool GetBlockDelay(int& delay);
bool SetBlockDelay(int delay);
// Sensibilidad del raton y cuantizacion GCD (rotaciones a pasos de raton).
bool GetSensitivity(float& sens);
void SnapToGcd(float& yaw, float& pitch); // noop si no resuelve sens
// Progreso de swing 0..6 del objetivo (-1 si no hay o no resuelve).
int GetTargetSwing(float maxRange);
// true si la entidad cercana al punto esta en la tab-list (anti-bots real).
bool IsEntityTabListed(double x, double y, double z, float maxDist);
// Elimina bots client-side (no-tab o invisibles) en rango. Devuelve cuantos.
int RemoveBots(float range);
// Anti Bot (port de logic/utility/anti_bot.cpp): evalua la heuristica de bots
// una vez por tick de juego y alimenta el flag que consultan los modulos de
// combate. Slinky marcaba las entidades con el tag 2; aqui el resultado vive
// en el bridge.
void UpdateAntiBot(bool alwaysStationary, int invalidUuid, bool sleeping,
                   bool alwaysInvis, float minAge, bool invalidUsername);
// Limpia la tabla/el set de Anti Bot (al desactivar el modulo).
void ClearAntiBot();
// true si Anti Bot marco la entidad como bot.
bool IsAntiBotFlagged(jobject entity);
// Friends (port de logic/utility/friends.cpp): activa/desactiva la aplicacion
// de la lista sin borrarla, y alterna el jugador bajo la mira.
void SetFriendsActive(bool on);
int ToggleFriendUnderCrosshair();
// Sobrescribe el motion del objetivo (SuperKnockback) con el yaw dado.
bool WriteTargetKB(double x, double y, double z, float maxDist, float strength,
                   bool vertical, float srcYaw);
// Suma motionY al objetivo (KBBoost).
bool BoostTargetY(double x, double y, double z, float maxDist, float add);
// Entrada de movimiento (KeepRange/TargetStrafe). -1 = no tocar ese eje.
bool SetMoveForward(float v);
bool SetMoveStrafe(float v);
// Rafaga de C03 vacios (Regen).
bool BurstC03(int count);
// sendUseItem con el stack en mano (ThrowAura).
bool SendUseItem();
// Interactua con el primer cofre en la mira 0.5-4.5 m (GhostHand cofres).
bool InteractChest();
// C0B START/STOP_SPRINTING (SprintReset Packet).
bool SendSprintAction(bool start);
// true si hay item en uso (comida/pocion/arco/bloqueo).
bool IsUsingItem();
// Resetea la animacion de swing del jugador (DelayRemover visual).
bool ClearSwing();
// hurtTime + hurtResistantTime del enemigo mas cercano (taps por flanco).
bool GetTargetCombat(float maxRange, int& hurt, int& resistant);
// Estado del enemigo mas cercano para BlockHit: si esta bloqueando con espada,
// su yaw de cuerpo y si esta usando un item. false si no hay objetivo.
bool GetTargetInfo(float maxRange, bool& blocking, float& yaw, bool& usingItem);
// Seleccion de objetivo: 0=cercano, 1=crosshair, 2=menos vida.
bool SelectTarget(int mode, float range, float fov, bool onlyPlayers,
                  bool ignoreInvis, double& x, double& y, double& z);
// --- Inventario y estado (AutoArmor/AutoGap/BlockHit) ---
// Clic de ventana en el contenedor abierto (slot, boton, modo).
bool WindowClick(int slot, int button, int mode);
// Equipa la mejor armadura del inventario (1 pieza por llamada). delayMs
// limita el ritmo. onlyBetter omite laterales.
bool AutoEquipArmor(int delayMs, bool onlyBetter);
// Slot del hotbar con manzana dorada (-1 si no hay).
int FindGapSlot();
// Slot del hotbar con cana de pescar (-1 si no hay).
int FindRodSlot();
// Slot con bola de nieve o huevo (-1 si no hay).
int FindThrowableSlot();
// Slot del hotbar con mejor arma (dano base + Sharpness*1.25). -1 si no hay.
int FindBestWeaponSlot();
// Vida y vida maxima del jugador local.
bool GetLocalHealth(float& hp, float& maxHp);
// true si hay un companero de scoreboard cerca del punto.
bool IsTeammateNear(double x, double y, double z, float maxDist);
// true si el mejor objetivo en rango es companero (AimAssist/AutoWeapon).
bool IsBestTargetTeammate(float range);
// true si hay vacio cerca (columna de aire dy -5..0 en rango XZ).
bool IsNearEdge(float edgeRange);
// BORDE REAL DEL JAR (SafeWalk.playerOverAir del JAR): true si el bloque justo
// bajo los pies es aire -- world.isAirBlock(floor(x), floor(y-1), floor(z)).
// Es la prueba que distingue "estoy en la punta del puente" de "estoy en medio
// de un puente de 1 bloque" (donde el scan de 3x3 ve aire a los lados SIEMPRE).
// `ahead` > 0 mira tambien esa distancia (metros) en la direccion de MOVIMIENTO
// para adelantarse 2-3 ticks a velocidad de puenteo; 0 = solo bajo los pies.
bool IsOverAir(float ahead);
// Via que resolvio el ultimo IsOverAir: "isAirBlock" (JAR exacto), "material"
// (getBlockState -> Material.air, respaldo ofuscado) o "none".
const char* OverAirHow();

// Nombre del jugador local (best-effort por reflexion; vacio si el mapping de
// esta version no lo expone).
std::string GetLocalPlayerName();

// --- Snapshot de inventario/hotbar (AutoTool, filtros, pociones, cofres) ---
// Todo best-effort fail-open: si un mapping no resuelve, el campo queda en su
// valor neutro y la funcion que lo usa lo documenta.
struct ItemInfo {
  bool empty = true;
  int stackSize = 0;
  int damage = 0;       // desgaste actual (itemDamage)
  int maxDamage = 0;
  std::string name;     // unlocalizedName en minusculas ("tile.obsidian"...)
  std::string useAction;// "eat","drink","block","bow","none"
  bool isBlock = false, isSword = false, isTool = false;
  bool isFood = false, isBow = false, isRod = false;
  bool isPotion = false, isSkull = false;
  bool isAxe = false;
  int itemId = 0;
  int enchSharp = 0;
  int enchKnockback = 0;
  int enchFireAspect = 0;
  bool splash = false;  // pocion arrojadiza (meta & 16384)
};
bool GetHotbarItem(int slot, ItemInfo& out);   // slot 0-8 del inventario
bool GetMainInvItem(int slot, ItemInfo& out);  // slot 9-35 (mochila) del inventario
bool GetHeldItem(ItemInfo& out);               // slot actual en mano
// Mejor herramienta del hotbar contra el bloque en la mira (getStrVsBlock),
// vetando desgaste bajo minDurabilityPct. -1 si no hay candidata.
int GetBestToolSlot(float minDurabilityPct);
// Puntuacion getStrVsBlock de un slot contra el bloque en la mira.
float GetToolScoreVs(int slot);
// Bloque en la mira. Devuelve true si la mira se LEYO (haya bloque o no;
// isBlock dice si apunta a bloque). false = sin lectura (fail-open en los
// modulos: no vetar por lo que no se pudo leer, como el JAR).
bool GetTargetBlock(int& x, int& y, int& z, std::string& name, bool& isBlock);
// Cama (unlocalizedName contiene "bed") mas cercana en cubo de rango.
bool FindBedNear(float range, double& x, double& y, double& z);
// Rompe el bloque en la mira: clickBlock(pos, side) + swing.
bool ClickTargetBlock();
// Coloca un bloque en la celda (x,y,z) con el pipeline REAL de clic del juego
// (PlayerControllerMP.onPlayerRightClick contra un vecino solido). No depende
// de la mira vanilla: el llamante orienta al jugador y esta funcion le pide al
// juego que coloque apuntando al vecino correcto (como el PlacementFrame del
// JAR). Devuelve true en cuanto el juego acepta la colocacion. Base de Block In.
bool PlaceBlockAt(int x, int y, int z);
// --- Cofres / contenedores ---
// true si el contenedor abierto es un cofre; total = slots, first = primer
// slot con item (-1 si vacio).
bool GetChestInfo(int& totalSlots, int& firstFilled);
// Cierra la pantalla actual (displayGuiScreen(null)).
bool CloseCurrentScreen();
// --- Paquetes de estado (sin interceptar nada) ---
bool SendRespawnPacket();            // C16 PERFORM_RESPAWN (AutoRespawn)
bool ClearJumpTicks();               // jumpTicks = 0 (NoJumpDelay)
bool IsLocalDead();                  // flag isDead del jugador local
bool GetActivePotionIds(std::vector<int>& ids); // efectos activos (Potions)
bool ClearPotionEffect(int potionId);           // quita efecto (Potions)
bool SendGroundPacket(bool onGround);           // C06 con suelo falseado
bool SendStopDestroy();                         // C07 STOP sobre la mira
bool GetBlockDamage(float& dmg);                // curBlockDamageMP
bool SetBlockDamage(float dmg);
bool SendChatMessage(const std::string& text);  // avisos AntiVoid

// Ping en milisegundos del jugador local (-1 si no se puede leer: el nombre de
// los metodos cambia entre MCP, SRG y vanilla ofuscado).
int GetPingMs();

const char* StatusText();

} // namespace JNI
