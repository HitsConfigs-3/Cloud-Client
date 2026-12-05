#include "Util/I18n.h"
#pragma once
#include <cstddef>
#include <string>
#include <vector>

struct Settings {
  // GUI & Core
  bool menuOpen = false;
  int menuKey = 0xA1; // VK_RSHIFT por defecto (o VK_INSERT)
  int menuOpenMode = 0; // 0=toggle con una pulsacion, 1=abrir tras mantener 3s
  bool selfDestruct = false;
  float uiScale = 1.0f; // escala global de la interfaz
  bool uiAnimations = true; // transiciones suaves
  bool uiGlow = true; // halos y resplandores
  // MODO DE APARIENCIA (2026-09-27): el cliente NACE en oscuro; el usuario
  // cambia a claro con el Button Group (Theme Studio > Apariencia y Ajustes >
  // Interfaz). Un solo ajuste manda en todo el render: Visual::FromSettings lo
  // publica una vez por frame y Visual::Mode() traduce los colores del tema
  // oscuro a su pareja clara. No afecta a los colores del juego (HUD, ESP,
  // chams): esos son de mundo y se quedan como estan.
  bool themeDarkMode = true; // retrocompatibilidad: true = oscuro / negro, false = claro
  int themeMode = 1;         // 0 = Claro, 1 = Oscuro, 2 = Negro (OLED / Pitch Black)

  // Liquid Glass centralizado. Todas las superficies usan estos valores en
  // lugar de mantener transparencias y sombras dispersas por cada widget.
  float glassOpacity = 0.34f;
  float glassSaturation = 1.25f;
  float glassBorderOpacity = 0.16f;
  float glassShadowIntensity = 0.30f;

  // Visuals & HUD (Configuración del HUD)
  bool hudWatermark = true;
  bool hudArrayList = true;
  bool hudKeystrokes = true;
  bool hudInfo = true;
  bool hudToasts = true;
  // Dynamic Island (Notificaciones e isla superior)
  int notificationMode = 0;                  // 0 = Normal (toasts), 1 = Dynamic Island
  bool dynamicIslandAlwaysOn = false;         // Siempre visible como píldora superior
  bool dynamicIslandShowTime = true;          // Mostrar hora local
  bool dynamicIslandShowPing = true;          // Mostrar ping en ms
  bool dynamicIslandClockBold = false;        // Hora y ping en fuente bold
  bool dynamicIslandShowNotifications = true; // Mostrar notificaciones en la isla
  int dynamicIslandPanelStyle = 0;           // 0 = Modal centrado, 1 = Popover flotante
  bool dynamicIslandGlow = true;             // Resplandor exterior con el color del tema
  bool dynamicIslandSpringPop = true;        // Animación elástica ante nuevas notificaciones
  int dynamicIslandScale = 1;                // 0 = Compacto (85%), 1 = Normal (100%), 2 = Amplio (115%)
  std::string dynamicIslandCustomText = "Cloud Client"; // Texto personalizado en la Dynamic Island
  bool dynamicIslandShowCustomText = true;              // Mostrar texto en la píldora
  int dynamicIslandCategoryIcon = 1;                    // 0 = Estado (check/ban), 1 = Categoría de módulo
  int dynamicIslandSpinnerStyle = 0;                    // 0 = Barrido progresivo, 1 = Giro continuo
  bool dynamicIslandCompactMode = false;                // Compact notification mode: horizontal expansion only
  int dynamicIslandClockPingPlacement = 0;              // 0 = Inside island, 1 = Outside island (status bar style)
  // Modo T("Mover HUD") (navbar): con el menu abierto se pueden arrastrar las
  // placas del HUD con el raton; las posiciones persisten en la config.
  bool hudMovable = false;
  float hudWatermarkX = 14.0f, hudWatermarkY = 14.0f;
  float hudKsX = 18.0f, hudKsBottom = 120.0f;   // Y medido desde el borde inferior
  float hudAlX = 14.0f, hudAlY = 14.0f;         // arraylist anclado a la derecha
  // --- CLOUD MUSIC (reproductor del cliente, 2026-04-10) ---
  // El motor (MCI) vive en Util/Music; aqui queda lo PERSISTIBLE: como se
  // presenta la interfaz (widget flotante y su posicion, portada, letras,
  // controles), la integracion con la Dynamic Island y la cola.
  bool musicShowWidget = true;     // tarjeta flotante del reproductor en pantalla
  bool musicMovable = false;       // modo mover: arrastrarla con el menu abierto
  float musicWidgetX = -1.0f, musicWidgetY = -1.0f; // <0 = posicion automatica
  float musicWidgetGlow = 55.0f;   // 0-100 %: halo del acento en la tarjeta (slider)
  int  musicLyricFont = 0;         // letras: 0 Normal / 1 Bold / 2 Encabezados (Changa)
  float musicLyricGlow = 45.0f;    // 0-100 %: glow de la letra (slider)
  bool musicSourceOpen = true;     // dropdown "Fuente y conexion" desplegado
  bool musicTitleOnCover = true;   // titulo/artista dentro de la portada (modo original)
  bool musicCoverTextCentered = false; // texto sobre la portada: centrado abajo (o izq)
  bool musicAdaptiveColors = true; // glow/acentos del widget segun la portada
  bool musicLyricGlowWhite = true; // glow de letra: blanco (default) o color del tema
  bool musicLyricFollow = true;    // seguimiento karaoke: la linea se ilumina al cantar
  int  musicWidgetStyle = 0;       // tarjeta: 0 = original (vertical) / 1 = horizontal
  int  musicCoverSize = 1;         // 0 compacta / 1 normal / 2 grande
  bool musicShowCover = true;      // portada en la tarjeta
  bool musicShowTitle = true;      // titulo de la pista
  bool musicShowArtist = true;     // artista
  bool musicShowLyrics = true;     // letra (linea actual)
  int  musicLyricLines = 2;        // 1-3 lineas visibles
  bool musicShowProgress = true;   // barra de progreso
  bool musicShowTimes = true;      // tiempos 00:00 / 00:00
  bool musicShowControls = true;   // prev / play / next
  float musicVolume = 0.80f;       // volumen del reproductor (0-1)
  bool musicShuffle = false;       // reproduccion aleatoria
  int  musicRepeat = 1;            // 0 = off, 1 = toda la cola, 2 = una pista
  bool musicIslandEnabled = true;  // live activity en la Dynamic Island
  int  musicIslandStyle = 0;       // 0 = barras EQ, 1 = nota musical
  std::string musicLastDir;        // ultima carpeta usada en el selector
  // --- CLOUD MUSIC · FUENTE (Spotify, 2026-04-10) ---
  int  musicSource = 0;               // 0 = archivos locales, 1 = Spotify (Web API)
  std::string musicSpotifyClientId;   // Client ID de la app de Spotify del usuario
  std::string musicSpotifyRefreshEnc; // refresh token cifrado con DPAPI (Profile.cpp)
  bool musicSpotifyAutoOpen = true;   // abrir la app sola si no hay dispositivo activo
  // --- CLOUD MUSIC · Isla (2026-04-10) ---
  bool musicIslandCover = true;     // portada del album dentro de la capsula
  bool musicIslandShowTitle = true; // el texto de la isla = nombre de la cancion
  bool musicIslandProgress = true;  // barra de progreso al pie de la capsula
  bool musicIslandHideClock = true; // hora/ping salen de la isla mientras suena
  // --- Arraylist (HUD de modulos activos) — rediseno 2026-09-19 ---
  // Todo lo configurable del arraylist, en Ajustes > Arraylist. Sin vidrio.
  float alScale = 1.0f;        // 0.7 - 1.6: escala de toda la pila (texto y cajas)
  int   alOrder = 0;           // 0 anchura (silueta) 1 alfabetico 2 definicion 3 categoria
  int   alAlign = 0;           // 0 derecha 1 izquierda 2 justificada (todas igual de anchas)
  int   alStyle = 0;           // 0 placa solida 1 minimal (solo texto con sombra)
  float alOpacity = 0.86f;     // 0 - 1: opacidad de la placa
  float alRowH = 21.0f;        // alto de fila en px de diseno (antes de escala)
  float alGap = 2.0f;          // separacion entre filas
  float alMinW = 96.0f;        // ancho minimo de placa (justificada / uniforme)
  bool  alIcon = true;         // icono FA de la categoria a la izquierda
  bool  alAccentBar = true;    // barra de acento en el canto exterior
  bool  alThemeColors = true;  // icono + texto + placa tintados con el tema
  bool  alShadow = true;       // sombra proyectada
  bool  alBorder = true;       // outline + filo cenital
  bool  alCounter = true;      // cabecera con el contador de modulos activos
  bool  hudAlDetails = true;   // muestra el detalle/estado junto a cada modulo
  // Ids de los modulos OCULTOS en el arraylist, separados por '|' ("-" =
  // ninguno). Se cambia desde la subconfiguracion de cada modulo ("Mostrar en
  // el ArrayList") y persiste en cloudclient.cfg. Ver Util/ModuleList.h.
  std::string alHiddenModules = "-";
  bool espBox = false;

  // Theme Studio
  // El tono de marca de Cloud Client es el CELESTE CLARO del icono de la marca
  // (#87dbfb): es el acento por defecto desde el rebrand y tambien el color de
  // ACCION, asi el cliente recien instalado sale celeste (antes salia rojo).
  int themeBaseColor = 6;       // 0=#07080a, 1=#101318, 2=#181c21, 3=#2a2f36, 4=#8d939c, 5=#b7bcc3, 6=#87dbfb (default), 7=#f1f4f5, 8=custom
  float customAccentColor[4] = { 0.529f, 0.859f, 0.984f, 1.0f };
  float windowRounding = 8.0f;  // 4.0f (Recta), 8.0f (Media), 16.0f (Suave)
  float glowIntensity = 55.0f;  // 0 - 100%
  float blurIntensity = 22.0f;  // 0 - 32px
  // Blur del telon al abrir el menu. Por defecto OFF: el fondo solo se oscurece
  // (sin vidrio esmerilado) y el gameplay se ve nitido por debajo.
  bool backgroundBlur = false;
  bool backgroundNoise = true;
  bool animatedHaze = true;
  bool uiSounds = true;         // sonidos de interaccion (hover/clic/modales)
  float uiSoundVolume = 0.75f;  // volumen de las interacciones (0.0 - 1.0)
  // --- Cloud Rewind (grabacion/clips/screenshots) ---
  bool rewindEnabled = true;      // buffer de replay en segundo plano
  int rewindClipSeconds = 30;     // 15..120: duracion del clip instantaneo
  int rewindFps = 10;             // 5..15 fps de captura
  int rewindQuality = 80;         // 60..95 calidad JPEG del buffer
  int rewindRes = 1;              // 0=540p, 1=720p, 2=1080p
  int rewindBufferSeconds = 60;   // 30..300: cuanto cubre el buffer
  int rewindRecKey = 0x75;        // F6: grabar/parar
  int rewindClipKey = 0x76;       // F7: guardar clip del buffer
  int rewindShotKey = 0x77;       // F8: screenshot PNG
  bool rewindIndicator = true;    // placa REC en el HUD
  bool rewindAutoClip = false;    // auto-clip al morir / matar
  int rewindDiskCapMb = 0;        // 0 = sin tope; si >0, borra lo mas viejo
  int soundPack = 0;            // pack de sintesis: 0 Clasico / 1 Cristal / 2 Profundo
  bool reduceMotion = false;
  bool uiRainbow = false;       // acento arcoíris animado (hue-rotate continuo)
  // --- Tema con DEGRADADO (Theme Studio > Degradado) ---
  bool themeGradient = false;   // pinta el tema como rampa de 2 colores
  int  themeGradApply = 2;      // 0 solo accion, 1 solo acento, 2 ambos
  float themeGradB[3] = { 0.376f, 0.647f, 1.000f };  // segundo color de la rampa
  float themeGradAngle = 90.0f; // 0 = izq->der, 90 = arriba->abajo
  bool themeGradChroma = false; // chroma: la rampa FLUYE en el tiempo
  float themeGradChromaSpeed = 0.6f; // 0.1 - 2.0: velocidad del flujo

  // --- Theme Studio (rediseño 2026-09-18) ---
  // Todos consumidos de verdad en el render; ninguno es decorativo.
  int accentEditMode = 0;       // 0 = sliders RGB (3 barras), 1 = color picker HSV
  float uiAnimSpeed = 1.0f;     // 0.5x - 2.0x: multiplica el dt de todo el easing
  bool uiConfirmActions = true; // pide confirmacion antes de restaurar
  bool uiTooltips = true;       // descripciones emergentes del navbar (tooltips)
  int  uiLanguage = 0;          // idioma de la UI: 0 = English, 1 = Español
  // GESTOR CENTRAL DE MODULOS (Ajustes > Interfaz, 2026-09-20): con el modo
  // activo, las 6 listas desplegables del ClickGUI quedan deshabilitadas y toda
  // la gestion (activar, configurar, keybinds y buscar) pasa por el modal
  // Module Manager, que abre el boton CLICKGUI del navbar (y CTRL+F para
  // buscar). Apagado, el cliente funciona exactamente como antes.
  bool moduleManager = false;
  // --- PERFIL / CUENTA DE CLOUD CLIENT ---
  // El navbar tiene una entrada PERFIL (la primera) que despliega un popover
  // encima con la cuenta, la sesion y estos ajustes. La sesion la valida
  // CloudLoader.exe contra Cloud Client y la comparten por
  // %LOCALAPPDATA%\CloudClient\session.dat (DPAPI).
  // (Los ajustes de la vista PERFIL —avatar/nombre en el watermark, ocultar el ID
  // y revalidar al abrir— se retiraron con ella el 2026-09-21.)
  // Vista del gestor central: 0 = AMPLIA (una columna con descripcion),
  // 1 = COMPACTA (dos columnas, solo nombre + switch) y 2 = CUADRICULA (cuatro
  // modulos por fila, con el icono de su categoria y el nombre en la banda
  // inferior, que se enciende con el color de accion cuando el modulo esta
  // activo). Se conmuta desde la cabecera del modal y se recuerda entre sesiones.
  int mmView = 0;
  // Paginacion de las listas desplegables del ClickGUI: a partir de 15 modulos la
  // lista se CORTA y aparece un pie con flechas (pagina n/N). Se apaga desde
  // Ajustes > Interfaz.
  bool catPagination = true;
  float noiseAmount = 100.0f;   // 0-100%: densidad del grano del telon
  float vignette = 0.0f;        // 0-100%: cierre oscuro de las esquinas (0 = off)

  // --- Color de ACCION (la barra del navbar y todo lo que la usa) ---
  // Por defecto el CELESTE de marca #87dbfb (el rojo del navbar #f30910 fue el
  // color historico y ahora vive en el preset 1). Se edita en Theme Studio >
  // Acento con el mismo editor que el acento (swatches, barras RGB, color
  // picker).
  float navColor[3] = { 0.529f, 0.859f, 0.984f };
  int navPreset = 0;            // 0-7 = preset de la paleta de accion, 8 = personalizado
  bool navFollowsAccent = false;// la barra de acciones usa el color del acento

  // --- COMBAT (18 Modules from grave.zip) ---
  // 1. LeftClicker (Autoclicker)
  bool autoclickerEnabled = false;
  int autoclickerKey = 0;
  int leftClickerMode = 0;      // 0=Jitter, 1=Butterfly, 2=Custom
  float minCps = 9.0f;
  float maxCps = 13.0f;
  bool leftOnly = true;
  bool breakBlocks = false;
  bool inventoryCheck = true;
  int jitter = 0;
  bool leftClickerOnlyWeapons = false;
  bool leftClickerForceClick = false;
  bool leftClickerBlockPause = false; // no clickear con boton derecho abajo
  // Spec AutoClicker JAR (grupos Clicking Rate / Hit Select Engine /
  // Hit Select Parameters / Activation Safety / Engine & Style).
  int leftClickerStyle = 0;       // 0=Raven, 1=Butterfly, 2=SKid, 3=Drag
  int leftClickerClickEvent = 1;  // 0=Tick, 1=Render (cadencia del bucle)
  bool leftClickerAdaptive = true;
  bool leftClickerHitSelect = true;
  float leftClickerHurtTick = 7.0f;
  float leftClickerDamageCancel = 100.0f;
  bool leftClickerWaitFirst = false;
  float leftClickerFirstDelay = 600.0f;
  bool leftClickerHitLater = false;      // Hit Later In Trades
  float leftClickerHitLaterDelay = 120.0f;
  bool leftClickerNoRising = false;      // No Click While Rising (criticos)
  bool leftClickerNoBlocking = true;
  bool leftClickerAlwaysSwing = true;
  bool leftClickerInventoryFill = false;
  bool leftClickerResetDelay = true;     // Remove Click Delay
  bool leftClickerDebug = false;         // Diagnostico (panel HUD)

  // AutoClickerV2 (Spec Vape V4.21)
  bool autoClickerV2Enabled = false;
  int autoClickerV2Key = 0;
  float autoClickerV2MinCPS = 10.0f;
  float autoClickerV2MaxCPS = 14.0f;
  int autoClickerV2Randomization = 1;     // 0=Normal, 1=Extra, 2=Extra+
  bool autoClickerV2HoldToClick = true;   // Require mouse down
  float autoClickerV2Jitter = 0.0f;       // 0..5.0
  bool autoClickerV2LimitItems = true;    // Item whitelist (swords/axes)
  bool autoClickerV2InventoryFill = false;// Use autoclicker in inventory (shift)
  bool autoClickerV2TriggerMode = false;  // Only clicks while hovering an entity
  bool autoClickerV2HitSelect = true;     // Automatically selects perfect hits for combos
  bool autoClickerV2BreakBlocks = true;   // Break blocks without interrupting
  float autoClickerV2BreakBlocksDelay = 150.0f; // Delay before breaking blocks
  bool autoClickerV2BreakBlocksWhitelist = false; // Break Blocks Whitelist (Vape 4.21):
                                                  // solo pausa el picado al llevar pico/pala/hacha;
                                                  // con otro item los clics siguen normales

  // 2. Velocity
  bool velocityEnabled = false;
  int velocityKey = 0;
  float velocityH = 35.0f;      // % reduccion o knockback horizontal (0-100)
  float velocityV = 100.0f;     // % knockback vertical (0-100)
  float velocityChance = 100.0f;// % probabilidad de aplicar
  bool velocityOnlyHurt = true;
  bool velocityWeaponsOnly = false;
  float velocityFov = 360.0f;
  float velocityJumpChance = 0.0f; // % chance to sprint-jump on hit tick
  float velocityDelayMs = 0.0f;
  bool velocityAirOnly = false;
  int velocityMode = 0;           // 0=Normal, 1=Grim Reduce, 2=Polar Jump
  int velocityGrimTicks = 2;      // ticks de 0.6x en modo Grim Reduce
  bool velocityOnlyMoving = false;
  bool velocityOnlyGrounded = false;
  bool velocityAirSafety = false; // en aire, mitad de reduccion
  // Spec Velocity JAR: filtros y multiplicadores extra.
  float velocityMinKb = 0.25f;         // Min KB (bloques/tick) para reducir
  bool velocityExplosions = true;      // Explosions
  float velocityExplosionH = 100.0f;   // Explosion Horizontal %
  float velocityExplosionV = 100.0f;   // Explosion Vertical %
  bool velocityOnlyTargeted = false;   // Only When Targeted
  bool velocityMaxPower = false;       // Max Power
  bool velocityKiteMode = false;       // Kite Mode (Vape 4.21): redirect knockback to create spacing
  float velocityKiteH = 100.0f;        // Kite Horizontal %
  float velocityKiteV = 100.0f;        // Kite Vertical %
  bool velocityAlwaysKite = false;     // Always Kite (even if not facing target)
  bool velocityWaterCheck = true;      // Water Check (Vape 4.21): disable velocity edits in water
  int velocityTicks = 1;               // Multi-tick reduction (1=instant, 2-5=gradual decay ticks)

  // 3. Reach
  bool reachEnabled = false;
  int reachKey = 0;
  float reachDistance = 3.3f;
  float reachMin = 3.1f;
  float reachMax = 3.0f; // OJO: Grim/Vulcan miden el alcance del C02; >3.0 canta
  float reachBlock = 4.5f;
  bool reachComboLock = true;
  bool reachTradeOnly = false;
  bool reachMovingOnly = false;
  bool reachSprintOnly = false;
  bool reachWeaponOnly = false;
  bool reachExtrapolate = true;
  bool reachHitThroughBlocks = false; // Hit through blocks
  bool reachVerticalCheck = true;     // Vertical check (Vape 4.21)
  bool reachDisableInWater = true;    // Disable in water (Vape 4.21)
  float reachChance = 100.0f;         // Reach chance % (Vape 4.21)
  float reachMisplace = 0.0f;         // Misplace vector (0.0 = off, up to 0.25)
  bool reachDisadvantage = false;     // Disadvantage (Vape 4.21): invierte el sentido del
                                      // Misplace (dependiente de el, como en el JAR):
                                      // el rival "parece mas lejos" justo cuando te pega
  int reachChanceMode = 0;            // Chance Mode (Vape 4.21): 0=Normal, 1=Advanced
                                      // (Advanced solo extiende cuando da ventaja real)

  // 4. Hitboxes
  bool hitboxesEnabled = false;
  int hitboxesKey = 0;
  int hitboxesMode = 1;           // 0=Enemies, 1=Self (reescrito estilo JAR)
  float hitboxesHorizontal = 0.15f;
  float hitboxesVertical = 0.1f;
  bool hitboxesIncludeMobs = false;
  bool hitboxesShowBox = true;
  int hitboxesBoxColor = 0;       // 0=Green,1=Red,2=Blue,3=Yellow,4=White
  bool hitboxesFilled = false;    // Filled (relleno translucido)
  float hitboxesExpand = 0.35f;   // legado (compatibilidad)
  bool hitboxesDrawAdvantage = false; // legado: margen + overlay al golpear

  // 5. AimAssist (reescrito estilo JAR: Normal/Tejas/Rise Adaptive)
  bool aimAssistEnabled = false;
  int aimAssistKey = 0;
  int aimAssistMode = 2;       // 0=Normal, 1=Tejas, 2=Rise Adaptive
  int aimEventMode = 1;        // 0=Tick, 1=Render (cadencia de aplicacion)
  bool aimOnlyClicking = true;
  float aimRange = 5.0f;       // Distance
  float aimFov = 180.0f;       // Max angle
  bool aimWeaponsOnly = false;
  bool aimIgnoreTeammates = false;
  bool aimThroughBlock = true; // Through block
  bool aimWhileOnTarget = true;
  bool aimStrafeIncrease = false; // Strafe increase (JAR: default OFF; frena el
                                  // apuntado segun el delta del raton del tick)
  bool aimBreakStop = true;    // Check block break
  bool aimGcdPatch = true;     // GCD Sensitivity Patch (pasos de raton)
  bool aimVertical = false;
  float aimVertSpeed = 5.0f;
  float aimSpeed = 5.0f;       // Horizontal speed (Normal)
  bool aimBlatant = false;
  bool aimPitch = false;       // Tejas: apuntar pitch
  float aimSpeed1Yaw = 45.0f;
  float aimSpeed2Yaw = 15.0f;
  float aimSpeed1Pitch = 45.0f;
  float aimSpeed2Pitch = 15.0f;
  float aimPitchOffset = 0.0f;
  bool aimInvisibles = false;
  bool aimBreakBlocks = true;
  float aimHumanDamping = 1.0f; // legado (compatibilidad)
  float aimHumanLead = 0.5f;    // legado
  float aimHumanMaxSpeed = 60.0f;
  float aimHumanNoise = 0.0f;
  float aimHumanReactionMs = 0.0f;
  bool aimClosestArea = true;          // Closest Area Mode (Vape 4.21): target closest point on AABB
  bool aimThreatMode = false;          // Threat Mode (Vape 4.21): prioritize enemies aiming at player / low HP
  int aimTargetMode = 1;               // Target Mode (Vape 4.21): 0=Distance 1=Yaw 2=Health 3=Armor 4=Threat
  bool aimLockOnClick = true;          // Require mouse down (Vape 4.21): el primer objetivo se
                                       // queda enfocado hasta soltar el clic

  // 6. KillAura (reescrito estilo JAR)
  bool killAuraEnabled = false;
  int killAuraKey = 0;
  float killAuraRange = 4.0f;
  int killAuraTargetMode = 0;   // 0=Closest, 1=Crosshair, 2=LowestHealth, 3=Armor, 4=Threat (Vape 4.21)
  bool killAuraSwitch = false;  // Switch target on cooldown (Vape 4.21)
  bool killAuraOnlyPlayers = true;
  bool killAuraIgnoreInvis = false;
  bool killAuraThroughWalls = false; // inherente: sin raycast nunca bloquea
  float killAuraFov = 180.0f;
  float killAuraCps = 8.0f;
  bool killAuraRandomize = true;
  float killAuraHitChance = 90.0f;
  bool killAuraSwing = true;
  bool killAuraOnlySword = true;
  bool killAuraRequireClick = false;
  int killAuraRotation = 0;     // 0=Smooth, 1=Snap, 2=None
  float killAuraRotSpeed = 10.0f;
  float killAuraRotNoise = 0.4f;
  float killAuraPrediction = 1.0f;
  bool killAuraOvershoot = true;
  float killAuraOverChance = 35.0f;
  float killAuraOverScale = 0.35f;
  float killAuraOverMax = 8.0f;
  float killAuraAccuracy = 80.0f;
  bool killAuraStrictStrafe = false;
  // Spec KillAura JAR: rotacion y validacion.
  bool killAuraGcdPatch = true;        // GCD Sensitivity Patch
  int killAuraTargetBone = 0;          // 0=Closest, 1=Head, 2=Chest
  bool killAuraServerValidate = true;  // Server Validate
  int killAuraMovementFix = 1;         // 0=None, 1=Normal, 2=Traditional
  // Legado (compatibilidad de cfg)
  int killAuraAttackMode = 0;
  float killAuraMinCps = 10.0f;
  float killAuraMaxCps = 14.0f;
  int killAuraRotMode = 1;
  bool killAuraWeaponsOnly = false;

  // 7. AutoBlock
  bool autoBlockEnabled = false;
  int autoBlockKey = 0;
  int autoBlockMode = 0;        // 0=Vanilla, 1=Swap
  int autoBlockActivate = 0;    // 0=Range, 1=Pressed
  float autoBlockRange = 4.0f;
  float autoBlockTimeMs = 80.0f;
  float autoBlockReblockDelayMs = 50.0f;
  bool autoBlockCancelJumps = false;
  bool autoBlockOptimizeAttacks = true;
  int autoBlockPauseTicks = 5;    // ticks sin bloquear tras recibir un golpe

  // 8. KeepSprint (spec JAR movement.KeepSprint: 4 modos + 7 opciones)
  bool keepSprintEnabled = false;
  int keepSprintKey = 0;
  int keepSprintMode = 0;      // 0=Grim (Packet) 1=Legit (W-Tap) 2=Smooth Adaptive 3=Motion Boost
  float keepSprintChance = 100.0f;    // 1..100 %
  float keepSprintMomentum = 100.0f;  // 40..100 % (Direct Boost Parameters)
  float keepSprintSlowPct = 0.0f;     // 0..60 % de frenado extra
  bool keepSprintGroundOnly = false;  // Conditions & Safety
  bool keepSprintOnlyReduceReach = false;
  bool keepSprintSmartSync = true;
  bool keepSprintWeaponsOnly = true;  // condicion extra nuestra (no esta en el JAR)

  // 9. AntiFireball (reescrito spec JAR player.AntiFireball)
  bool antiFireballEnabled = false;
  int antiFireballKey = 0;
  float antiFireballRange = 8.0f; // bloques 3-15
  float antiFireballFov = 360.0f; // 30-360
  bool antiFireballDisableFlying = false;
  bool antiFireballDisableScaffold = false;
  bool antiFireballRotateBlocks = false;
  bool antiFireballRotateProjectiles = false;
  bool antiFireballSilentSwing = false;

  // 10. BackTrack  --- spec del JAR (BackTrack.java):
  //     Mode (Normal/Legit/Blatant/Packet Blink, default Legit) · Hit assist ·
  //     Render Real Box · Trail ghosts · Max range (4..16, def 8) ·
  //     Ping Window (50..1000 ms paso 10, def 220).
  //     Los tres campos heredados (backtrackDelay/Range/TargetMode) se
  //     REINTERPRETAN con la semantica del JAR para que un cloudclient.cfg
  //     antiguo siga cargando: Delay = Ping Window, Range = Max range,
  //     TargetMode = Mode. Los ajustes que el JAR no tiene (Chance, WeaponsOnly,
  //     DisableOnKb, Cooldown, MaxDuration) quedan como LEGADO sin UI.
  bool backtrackEnabled = false;
  int backtrackKey = 0;
  float backtrackDelay = 220.0f;   // Ping Window (ms)
  float backtrackRange = 8.0f;     // Max range (bloques)
  float backtrackChance = 100.0f;  // legado
  bool backtrackWeaponsOnly = false;   // legado
  bool backtrackDisableOnKb = true;    // legado
  int backtrackTargetMode = 1;     // Mode: 0=Normal 1=Legit 2=Blatant 3=Packet Blink
  float backtrackCooldownMs = 500.0f;      // legado
  float backtrackMaxDurationMs = 1000.0f;  // legado
  bool backtrackHitAssist = true;      // golpear la caja retenida automaticamente
  bool backtrackRenderRealBox = true;  // caja 3D en la posicion del servidor
  bool backtrackTrail = false;         // estela de cajas fantasma

  // 11. HitSelect (reescrito estilo JAR: filtros combinables)
  bool hitSelectEnabled = false;
  int hitSelectKey = 0;
  float hitSelectDamageCancel = 0.0f;
  float hitSelectMissedCancel = 0.0f;
  bool hitSelectWaitFirst = false;
  float hitSelectFirstDelay = 600.0f;
  bool hitSelectNoBlocking = true;
  bool hitSelectAlwaysSwing = true;
  bool hitSelectMaxPower = false;
  bool hitSelectHitLater = false;       // Hit Later In Trades
  float hitSelectHitLaterDelay = 120.0f;
  bool hitSelectNoRising = false;       // No Click While Rising
  // --- HitSelect > motor del Vape 4.21 (gg.vape.module.combat.wtap.WTapSprintResetMode) ---
  // El HitSelect del Vape NO es un filtro de clics al azar: tiene una "Preference"
  // que decide QUE se favorece al soltar/retener el clic, y un contador de ticks
  // post-knockback (`velocityTicks = 7`, se pone a 0 en cuanto tocas suelo).
  int hitSelectPreference = 0;   // 0=KB reduction, 1=Critical hits
  float hitSelectChance = 100.0f;// Chance (Vape): % de las veces que el filtro actua
  bool hitSelectSmartWindow = true;  // Solo golpear en la ventana vulnerable del rival
  bool hitSelectMoveToward = true;   // Solo actuar si te MUEVES hacia el rival
  int hitSelectVelocityTicks = 7;    // Ticks post-KB (Vape: 7)
  int hitSelectMode = 0;        // legado (compatibilidad)
  bool hitSelectFakeSwing = true; // legado

  // 12. Piercing
  bool piercingEnabled = false;
  int piercingKey = 0;
  int piercingMode = 0;         // 0=HurtTime, 1=Health
  bool piercingWeaponsOnly = false;
  bool piercingIgnoreFriends = true;
  bool piercingIgnoreBots = true;
  float piercingThroughBlocks = 0.0f;

  // 13. GhostHand
  bool ghostHandEnabled = false;
  int ghostHandKey = 0;
  int ghostHandRequire = 1;     // 0=Any, 1=Tools, 2=Blocks
  bool ghostHandAlwaysSkip = false;

  // 14. Displace
  bool displaceEnabled = false;
  int displaceKey = 0;
  int displaceMode = 0;         // 0=Normal, 1=Spoofed
  int displaceDirection = 2;    // 0=Left, 1=Right, 2=Dynamic
  float displaceAngle = 35.0f;
  bool displaceWeaponsOnly = true;

  // 15. AttributeSwap
  bool attributeSwapEnabled = false;
  int attributeSwapKey = 0;
  bool attributeSwapWeaponsOnly = true;
  int attributeSwapResetTicks = 1;
  float attributeSwapCooldown = 250.0f;

  // 16. SprintReset (reescrito estilo JAR)
  bool sprintResetEnabled = false;
  int sprintResetKey = 0;
  int sprintResetMode = 0;      // 0=Legit, 1=Blatant, 2=Packet, 3=STap, 4=Sneak
  float sprintResetChance = 90.0f;
  int sprintResetCooldown = 4;  // ticks minimos entre resets
  bool sprintResetPlayersOnly = true;
  bool sprintResetRequireHit = true;
  float sprintResetDelay = 30.0f;
  float sprintResetMinDelay = 300.0f; // espera minima entre resets

  // 17. AutoBurn
  bool autoBurnEnabled = false;
  int autoBurnKey = 0;
  int autoBurnMethod = 0;       // 0=Lava, 1=Fire, 2=Both
  float autoBurnRange = 4.2f;
  bool autoBurnAutoSwitch = true;
  float autoBurnPickupDelay = 150.0f;
  float autoBurnFov = 90.0f;      // desvio maximo de tu mira para actuar
  bool autoBurnAutoAim = true;    // girar solo; apagado = solo si ya miras
  float autoBurnStartDelay = 2.0f; // ticks con el item en mano antes del clic
  float autoBurnGraceMs = 2000.0f; // no repetir sobre el mismo quemado

  // 18. AimBot (reescrito estilo BowAim JAR)
  bool aimBotEnabled = false;
  int aimBotKey = 0;
  int aimBotMode = 0;           // 0=Toggle, 1=Hold, 2=Always (activacion)
  int aimBotTier = 1;           // 0=Normal, 1=Legit, 2=Blatant
  bool aimBotMaxPower = false;
  float aimBotSpeed = 30.0f;
  float aimBotRange = 24.0f;
  float aimBotFov = 90.0f;
  float aimBotPing = 50.0f;
  bool aimBotAutoShoot = false;

  // Triggerbot (Vape 4.21)
  bool triggerbotEnabled = false;
  int triggerbotKey = 0;
  float triggerbotDelay = 35.0f;          // Mouse-over delay (ms)
  float triggerbotExtraDelay = 0.0f;      // Extra delay (ticks: -20 a +20)
  bool triggerbotAirCrits = true;         // Air Crits (jump crits only)
  bool triggerbotWeaponsOnly = true;      // Limit to weapons (sword/axe)
  bool triggerbotRequireMouseDown = false;// Require mouse down (LMB)
  float triggerbotMissChance = 0.0f;      // Miss chance % (0-100)
  float triggerbotCps = 12.0f;            // CPS cadencia
  // Select first hit (Vape 4.21): espera a que el rival te golpee a TI primero
  // (gracia de 1 s) para arrancar el trade con la iniciativa del hurtTime.
  bool triggerbotSelectFirstHit = false;
  // Shield check (Vape 4.21): no atacar a quien esta bloqueando con escudo/item.
  bool triggerbotShieldCheck = false;
  // Early hit chance (Vape 4.21): % de los turnos que atacan 2-3 ticks ANTES de
  // que se abra la ventana de dano del rival (su `2 + random.nextInt(2)`).
  float triggerbotEarlyHitChance = 0.0f;


  // --- COMBATE EXTENDIDO (roster JAR) ---
  // AntiBots
  bool antiBotsEnabled = false;
  int antiBotsKey = 0;
  float antiBotsRange = 30.0f;
  // AutoArmor (usa el toggle legacy de player helpers)
  float autoArmorDelay = 200.0f;
  bool autoArmorOnlyBetter = true;
  // AutoGap
  bool autoGapEnabled = false;
  int autoGapKey = 0;
  float autoGapHealth = 12.0f;
  float autoGapDelay = 1000.0f;
  bool autoGapOnlyCombat = false;
  // AutoRod
  bool autoRodEnabled = false;
  int autoRodKey = 0;
  float autoRodRange = 8.0f;
  float autoRodDelay = 250.0f;
  bool autoRodIgnoreTeammates = true;
  bool autoRodOnlyKillAura = false;
  // AutoWeapon
  bool autoWeaponEnabled = false;
  int autoWeaponKey = 0;
  float autoWeaponHoverDelay = 0.0f;
  bool autoWeaponIgnoreTeam = false;
  bool autoWeaponOnlyLMB = false;
  // BlockHit (reescrito estilo JAR)
  bool blockHitEnabled = false;
  int blockHitKey = 0;
  float blockHitChance = 100.0f;
  float blockHitRange = 3.5f;
  float blockHitActionMin = 55.0f;
  float blockHitActionMax = 100.0f;
  int blockHitOnceMin = 10;
  int blockHitOnceMax = 10;
  float blockHitPostMin = 5.0f;
  float blockHitPostMax = 20.0f;
  int blockHitMode = 1; // 0=PRE, 1=POST, 2=Rise Packet
  bool blockHitOnlyCombo = true;
  bool blockHitRMB = true;
  bool blockHitTradeOnly = true;
  bool blockHitResprint = true;
  bool blockHitNoChase = true;
  bool blockHitFar = false;
  float blockHitFarDist = 3.5f;
  bool blockHitNoSprint = false;
  bool blockHitLowHP = false;
  float blockHitLowHPValue = 35.0f;
  bool blockHitAirborne = false;
  bool blockHitAutoUnblock = true;
  bool blockHitPerfect = false;
  float blockHitSwingAt = 3.0f;
  float blockHitMaxHold = 200.0f;
  float blockHitReblockDelay = 140.0f;
  bool blockHitSlotSwap = false;
  bool blockHitRequireWeapon = true;   // Require sword/axe
  bool blockHitNoTargetBlocking = true;// Disable vs blocking targets
  bool blockHitRequireFacing = true;   // Require target facing you
  float blockHitFacingAngle = 60.0f;   // Facing Angle
  bool blockHitAdaptiveHold = true;    // Adaptive Hold (aprende el ritmo rival)
  // BlockHitV2
  bool blockHitV2Enabled = false;
  int blockHitV2Key = 0;
  int blockHitV2Mode = 0; // 0=Manual, 1=Predict, 2=Auto, 3=Lag, 4=Fake
  int blockHitV2Freq = 1; // 0=Every, 1=1of2, 2=1of3, 3=Smart
  float blockHitV2MinHold = 45.0f;
  float blockHitV2MaxHold = 95.0f;
  // BlockHitV3 (Spec Vape V4.21)
  bool blockHitV3Enabled = false;
  int blockHitV3Key = 0;
  int blockHitV3Mode = 0;                 // 0=Manual, 1=Auto, 2=Predict, 3=Lag (Vape 4.21)
  float blockHitV3LagMin = 40.0f;         // Lag delay min (ms): extension del bloqueo
  float blockHitV3LagMax = 90.0f;         //   server-side (modo Lag)
  bool blockHitV3IgnoreManualBlock = true;// Ignore manual block: el modulo manda el
                                          //   bloqueo (server-side) e ignora tu RMB
  bool blockHitV3RequireMouseDown = true; // Require mouse down (LMB)
  bool blockHitV3RequireBlockDown = false;// Require block to be pressed (RMB)
  float blockHitV3TargetDistance = 3.8f;  // Target distance
  float blockHitV3TargetAngle = 60.0f;    // Target angle (FOV)
  float blockHitV3Duration = 45.0f;       // Block duration (ms)
  float blockHitV3Delay = 220.0f;         // Delay between blocks (ms)
  bool blockHitV3OnlySword = true;        // Allowed items: Swords
  bool blockHitV3AllowFood = false;       // Allowed items: Food
  bool blockHitV3AllowPotions = false;    // Allowed items: Potions
  // BlockHitV3 > bloqueo SERVER-SIDE (Auto/Predict): usa el C08 a mano (el mismo
  // primitivo que el modo Lag) en vez del RMB real. Con RMB, el CLIENTE entra en
  // "using item" y el juego frena el movimiento al 20 % (EntityPlayerSP
  // .onLivingUpdate) -> es lo que impide acercarse al rival mientras bloqueas.
  // El C08 a mano no toca el estado local: misma reduccion de dano server-side
  // (el servidor te ve bloqueando) y cero freno en el cliente.
  //
  // POR QUE ESTA APAGADO POR DEFECTO: el paquete NO se puede esconder. El C08 es
  // evidencia server-side y el servidor compara tu movimiento con el que predice
  // para "usando item" (movementInput * 0.2): si no frenas, la discrepancia es un
  // flag de NoSlow/Simulation (la misma senal que mide el modo Lag, §8.4 del
  // spec). Con RMB real el freno existe de verdad y esa discrepancia es CERO.
  // Activarlo solo si el servidor no mide NoSlow, y con `Block duration` corto
  // (<= 50 ms), que es el techo que la propia guia del Vape marca para closet.
  bool blockHitV3ServerSide = false;
  // ClickAssist
  bool clickAssistEnabled = false;
  int clickAssistKey = 0;
  int clickAssistExtra = 1;
  float clickAssistChance = 80.0f;
  float clickAssistDelay = 25.0f;
  // ComboMode
  bool comboModeEnabled = false;
  int comboModeKey = 0;
  float comboModeTapMs = 80.0f;
  float comboModeCooldownMs = 400.0f;
  bool comboModeOnlySword = false;
  // ComboStrafe
  bool comboStrafeEnabled = false;
  int comboStrafeKey = 0;
  int comboStrafeMode = 1; // 0=Legit, 1=Normal, 2=Blatant
  bool comboStrafeMaxPower = false;
  // Criticals
  bool criticalsModEnabled = false;
  int criticalsModKey = 0;
  int criticalsModMode = 0; // 0=Packet, 1=MinHop, 2=Jump, 3=Offset, 4=Visual
  float criticalsModChance = 100.0f;
  int criticalsModDelay = 0;
  bool criticalsModOnlyGrounded = true;
  bool criticalsModOnlyCombat = true;   // Only In Combat
  // DelayRemover
  bool delayRemoverEnabled = false;
  int delayRemoverKey = 0;
  bool delayRemoverHitDelay = true;
  bool delayRemoverSmart = false;
  bool delayRemoverBreakDelay = true;
  bool delayRemoverSwingAnim = false;
  // FastBow
  bool fastBowEnabled = false;
  int fastBowKey = 0;
  float fastBowMinCharge = 18.0f;
  bool fastBowOnlyAiming = true;
  bool fastBowOnlyKillAura = false;
  // Hitflick
  bool hitflickEnabled = false;
  int hitflickKey = 0;
  float hitflickAngle = 65.0f;
  int hitflickOnceEvery = 1;
  int hitflickDirection = 3; // 0=Left, 1=Right, 2=Back, 3=Random
  bool hitflickSelectHits = true;      // Select hits (hurtTime >= 6, Vape 4.21)
  float hitflickDuration = 120.0f;     // Flick duration (ms)
  float hitflickRandomOffset = 5.0f;   // Angle jitter (°)
  // KBBoost
  bool kbBoostEnabled = false;
  int kbBoostKey = 0;
  int kbBoostMode = 1; // 0=Normal, 1=Legit, 2=Blatant
  bool kbBoostMaxPower = false;
  // KeepRange
  bool keepRangeEnabled = false;
  int keepRangeKey = 0;
  float keepRangeRange = 3.0f;
  float keepRangeEdge = 5.0f;
  int keepRangeMode = 0; // 0=Stop, 1=Backwards
  float keepRangeCombo = 2.0f;
  bool keepRangeDisableEdge = true;
  // KnockbackDelay
  bool kbDelayEnabled = false;
  int kbDelayKey = 0;
  float kbDelayAir = 90.0f;
  float kbDelayGround = 40.0f;
  float kbDelayChance = 100.0f;
  bool kbDelayOnlySwords = true;
  bool kbDelayRequireTarget = false;
  // MoreKB  --- spec del JAR (MoreKB.java):
  //   Mode: 8 modos (Legit, LegitSneak, LegitFast, Fast, Packet, LegitBlock,
  //     LegitInv, STap; default LegitFast) · Re-Press Timing: Min/Max Re-press
  //     Delay (1..10 ticks, def 2/4), Min/Max Delay Between (2..13 ticks, def
  //     10/10), Chance (10..100%, def 100) · Safety Filters: Players Only,
  //     Not While Runner, Save Move Keys (def ON).
  bool moreKbEnabled = false;
  int moreKbKey = 0;
  int moreKbMode = 2; // 0=Legit 1=LegitSneak 2=LegitFast 3=Fast 4=Packet 5=LegitBlock 6=LegitInv 7=STap
  float moreKbChance = 100.0f;
  float moreKbMinRePress = 2.0f;
  float moreKbMaxRePress = 4.0f;
  float moreKbMinBetween = 10.0f;
  float moreKbMaxBetween = 10.0f;
  bool moreKbPlayersOnly = false;
  bool moreKbNotWhileRunner = false;
  bool moreKbSaveMoveKeys = true;
  // NoHitDelay
  bool noHitDelayEnabled = false;
  int noHitDelayKey = 0;
  bool noHitDelayDontMine = true;
  // Regen
  bool regenEnabled = false;
  int regenKey = 0;
  float regenHealthBelow = 15.0f;
  float regenPackets = 20.0f;
  bool regenOnlyGrounded = false;
  // RodAimbot
  bool rodAimbotEnabled = false;
  int rodAimbotKey = 0;
  float rodAimbotRange = 4.0f;
  float rodAimbotFov = 70.0f;
  float rodAimbotSpeed = 9.0f;
  float rodAimbotRandomness = 0.35f;
  bool rodAimbotPredictDrop = true;
  bool rodAimbotOnlyPlayers = true;
  bool rodAimbotCastingOnly = true;
  int rodAimbotRotation = 0; // 0=Smooth, 1=Snap
  // ShiftTap
  bool shiftTapEnabled = false;
  int shiftTapKey = 0;
  int shiftTapTicks = 1;
  float shiftTapChance = 85.0f;
  float shiftTapRange = 3.5f;
  // STap
  bool sTapEnabled = false;
  int sTapKey = 0;
  float sTapActionMin = 25.0f;
  float sTapActionMax = 55.0f;
  int sTapOnceMin = 1;
  int sTapOnceMax = 1;
  float sTapPostMin = 10.0f;
  float sTapPostMax = 40.0f;
  float sTapChance = 100.0f;
  float sTapRange = 3.0f;
  int sTapMode = 1; // 0=PRE, 1=POST
  // SuperKnockback
  bool superKbEnabled = false;
  int superKbKey = 0;
  float superKbStrength = 0.8f;
  bool superKbOnlySword = true;
  bool superKbVertical = true;
  // TargetStrafe
  bool targetStrafeEnabled = false;
  int targetStrafeKey = 0;
  float targetStrafeRange = 5.0f;
  float targetStrafeSpeed = 0.22f;
  bool targetStrafeOnlyAttacking = false;
  bool targetStrafeOnlyMoving = false;
  bool targetStrafeSpaceOnly = false;
  // ThrowAura
  bool throwAuraEnabled = false;
  int throwAuraKey = 0;
  float throwAuraMinRange = 3.8f;
  float throwAuraMaxRange = 18.0f;
  float throwAuraCooldown = 450.0f;
  bool throwAuraSwitchBack = true;
  bool throwAuraOnlyPlayers = true;
  // TickBase
  bool tickBaseEnabled = false;
  int tickBaseKey = 0;
  float tickBaseExtraTicks = 2.0f;
  float tickBaseRange = 4.2f;
  float tickBaseCooldown = 10.0f;
  // WTap
  bool wTapEnabled = false;
  int wTapKey = 0;
  float wTapActionMin = 25.0f;
  float wTapActionMax = 55.0f;
  int wTapOnceMin = 1;
  int wTapOnceMax = 1;
  float wTapPostMin = 25.0f;
  float wTapPostMax = 55.0f;
  float wTapChance = 100.0f;
  float wTapRange = 3.0f;
  int wTapMode = 1; // 0=PRE, 1=POST
  int wTapPreference = 0;              // 0=KB Reduction, 1=Damage/Criticals (Vape 4.21)
  bool wTapSelectHits = false;          // Select Hits (Vape 4.21)
  // Release delay / Re-press delay (Vape 4.21, `WTap`): ms que espera el JAR
  // entre el golpe y soltar la W, y entre soltarla y volver a pulsarla. Con
  // 0 / 0 el tap dura un tick, o sea el comportamiento clasico del modulo.
  // (El `RightClickUseCancel` del JAR vive en su HitSelect, no aqui: su logica
  // ya esta cubierta por nuestro Hit Select "no click bloqueando".)
  float wTapReleaseDelay = 0.0f;
  float wTapRepressDelay = 0.0f;

  // --- MOVEMENT ---
  bool speedEnabled = false;
  int speedKey = 0;
  float speedValue = 62.0f;
  bool flyEnabled = false;
  int flyKey = 0;
  bool sprintEnabled = false; // JAR movement.Sprint (arranca apagado)
  int sprintKey = 0;
  bool noFallEnabled = false;
  int noFallKey = 0;
  int noFallMode = 0;           // 0=Packet, 1=Edit, 2=NoGround, 3=Vulcan, 4=Cancel
  float noFallDistance = 3.0f;  // bloques 0.5-15
  bool noFallIgnoreVoid = true;
  // BridgeAssist (spec JAR player.BridgeAssist; vive en PLAYER)
  bool bridgeAssistEnabled = false;
  int bridgeAssistKey = 0;
  bool bridgeAssistAutoSneak = true;
  bool bridgeAssistAutoPlace = true;
  bool bridgeAssistPitchLock = true;
  float bridgeAssistPitchAngle = 78.5f;
  bool bridgeAssistYawSnap = false;
  bool bridgeAssistBlocksOnly = true;
  bool bridgeAssistOnlyBackwards = true;
  bool bridgeAssistShowCounter = true;
  int bridgeAssistActivationBlocks = 0; // Activation Blocks (Vape 4.21): require N manual blocks before auto-sneak
  bool bridgeAssistYIncrease = true;   // Y-Increase (Vape 4.21): support stair/diagonal jump bridges
  bool autoJumpResetEnabled = false;
  int autoJumpResetKey = 0;
  // JumpReset (spec JAR movement.JumpReset: 4 modos + ~20 opciones)
  int autoJumpResetMode = 0;            // 0=Smart 1=Normal 2=Legit (+ Max Power aparte)
  float autoJumpResetChance = 90.0f;    // 0..100 %
  bool autoJumpResetGroundOnly = true;
  bool autoJumpResetOnlyCombat = true;
  float autoJumpResetCooldown = 4.0f;   // 0..20 ticks (paso 1)
  bool autoJumpResetSaveMoveKeys = true;
  bool autoJumpResetReqPlayer = true;      // solo atacante jugador
  bool autoJumpResetReqWeapon = false;     // atacante con espada/hacha
  bool autoJumpResetSprintingAttacker = false; // atacante esprintando
  bool autoJumpResetDisableBlocking = true;    // no resetear si el rival bloquea
  bool autoJumpResetDisableLowHp = false;
  float autoJumpResetLowHpPct = 35.0f;  // 5..95 %
  float autoJumpResetMinKb = 0.1f;      // 0..0.5 bloques/tick
  float autoJumpResetReactionMin = 100.0f; // 40..400 ms (Legit)
  float autoJumpResetReactionMax = 220.0f;
  bool autoJumpResetCancelKb = false;   // cancela el KB recibido
  float autoJumpResetKbReduction = 75.0f; // 10..100 % (default del JAR: 75;
                                        // solo actua con "Cancelar KB" activo)
  bool autoJumpResetSprintRestore = true;
  bool autoJumpResetMaxPower = false;

  // JumpResetV2 (Spec Vape V4.21 VelocityPacketReceiveMode Engine)
  bool jumpResetV2Enabled = false;
  int jumpResetV2Key = 0;
  float jumpResetV2Chance = 100.0f;       // 0..100% Chance of jumping when hit
  float jumpResetV2Accuracy = 95.0f;      // 0..100% Timing accuracy
  bool jumpResetV2WaterCheck = true;      // Won't reduce knockback if in water
  bool jumpResetV2OnlyWhenTargeting = true;// Only reduce knockback while face to face with opponent
  float jumpResetV2TargetDistance = 4.0f; // Face-to-face distance check
  bool jumpResetV2GroundOnly = true;      // Only jump on ground
  float jumpResetV2MovementFactor = 1.0f; // Movement factor on jump
  float jumpResetV2MinKb = 0.3f;          // Min KB (Vape 4.21): empuje horizontal minimo
                                          // (bloques/tick) para que el reset valga la pena
  // --- Motor del Vape 4.21 (VelocityPacketReceiveMode#handleVelocityPacket) ---
  // El JAR NO escribe nada raro: al recibir el S12 se queda con el motion del
  // paquete (motionX/Y/Z) y, cuando el motion del jugador YA lo refleja, lo pone a
  // CERO y salta. Es decir, la reduccion del retroceso es la propia cancelacion
  // del empuje (`KB reduction`), que es lo que de verdad se nota en el juego.
  // 100 % = el original (no te empujan); 0 % = no se toca la fisica (solo salta).
  // Movement factor se aplica COMO MULTIPLICADOR de esa reduccion, asi que con
  // factor 1 (por defecto) el ajuste viejo queda exactamente igual que antes.
  //
  // POR QUE ESTA A 0 % POR DEFECTO: escalar motionX/Z es un ANTI-KNOCKBACK, y es
  // exactamente el patron que ya dio flags reales en esta base ("Grim > failed
  // Simulation / AntiKB", 2026-09-23, ver la cabecera de JumpResetV2). El S12 es
  // evidencia server-side y el servidor SIMULA el empuje: no hay paquete que tape
  // el que no aplicaste. La reduccion que SI es fisica vanilla es el TIMING (el
  // modulo salta en el mismo tick del S12, ver `Accuracy`): al estar en el aire
  // durante el impulso, la friccion del aire (0.91) come mas KB que la del suelo.
  // Subir esto es una decision explicita de riesgo: cualquier valor > 0 aleja tu
  // movimiento del simulado en la ventana de 7 ticks siguiente al golpe.
  float jumpResetV2KbReduction = 0.0f;    // Reduccion del KB (Vape: cancelar el motion)
  // Vape no salta con Jump Boost activo (`PotionRegistry.Z`, id 8 en 1.8): el
  // salto ya es alto y el reset no aporta, solo molesta al combo.
  bool jumpResetV2JumpBoostCheck = true;

  // --- PLAYER (reescrito spec JAR net.enterprise.client.module.player) ---
  // 1. FastPlace (Placement Rate + Smart Filters)
  bool fastPlaceEnabled = true;
  int fastPlaceKey = 0;
  int fastPlaceDelay = 0;       // 0-4 ticks
  bool fastPlaceOnlyBlocks = false;
  bool fastPlaceSkipObsidian = true;
  bool fastPlaceSkipInteractable = true;
  bool fastPlacePlaceValidation = true;
  bool fastPlaceSkipRod = true;

  // 2. SpeedMine (antes FastBreak; modos Packet/Damage/Vulcan/Hypixel Fast)
  bool fastBreakEnabled = false;
  int fastBreakKey = 0;
  int fastBreakMode = 0;        // 0=Packet, 1=Damage, 2=Vulcan, 3=Hypixel Fast
  float fastBreakSpeedMultiplier = 1.3f;
  float fastBreakThreshold = 0.75f;
  bool fastBreakNoHitDelay = true;
  int fastBreakDelay = 0;       // Block Hit Delay 0-4 ticks

  // 3. AutoTool (Conditions + Advanced)
  bool autoToolEnabled = false;
  int autoToolKey = 0;
  bool autoToolOnlySneaking = false;
  bool autoToolSwitchBack = false;
  float autoToolMinDurability = 5.0f; // % 0-100

  // 4. RightClicker
  bool rightClickerEnabled = false;
  int rightClickerKey = 0;
  int rightClickerMode = 0;     // 0=Jitter, 1=Butterfly, 2=Custom
  float rightCps = 12.0f;
  float rightMinCps = 10.0f;
  float rightMaxCps = 14.0f;
  bool rightClickerOnlyBlocks = true;

  // 5. Blink
  bool blinkEnabled = false;
  int blinkKey = 0;
  int blinkMode = 0;            // 0=Outbound, 1=Inbound, 2=Both
  float blinkMaxHoldMs = 800.0f;
  bool blinkDisableOnFall = true;

  // 6. LagRange
  bool lagRangeEnabled = false;
  int lagRangeKey = 0;
  float lagRangeDistance = 4.0f;
  bool lagRangeOnlyWeapons = true;
  bool lagRangeBlockOnBlink = false;
  float lagRangeMaxHoldMs = 350.0f;

  // 7. BlinkFall
  bool blinkFallEnabled = false;
  int blinkFallKey = 0;
  float blinkFallMinDist = 3.5f;
  int blinkFallAirTicks = 3;
  float blinkFallMaxHoldMs = 600.0f;

  // 8. LegitScaffold (Legit + Conditions)
  bool legitScaffoldEnabled = false;
  int legitScaffoldKey = 0;
  bool legitScaffoldShift = true;
  bool legitScaffoldOnShiftHold = false;
  bool legitScaffoldSprint = true;
  float legitScaffoldMinShiftMs = 150.0f;
  float legitScaffoldMaxShiftMs = 400.0f;
  float legitScaffoldMinEdge = 0.2f;
  float legitScaffoldMaxEdge = 0.4f;
  bool legitScaffoldPitchCond = false;
  float legitScaffoldMinPitch = 30.0f;
  float legitScaffoldMaxPitch = 90.0f;
  bool legitScaffoldOnlyGround = false;
  bool legitScaffoldOnlyBlocks = false;
  bool legitScaffoldOnlyS = false;

  // 9. Scaffold (Placement / Block Handling / Timing & Reach / Movement / Conditions)
  // Modos: 0=Normal, 1=Godbridge, 2=Telly, 3=Eagle
  bool scaffoldEnabled = false;
  int scaffoldKey = 0;
  int scaffoldMode = 0;
  int scaffoldTower = 0;        // 0=Vanilla, 1=NCP, 2=Watchdog
  int scaffoldSprint = 0;       // 0=Legit, 1=Disabled, 2=Bypass
  bool scaffoldAutoSwitch = true;
  bool scaffoldSilentSwitch = true;
  float scaffoldDelay = 0.0f;   // Place Delay 0-5 ticks
  int scaffoldAnticheat = 0;    // 0=Vanilla, 1=Grim
  float scaffoldGrimCooldown = 2.0f;
  bool scaffoldRaytrace = true;
  float scaffoldRotationSpeed = 180.0f;
  float scaffoldExpand = 0.0f;
  bool scaffoldMoveFix = true;
  bool scaffoldSafeWalk = true;
  bool scaffoldOnlyBlocks = false;
  bool scaffoldOnlyS = false;

  // 10. Clutch
  bool clutchEnabled = false;
  int clutchKey = 0;
  float clutchMinFall = 3.0f;   // bloques 1-15
  bool clutchRequireSneak = true;
  bool clutchRotate = true;

  // 11. SafeWalk (Protection + Display + Conditions + Speed)
  bool safewalkEnabled = false;
  int safewalkKey = 0;
  bool safewalkShift = false;
  bool safewalkOnHold = false;
  bool safewalkShiftOnJump = false;
  float safewalkMinShiftMs = 60.0f;
  float safewalkMaxShiftMs = 100.0f;
  bool safewalkBlocksOnly = true;
  bool safewalkShowAmount = true;
  float safewalkDisplayInfo = 2.0f; // 1=total, 2=slot actual
  bool safewalkLookDown = true;
  float safewalkMinPitch = 70.0f;
  float safewalkMaxPitch = 85.0f;
  bool safewalkFastMode = true;

  // ==========================================================================
  // MOVEMENT (spec JAR net.enterprise.client.module.movement) — defaults,
  // rangos y nombres calcados del JAR (contrato: docs/jar/movement-modules.md)
  // ==========================================================================
  // Sprint (JAR: Omni Sprint). Auto-sprint real por keyBindSprint + omni
  // (sprintar tambien con strafe, no solo con W). Reutiliza sprintEnabled /
  // sprintKey de la seccion MOVEMENT (el id "sprint" ya existia).
  bool sprintOmniSprint = false;
  // FastStop (JAR: Ground Only). Frena en seco cuando no hay input.
  bool fastStopEnabled = false;
  int fastStopKey = 0;
  bool fastStopGroundOnly = true;
  // Step (JAR: Mode Normal/Legit/Blatant + Max Power).
  bool stepEnabled = false;
  int stepKey = 0;
  int stepMode = 1;          // 0=Normal(1.0) 1=Legit(1.25) 2=Blatant(2.0)
  bool stepMaxPower = false; // fuerza 2.0
  // IceSpeed (JAR: Slipperiness 0.989 [0.96..1.05] paso 0.001 + Packed ice).
  bool iceSpeedEnabled = false;
  int iceSpeedKey = 0;
  float iceSpeedSlipperiness = 0.989f;
  bool iceSpeedPackedIce = true;
  // SnapTap (JAR: SOCD Both / Strafe (A/D) / Forward-Back (W/S)).
  bool snapTapEnabled = false;
  int snapTapKey = 0;
  int snapTapMode = 0;       // 0=Both 1=Strafe (A/D) 2=Forward/Back (W/S)

  // 12. BedAura (antes BedBreaker; Targeting / Timing / Rotations / Render)
  bool bedBreakerEnabled = false;
  int bedBreakerKey = 0;
  float bedBreakerRange = 4.5f; // bloques 1-6
  float bedBreakerMinDelay = 1.0f;
  float bedBreakerMaxDelay = 4.0f;
  bool bedBreakerThroughWalls = true;
  bool bedBreakerSwing = true;
  int bedBreakerRotation = 0;   // 0=Smooth, 1=Snap, 2=None
  float bedBreakerRotSpeed = 10.0f;
  float bedBreakerRotNoise = 0.4f;

  // 13. NoSlow (Bypass Engine + Per-Item Motion + Humanization)
  // Bypass: 0=Grim, 1=Grim Food, 2=Vanilla, 3=NCP/Packet, 4=Watchdog
  // Filtro: 0=All, 1=Food, 2=Block, 3=Bow
  bool noSlowEnabled = false;
  int noSlowKey = 0;
  int noSlowBypass = 0;
  int noSlowItemFilter = 0;
  bool noSlowGroundOnly = true;
  float noSlowIntensity = 100.0f;
  float noSlowSwordMotion = 100.0f;
  float noSlowFoodMotion = 100.0f;
  float noSlowBowMotion = 85.0f;
  bool noSlowRandomize = true;

  // 14. Timer
  bool timerEnabled = false;
  int timerKey = 0;
  // Timer (JAR movement.Timer): Mode Normal/Legit/Blatant + Max Power.
  // Velocidades del JAR: Normal 1.0, Legit 1.05, Blatant 1.15, MaxPower 1.3.
  int timerMode = 1;          // 0=Normal 1=Legit 2=Blatant (JAR: default Legit)
  bool timerMaxPower = false; // 1.5 pedido, limitado a 1.3 como el JAR
  // FastLadder (JAR: Speed 0.35 [0.15..0.8] paso 0.05).
  bool fastLadderEnabled = false;
  int fastLadderKey = 0;
  float fastLadderSpeed = 0.35f;
  // AntiPush (JAR: Mode Normal/Legit/Blatant + Max Power).
  bool antiPushEnabled = false;
  int antiPushKey = 0;
  int antiPushMode = 1;          // 0=Normal 1=Legit 2=Blatant (JAR: default Legit)
  bool antiPushMaxPower = false;
  // TerrainSpeed (JAR: Mode Watchdog/Legit; solo Watchdog actua en el JAR).
  bool terrainSpeedEnabled = false;
  int terrainSpeedKey = 0;
  int terrainSpeedMode = 0; // 0=Watchdog (boost en escaleras) 1=Legit (no-op en el JAR)
  // Blink (JAR movement.Blink): Teleport on disable. Nuestro Blink se mueve a
  // MOVIMIENTO; sin interceptor de red solo puede "volver" al punto guardado.
  bool blinkTeleportOnDisable = true;

  // 15. InvWalk → InvMove (spec JAR movement.InvMove: 6 opciones)
  bool invWalkEnabled = false;
  int invWalkKey = 0;
  int invWalkMode = 1;          // 0=Vanilla, 1=Click (heredado, sin uso)
  int invWalkStopDuration = 0;
  bool invWalkCancelOpenPacket = true;
  bool invMoveContainer = true;    // mover con cofres/hornos/dispensadores
  bool invMoveInventory = true;    // mover con el inventario de supervivencia
  bool invMoveAllowSprint = true;
  bool invMoveAllowSneak = false;
  bool invMoveRotateInGui = true;  // girar con las flechas dentro del menu
  float invMoveRotateSpeed = 4.0f; // 1..10 paso 0.5

  // 16. InventoryCleaner (antes InvManager; Cleaning Rules + Limits & Timing)
  bool invManagerEnabled = false;
  int invManagerKey = 0;
  bool invManagerDropTrash = true;
  bool invManagerDropDuplicates = true;
  bool invManagerSortHotbar = true;
  float invManagerMaxBlocks = 256.0f;
  bool invManagerSilent = true;
  float invManagerActionDelay = 100.0f;
  float invManagerJitter = 25.0f;

  // 17. ChestStealer (Start / Steal / Close / Filter / Silent)
  bool chestStealerEnabled = false;
  int chestStealerKey = 0;
  float chestStealerMinStart = 100.0f;
  float chestStealerMaxStart = 200.0f;
  float chestStealerMinSteal = 100.0f;
  float chestStealerMaxSteal = 150.0f;
  bool chestStealerShuffle = false;
  bool chestStealerAutoClose = true;
  bool chestStealerAutoCloseFull = true;
  float chestStealerMinClose = 50.0f;
  float chestStealerMaxClose = 100.0f;
  bool chestStealerIgnoreTrash = false;
  bool chestStealerGaussian = true;
  bool chestStealerSilent = true;

  // 18. Stasis
  bool stasisEnabled = false;
  int stasisKey = 0;
  bool stasisPauseForKb = true;
  int stasisPulseTicks = 20;

  // --- PLAYER NUEVO (roster JAR) ---
  // AntiAFK
  bool antiAfkEnabled = false;
  int antiAfkKey = 0;
  float antiAfkDelay = 100.0f;  // ticks 20-500
  // AntiSuffocate
  bool antiSuffocateEnabled = false;
  int antiSuffocateKey = 0;
  bool antiSuffocateSwing = true;
  // AutoBuff (Normal/Legit/Blatant)
  bool autoBuffEnabled = false;
  int autoBuffKey = 0;
  int autoBuffMode = 1;
  bool autoBuffGapple = false;
  bool autoBuffMaxPower = false;
  // AutoHead
  bool autoHeadEnabled = false;
  int autoHeadKey = 0;
  float autoHeadThreshold = 8.0f;
  bool autoHeadOnlyCombat = true;
  bool autoHeadCooldown = true;
  float autoHeadMinDelay = 60.0f;
  float autoHeadMaxDelay = 90.0f;
  // AutoJump (Always/On Wall)
  bool autoJumpEnabled = false;
  int autoJumpKey = 0;
  int autoJumpMode = 0;
  float autoJumpChance = 100.0f;
  float autoJumpMinDelay = 1.0f;
  float autoJumpMaxDelay = 3.0f;
  bool autoJumpSprint = true;
  // AutoPotion (Normal/Legit/Blatant)
  bool autoPotionEnabled = false;
  int autoPotionKey = 0;
  int autoPotionMode = 1;
  bool autoPotionGapple = true;
  float autoPotionCooldown = 60.0f;
  bool autoPotionMaxPower = false;
  // AutoPlace
  bool autoPlaceEnabled = false;
  int autoPlaceKey = 0;
  float autoPlaceMinDelay = 1.0f;
  float autoPlaceMaxDelay = 4.0f;
  bool autoPlaceRequireBlock = true;
  bool autoPlaceOnlySneak = false;
  bool autoPlaceSwing = true;
  // FastUse
  bool fastUseEnabled = false;
  int fastUseKey = 0;
  float fastUseSpeed = 1.0f;    // 1-24
  // AutoRespawn
  bool autoRespawnEnabled = false;
  int autoRespawnKey = 0;
  float autoRespawnDelay = 0.0f;
  // Freelook (Toggle/Hold · First/Third/Reverse · Freelook/Snaplook)
  bool freeLookEnabled = false;
  int freeLookKey = 0;
  // NoJumpDelay
  bool noJumpDelayEnabled = false;
  int noJumpDelayKey = 0;
  bool noJumpDelayNotScaffold = true;
  bool noJumpDelayCombatOnly = false;
  // NoRotate (Silent/Cancel)
  bool noRotateEnabled = false;
  int noRotateKey = 0;
  int noRotateMode = 0;
  // Potions
  bool potionsEnabled = false;
  int potionsKey = 0;
  bool potionsAntiBlind = true;
  bool potionsAntiNausea = true;
  bool potionsAntiFatigue = true;
  bool potionsAntiSlowness = false;
  bool potionsHideParticles = true;
  bool potionsAutoClear = true;
  // MouseRawInput
  bool mouseRawEnabled = false;
  int mouseRawKey = 0;
  float mouseRawSensitivity = 1.0f;
  bool mouseRawBypass = true;
  // NameHider
  bool nameHiderEnabled = false;
  int nameHiderKey = 0;
  bool nameHiderSelf = true;
  bool nameHiderChat = true;
  bool nameHiderTags = true;
  // InventorySync (sin ajustes)
  bool inventorySyncEnabled = false;
  int inventorySyncKey = 0;

  // Legacy player helpers
  bool autoArmorEnabled = true;
  int autoArmorKey = 0;
  bool autoEatEnabled = false;
  int autoEatKey = 0;
  float autoEatThreshold = 14.0f;

  // --- RENDER ---
  // Players (antes ESP): 3 modos combinables (ESP / Chams / Soul Particles)
  // sobre jugadores, con y sin vision e invisibles, a traves de paredes.
  bool playersEnabled = false;
  int playersKey = 0;
  float playersOpacity = 80.0f;          // 0..100
  float playersRange = 64.0f;            // 8..128
  // Modo ESP: capas combinables.
  bool playersEspBox = true;             // Player ESP (caja 2D)
  bool playersEspHealth = true;          // Health Bar vertical con Outline
  float playersEspHealthWidth = 5.0f;    // 3..10 paso 0.5
  bool playersEspCorners = false;        // Corners 2D
  bool playersEspCorners3D = false;      // Corners 3D
  float playersEspCornersWidth = 2.0f;   // 1..5 paso 0.5
  bool playersEspRing = false;           // Ring en los pies
  bool playersEspHitbox = false;         // Hitbox 2D
  bool playersEspHitbox3D = false;       // Hitbox 3D
  bool playersEspInvis = true;           // ver invisibles
  // Modo Chams: cuerpo completo a traves de bloques.
  bool playersChamsEnabled = false;
  int playersChamsMode = 0;              // 0=Solid, 1=Glow, 2=Clouds, 3=Aurora
  // Modo Soul Particles: reservado (se implementa despues).
  bool playersSoulEnabled = false;

  // Fullbright
  bool fullbrightEnabled = true;
  int fullbrightKey = 0;

  // Tracers (visual.Tracers) — reescritura del id 'tracers' con la spec del JAR.
  int tracersPoint = 0;                  // 0=Head, 1=Body, 2=Feet
  float tracersRange = 64.0f;            // 8..256 paso 8
  bool tracersThroughWalls = true;
  bool tracersOnlyVisible = false;
  float tracersWidth = 2.0f;             // 0.5..5 paso 0.5
  int tracersColor = 0;                  // 0=Green,1=Red,2=Blue,3=Yellow,4=White,5=Aqua,6=Purple
  // TargetESP (visual.TargetESP): marca el objetivo mas cercano.
  bool targetEspEnabled = false;
  int targetEspKey = 0;
  int targetEspPoint = 0;                // 0=Head, 1=Body, 2=Feet
  float targetEspRange = 64.0f;          // 8..256 paso 8
  bool targetEspThroughWalls = true;
  bool targetEspOnlyVisible = false;
  float targetEspWidth = 2.0f;           // 0.5..5 paso 0.5
  int targetEspColor = 0;                // 0=Green,1=Red,2=Blue,3=Yellow,4=White,5=Aqua,6=Purple
  // MobESP (visual.MobESP): aristas de mobs con filtros por tipo.
  bool mobEspEnabled = false;
  int mobEspKey = 0;
  bool mobEspHostile = true;
  bool mobEspPassive = false;
  bool mobEspPlayers = false;
  bool mobEspRainbow = false;
  float mobEspR = 255.0f;
  float mobEspG = 0.0f;
  float mobEspB = 0.0f;
  float mobEspRange = 30.0f;             // 5..100 paso 5
  // ItemESP (visual.ItemESP): cajas de objetos en el suelo.
  bool itemEspEnabled = false;
  int itemEspKey = 0;
  bool itemEspFilled = false;
  bool itemEspRainbow = false;
  float itemEspR = 255.0f;
  float itemEspG = 255.0f;
  float itemEspB = 0.0f;
  float itemEspRange = 30.0f;            // 5..100 paso 5
  // ChestESP (visual.ChestESP): contenedores con alpha por tier.
  bool chestEspEnabled = false;
  int chestEspKey = 0;
  int chestEspMode = 1;                  // 0=Normal, 1=Legit, 2=Blatant
  bool chestEspRainbow = false;
  bool chestEspMaxPower = false;
  float chestEspR = 255.0f;
  float chestEspG = 200.0f;
  float chestEspB = 60.0f;
  // BedESP (visual.BedESP)
  bool bedEspEnabled = false;
  int bedEspKey = 0;
  float bedEspRange = 10.0f;             // 2..30 paso 1
  float bedEspRate = 0.4f;               // 0.1..3.0 paso 0.1 (segundos entre escaneos)
  bool bedEspFirstOnly = false;
  bool bedEspRainbow = false;
  float bedEspR = 255.0f;
  float bedEspG = 255.0f;
  float bedEspB = 255.0f;
  float bedEspAlpha = 120.0f;            // 0..255
  // SignESP (visual.SignESP)
  bool signEspEnabled = false;
  int signEspKey = 0;
  bool signEspRainbow = false;
  float signEspR = 255.0f;
  float signEspG = 255.0f;
  float signEspB = 0.0f;
  float signEspRange = 30.0f;            // 5..100 paso 5
  // TNTTimer (visual.TNTTimer)
  bool tntTimerEnabled = false;
  int tntTimerKey = 0;
  float tntTimerRange = 50.0f;           // 10..100 paso 5
  bool tntTimerBackground = true;
  bool tntTimerColorByTime = true;
  float tntTimerHeight = 0.5f;           // 0..3 paso 0.1
  float tntTimerR = 255.0f;
  float tntTimerG = 255.0f;
  float tntTimerB = 0.0f;
  // KillEffect (visual.KillEffect): efectos al matar al objetivo de la mira.
  bool killEffectEnabled = false;
  int killEffectKey = 0;
  bool killEffectLightning = true;
  bool killEffectBlood = true;
  bool killEffectExplosion = true;
  bool killEffectSoul = true;
  int killEffectSoulMode = 0; // 0=Ascending Soul, 1=Soul Vortex, 2=Dark Wisps
  bool killEffectSoulSound = true;

  // Inspect Item (inspeccion de espada con animacion CS:GO)
  bool inspectItemEnabled = false;
  int inspectItemKey = 0x46; // 'F'
  float inspectItemSpeed = 1.0f; // 0.5 .. 2.0
  bool inspectItemOnlySword = true;
  // BreadCrumbs (visual.BreadCrumbs): estela del jugador con duracion y splines.
  bool breadCrumbsEnabled = false;
  int breadCrumbsKey = 0;
  float breadCrumbsDuration = 3.5f;      // 1..10 paso 0.5 (s)
  float breadCrumbsLineWidth = 2.5f;     // 1..6 paso 0.5
  bool breadCrumbsSmooth = true;         // Catmull-Rom (def ON)
  bool breadCrumbsRainbow = true;        // def ON en el JAR
  float breadCrumbsR = 0.0f;
  float breadCrumbsG = 255.0f;
  float breadCrumbsB = 180.0f;
  // PlayerTrail (visual.PlayerTrail): estela por numero de puntos con fade.
  bool playerTrailEnabled = false;
  int playerTrailKey = 0;
  bool playerTrailFade = true;           // def ON
  bool playerTrailRainbow = false;
  float playerTrailR = 0.0f;
  float playerTrailG = 255.0f;
  float playerTrailB = 200.0f;
  float playerTrailLineWidth = 2.0f;     // 0.5..8 paso 0.5
  float playerTrailMaxPoints = 100.0f;   // 10..500 paso 10
  // JumpCircles (visual.JumpCircles): anillo al saltar.
  bool jumpCirclesEnabled = false;
  int jumpCirclesKey = 0;
  float jumpCirclesMaxRadius = 2.4f;     // 1..5 paso 0.2 (m)
  float jumpCirclesRingWidth = 0.35f;    // 0.1..1 paso 0.05 (m)
  float jumpCirclesFadeSpeed = 3.5f;     // 1..10 paso 0.5
  bool jumpCirclesRainbow = false;
  float jumpCirclesR = 0.0f;
  float jumpCirclesG = 220.0f;
  float jumpCirclesB = 255.0f;
  // Trajectories (visual.Trajectories): prediccion del arco (arco/cana de pesca).
  bool trajectoriesEnabled = false;
  int trajectoriesKey = 0;
  bool trajLine = true;
  bool trajPoints = true;
  float trajStepSize = 0.05f;            // 0.01..0.2 paso 0.01
  float trajR = 255.0f;
  float trajG = 255.0f;
  float trajB = 255.0f;
  float trajA = 255.0f;
  // Explosions (visual.Explosions): anillos de la TNT cebada.
  bool explosionsEnabled = false;
  int explosionsKey = 0;
  bool explosionsBlastRing = true;
  bool explosionsDamageRing = true;
  bool explosions2D = false;
  float explosionsR = 255.0f;
  float explosionsG = 255.0f;
  float explosionsB = 0.0f;
  float explosionsA = 128.0f;
  bool explosionsRainbow = false;
  // ItemPhysics (visual.ItemPhysics): giro de los objetos del suelo.
  bool itemPhysicsEnabled = false;
  int itemPhysicsKey = 0;
  float itemPhysicsSpinSpeed = 1.0f;     // 0.1..3.0 paso 0.1
  // NoHurtCam (visual.NoHurtCam): quita el flash rojo del daño.
  bool visualNoHurtCamEnabled = false;
  int visualNoHurtCamKey = 0;
  bool visualNoHurtCamRemoveFlash = true;   // "Remove flash" (def ON)
  // BedPlates (visual.BedPlates): placas de informacion sobre las camas.
  bool bedPlatesEnabled = false;
  int bedPlatesKey = 0;
  float bedPlatesDistance = 48.0f;       // 10..96 paso 2
  float bedPlatesScale = 1.0f;           // 0.5..2.5 paso 0.1
  bool bedPlatesShowPlates = true;
  bool bedPlatesShowDefense = true;
  bool bedPlatesShowTool = true;
  bool bedPlatesShowDistance = true;
  bool bedPlatesShowBox = true;
  int bedPlatesBoxColor = 0;             // 0=Team Color, 1=Client Theme, 2=Rainbow
  // Nametags (visual.NameTags): etiqueta propia sobre la cabeza con armadura,
  // vida y objeto en mano. Sigue el lenguaje del navbar + notificaciones.
  bool nametagEnabled = false;
  int nametagKey = 0;
  float nametagScale = 1.0f;             // 0.5..2.0 paso 0.1
  float nametagRange = 48.0f;            // 8..128 paso 2 (0 = sin limite en JAR, aqui clamp)
  int nametagColorMode = 0;              // 0=Tema, 1=Personalizado
  float nametagR = 255.0f;
  float nametagG = 255.0f;
  float nametagB = 255.0f;
  bool nametagShowHealthBar = true;
  bool nametagShowHealthNumber = true;
  bool nametagShowArmor = true;
  bool nametagShowHeld = true;
  bool nametagBackground = true;         // Rect de fondo estilo navbar
  bool nametagHideVanilla = true;        // oculta etiqueta vanilla
  bool nametagOnlyVisible = false;
  bool nametagShowDistance = false;
  bool nametagGlow = true;               // resplandor alrededor de la placa

  // Indicators (radar de proyectiles entrantes). Los cuatro campos siguientes
  // son transitorios: los rellena SlinkyVisual::BuildMapped desde las opciones
  // del modulo y no se serializan.
  bool indicatorsEnabled = false;
  int indicatorsKey = 0;
  bool indicatorsThreatOnly = true;
  float indicatorsRange = 48.0f;
  bool indicatorsShowArrow = true;
  bool indicatorsShowFireball = true;
  bool indicatorsShowPearl = true;
  float indicatorsScale = 1.0f;      // multiplicador de tamano (1 = Slinky 2.0)
  float indicatorsRadius = 1.0f;     // multiplicador del anillo (1 = Slinky 50)

  // Tracers
  bool tracersEnabled = false;
  int tracersKey = 0;

  // Freecam
  bool freecamEnabled = false;
  int freecamKey = 0;

  // --- VISUAL (spec JAR net.enterprise.client.module.visual) ---
  // CustomFOV (visual.CustomFOV): FOV fijo + boost al esprintar.
  bool visualFovEnabled = false;
  int visualFovKey = 0;
  float visualFov = 100.0f;              // 30..130
  bool visualFovDynamic = false;         // "Dynamic sprint FOV"
  float visualFovSprintBoost = 10.0f;    // 0..30
  // Zoom (visual.Zoom): FOV con la rueda del raton.
  bool visualZoomEnabled = false;
  int visualZoomKey = 0;
  float visualZoomStartFov = 60.0f;      // 30..110
  float visualZoomMinFov = 20.0f;        // 10..60
  float visualZoomStep = 5.0f;           // 1..15
  // NoBob (visual.NoBob): sin balanceo de camara (sin opciones).
  bool visualNoBobEnabled = false;
  int visualNoBobKey = 0;
  // FullBright (reescritura del id 'fullbright' con los modos del JAR).
  int visualBrightMode = 0;              // 0=Gamma, 1=Potion
  float visualBrightLevel = 10.0f;       // 1..50 paso 0.5
  bool visualBrightPotionVisible = true; // "Potion Visible"
  // HurtCam (visual.HurtCam): quita flash/sacudida de daño.
  bool visualHurtCamEnabled = false;
  int visualHurtCamKey = 0;
  bool visualHurtCamNoDeathCam = false;  // "No Death Cam"
  // Ambience (visual.Ambience): hora y clima del mundo.
  bool visualAmbienceEnabled = false;
  int visualAmbienceKey = 0;
  float visualAmbienceTime = 12000.0f;   // 0..24000 paso 250
  int visualAmbienceWeather = 0;         // 0=Clear, 1=Rain, 2=Thunder
  // CoordsHUD (visual.CoordsHUD): lineas de informacion configurables.
  bool visualCoordsEnabled = false;
  int visualCoordsKey = 0;
  bool visualCoordsShowCoords = true;
  bool visualCoordsShowDirection = true;
  bool visualCoordsShowBiome = true;
  bool visualCoordsShowFps = true;
  bool visualCoordsShowCps = true;
  bool visualCoordsShowSpeed = false;
  float visualCoordsX = 2.0f;            // 0..100
  float visualCoordsY = 2.0f;            // 0..100
  bool visualCoordsBackground = true;
  // Watermark (visual.Watermark): marca de agua con estilos y color.
  bool visualWmEnabled = false;
  int visualWmKey = 0;
  int visualWmStyle = 0;                 // 0=Rise 6.9.5, 1=Rise Classic, 2=Simple
  int visualWmColor = 0;                 // 0=Rise Cyan, 1=Rise Purple, 2=Astolfo, 3=Rainbow, 4=Chroma
  bool visualWmShowFps = true;
  bool visualWmShowBps = true;
  float visualWmX = 3.0f;                // 0..100
  float visualWmY = 3.0f;                // 0..100
  float visualWmScale = 1.0f;            // 0.5..2 paso 0.05
  // --- WORLD ---
  // Auto Drain
  bool autoDrainEnabled = false;
  int autoDrainKey = 0;

  // Auto MLG
  bool autoMlgEnabled = false;
  int autoMlgKey = 0;

  // Anchor Macro
  bool anchorMacroEnabled = false;
  int anchorMacroKey = 0;

  // --- MISC ---
  // AutoText
  bool autoTextEnabled = false;
  int autoTextKey = 0;

  // AntiVoid (spec JAR player.AntiVoid; vive en PLAYER)
  // Modo: 0=Collision, 1=Packet Bounce, 2=Teleport
  bool antiVoidEnabled = true;
  int antiVoidKey = 0;
  int antiVoidMode = 0;
  float antiVoidFallDistance = 5.0f;
  float antiVoidTriggerY = 2.0f;
  bool antiVoidMessage = true;

  // Perfiles y disposición persistente de las ventanas flotantes.
  // No se presupone ningún perfil ni identidad de demostración.
  std::string activeProfile;
  std::string username;

  // SlinkyCombat: toggles que no existian en este cliente + blob de opciones
  // de los 17 modulos portados del JAR.
  bool slinkyAutoClickerEnabled = false;
  int slinkyAutoClickerKey = 0;
  bool slinkyTimerRangeEnabled = false;
  int slinkyTimerRangeKey = 0;
  bool slinkyWeaponsEnabled = false;
  int slinkyWeaponsKey = 0;
  bool noItemReleaseEnabled = false;
  int noItemReleaseKey = 0;
  std::string slinkyCombatCfg;
  bool slinkyFastAccelEnabled = false;
  int slinkyFastAccelKey = 0;
  bool slinkyNullMoveEnabled = false;
  int slinkyNullMoveKey = 0;
  bool slinkyStrafeEnabled = false;
  int slinkyStrafeKey = 0;
  std::string slinkyMovementCfg;
  // SlinkyPlayer: toggles nuevos (los demas reutilizan los campos historicos
  // de fastPlace/blink/bridgeAssist/etc.) + blob de opciones de los 20 modulos.
  bool autoSoupEnabled = false;
  int autoSoupKey = 0;
  bool refillEnabled = false;
  int refillKey = 0;
  bool fakeLagEnabled = false;
  int fakeLagKey = 0;
  bool friendsEnabled = false;
  int friendsKey = 0;
  bool teamsEnabled = false;
  int teamsKey = 0;
  bool debugEnabled = false;
  int debugKey = 0;
  bool pingFixEnabled = false;
  int pingFixKey = 0;
  bool blockInEnabled = false;
  int blockInKey = 0;
  bool noUseDelayEnabled = false;
  int noUseDelayKey = 0;
  std::string slinkyPlayerCfg;
  // SlinkyVisual: toggles nuevos (los demas reutilizan campos historicos:
  // players/chestEsp/itemEsp/nametag/trajectories/indicators/freeLook/
  // visualNoHurtCam) + blob de opciones de los 15 modulos RENDER.
  bool chamsEnabled = false;
  int chamsKey = 0;
  bool blockEspEnabled = false;
  int blockEspKey = 0;
  bool antiDebuffEnabled = false;
  int antiDebuffKey = 0;
  bool pointersEnabled = false;
  int pointersKey = 0;
  std::string slinkyVisualCfg;
  // SlinkyWorld: toggle nuevo (safewalk/autotool/fastmine reutilizan campos
  // historicos) + blob de opciones de los 4 modulos WORLD.
  bool itemUseFixEnabled = false;
  int itemUseFixKey = 0;
  std::string slinkyWorldCfg;
  // Slinky "Name Tags" renombrado a NametagsV2: toggle propio para no pisar el
  // modulo Nametags del cliente (Settings::nametagEnabled).
  bool slinkyNameTagsV2Enabled = false;
  int slinkyNameTagsV2Key = 0;

  struct WindowLayout {
    float x;
    float y;
    float width;
    float height;
  };
  WindowLayout clickGuiLayout { 20.0f, 52.0f, 320.0f, 204.0f };   // Combat
  WindowLayout movementLayout { 356.0f, 52.0f, 320.0f, 204.0f };  // Movement
  WindowLayout playerLayout   { 692.0f, 52.0f, 320.0f, 168.0f };  // Player
  WindowLayout renderLayout   { 20.0f, 272.0f, 320.0f, 204.0f };  // Render
  WindowLayout worldLayout    { 356.0f, 272.0f, 320.0f, 168.0f }; // World
  WindowLayout miscLayout     { 692.0f, 272.0f, 320.0f, 132.0f }; // Misc
  WindowLayout keybindLayout  { 290.0f, 52.0f, 360.0f, 440.0f };
  WindowLayout profileLayout  { 500.0f, 52.0f, 280.0f, 440.0f };
  WindowLayout themeLayout    { 710.0f, 52.0f, 290.0f, 510.0f };
  // Permite migrar una sola vez diseños antiguos sin perder disposiciones
  // ajustadas por el usuario a partir de la versión actual.
  int visualLayoutRevision = 7;
};

namespace Config {
void Save(const Settings& s, const std::string& path = "cloudclient.cfg");
void Load(Settings& s, const std::string& path = "cloudclient.cfg");

// Estado completo en el formato plano historico (`clave=valor` por linea,
// incluidos los blobs slinky*Cfg). Save() lo escribe en disco y estas dos
// funciones permiten incrustarlo en un perfil JSON sin pasar por un archivo
// temporal. LoadStateFromString aplica ademas las migraciones/sincronizaciones
// que hace Load().
std::string SerializeState(const Settings& s);
void LoadStateFromString(Settings& s, const std::string& text);

// Perfil compatible con OpenSlinky. Escribe un JSON con los nombres de modulo
// de Slinky en la raiz, un bloque `modules` por id y una copia `cloud_client`
// del estado plano para no perder NINGUN ajuste propio al importar/exportar.
bool SaveSlinkyProfile(const Settings& s, const std::string& path);
bool LoadSlinkyProfile(Settings& s, const std::string& path);

// Huella FNV-1a de TODO el estado persistido. Sirve para detectar cambios sin
// comparar campo a campo: la usa el autoguardado (Client::TickLoop) y asi no
// se escribe el archivo si nada ha cambiado de verdad.
size_t Fingerprint(const Settings& s);
} // namespace Config
