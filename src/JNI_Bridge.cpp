#include "JNI_Bridge.h"
#include "Modules/PacketEngine.h"
#include "Util/I18n.h"
#include "Util/Random.h"
#include "java/CloudClientPacketHandler_bytes.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace JNI {

static JavaVM* g_vm = nullptr;
static thread_local JNIEnv* t_env = nullptr;
static std::string g_status = T("no iniciado");

// Mappings resueltos (1.8.9)
static jclass g_minecraftClass = nullptr;
static jmethodID g_getMinecraft = nullptr;
static jobject g_minecraft = nullptr;
static jfieldID g_fThePlayer = nullptr;
static jfieldID g_fTheWorld = nullptr;
static jfieldID g_fCurrentScreen = nullptr;
static jfieldID g_fRightClickDelay = nullptr;
static jfieldID g_fObjectMouseOver = nullptr;

// Campos de World y List
static jfieldID g_fPlayerEntities = nullptr;
static jclass g_listClass = nullptr;
static jmethodID g_listSize = nullptr;
static jmethodID g_listGet = nullptr;

// MovingObjectPosition
static jfieldID g_fEntityHit = nullptr;

// org.lwjgl.input.Mouse
static jclass g_mouseClass = nullptr;
static jmethodID g_setGrabbed = nullptr;
static jmethodID g_isGrabbed = nullptr;
static jmethodID g_getDX = nullptr;
static jmethodID g_getDY = nullptr;
static jfieldID g_fMouseDx = nullptr;   // campos estaticos dx/dy de LWJGL 2
static jfieldID g_fMouseDy = nullptr;
// Implementaciones nativas originales de getDX/getDY (lwjgl.dll)
static void* s_realGetDX = nullptr;
static void* s_realGetDY = nullptr;
// 0 = normal, 1 = congelado (menu), 2 = captura (Free Look). Se escribe desde
// el hilo del cliente y se lee desde el hook nativo de LWJGL.
static std::atomic<int> s_mouseMode{0};
static std::atomic<int> s_captureDX{0};
static std::atomic<int> s_captureDY{0};

// Free Look: entidad dummy usada como renderViewEntity. La camara usa su
// posicion/rotacion mientras el jugador (cuerpo) conserva la suya.
static jobject g_flDummy = nullptr;
static jobject g_flSavedView = nullptr;
static jclass g_flEntityClass = nullptr;
static jmethodID g_flSetView = nullptr;
static jmethodID g_flGetView = nullptr;
static jmethodID g_flCtor = nullptr;
static jmethodID g_flEyeHeight = nullptr;
static jfieldID g_flPosX = nullptr, g_flPosY = nullptr, g_flPosZ = nullptr;
static jfieldID g_flPrevX = nullptr, g_flPrevY = nullptr, g_flPrevZ = nullptr;
static jfieldID g_flLastX = nullptr, g_flLastY = nullptr, g_flLastZ = nullptr;
static jfieldID g_flYaw = nullptr, g_flPitch = nullptr;
static jfieldID g_flPrevYaw = nullptr, g_flPrevPitch = nullptr;
static float g_flDummyEye = 1.62f;

static bool g_resolved = false;
static bool g_isObfuscated = false;

// ===========================================================================
//  CAPA TOLERANTE DE NOMBRES DE MIEMBROS (MCP / SRG / notch)
// ===========================================================================
// Un runtime puede nombrar los miembros de tres maneras:
//   * MCP   (`posX`)           -> cliente deobfuscado de desarrollo,
//   * SRG   (`field_70165_t`)  -> **Forge en PRODUCCION: Lunar Client + Forge**,
//   * notch (`s`)              -> vanilla ofuscado 1.8.9 / Lunar sin Forge.
// El bridge pregunta con el nombre que conoce (casi siempre MCP o SRG); esta capa
// completa la resolucion en TRES pasos:
//   1) el nombre recibido tal cual,
//   2) la tabla MCP -> SRG 1.8.9 de abajo,
//   3) descubrimiento por FIRMA entre los miembros declarados: en Forge/Lunar+
//      Forge los nombres de TIPO siguen siendo MCP, asi que la firma identifica
//      `getHeldItem`, `inventory`, `currentScreen`... sin saber su nombre.
// Si el paso 3 encuentra VARIOS candidatos se descarta (fail-open: el modulo se
// apaga solo) antes que devolver el valor de otro miembro. Los aciertos se
// cachean por (clase, firma, static) para no repetir reflexion cada frame.
// ===========================================================================
struct SrgPair { const char* mcp; const char* srg; };

// MCP -> SRG (1.8.9). Solo entradas verificadas: lo que falte lo cubre el paso 3.
static const SrgPair kFieldSrg[] = {
  { "posX", "field_70165_t" }, { "posY", "field_70163_u" }, { "posZ", "field_70161_v" },
  { "prevPosX", "field_70169_q" }, { "prevPosY", "field_70167_r" },
  { "prevPosZ", "field_70166_s" },
  { "lastTickPosX", "field_70142_S" }, { "lastTickPosY", "field_70137_T" },
  { "lastTickPosZ", "field_70136_U" },
  { "motionX", "field_70159_w" }, { "motionY", "field_70181_x" },
  { "motionZ", "field_70179_y" },
  { "rotationYaw", "field_70177_z" }, { "rotationPitch", "field_70125_A" },
  { "renderYawOffset", "field_70761_aq" },
  { "onGround", "field_70122_E" }, { "fallDistance", "field_70073_R" },
  { "hurtTime", "field_70737_aN" }, { "deathTime", "field_70725_aQ" },
  { "maxHurtTime", "field_70738_aO" }, { "ticksExisted", "field_70173_aa" },
  { "isDead", "field_70729_aU" }, { "boundingBox", "field_70121_D" },
  { "thePlayer", "field_71439_g" }, { "theWorld", "field_71441_e" },
  { "gameSettings", "field_71474_y" }, { "currentScreen", "field_71462_r" },
  { "rightClickDelayTimer", "field_71467_ac" }, { "objectMouseOver", "field_71476_x" },
  { "playerEntities", "field_73010_i" }, { "loadedEntityList", "field_72996_f" },
  { "fovSetting", "field_74334_X" }, { "keyBindSprint", "field_151444_V" },
  { "pressed", "field_74513_e" }, { "inventory", "field_71071_by" },
  { "armorInventory", "field_70460_b" }, { "currentItem", "field_70461_c" },
  { "fuse", "field_70516_a" },
  // Verificado en el volcado REAL del cliente del usuario (Lunar+Forge): en
  // GameSettings, field_74320_O:int va entre field_74319_N:boolean y
  // field_74330_P:boolean, que es la posicion de `thirdPersonView`.
  { "thirdPersonView", "field_74320_O" },
};

static const SrgPair kMethodSrg[] = {
  { "isSprinting", "func_70051_ag" }, { "setSprinting", "func_70031_b" },
  { "isSneaking", "func_70093_af" }, { "isInvisible", "func_82150_aj" },
  { "isBurning", "func_70027_ad" }, { "canEntityBeSeen", "func_70685_l" },
  { "getEntityBoundingBox", "func_174813_aQ" }, { "getBrightness", "func_70013_c" },
  { "getEyeHeight", "func_70047_e" }, { "getEntityId", "func_145782_y" },
  // FOV REAL de la proyeccion: EntityRenderer.getFovModifier(float, boolean),
  // privado en 1.8.9 (func_78481_a). JNI ignora el modificador de acceso.
  { "getFovModifier", "func_78481_a" },
  { "getHealth", "func_110143_aJ" }, { "getMaxHealth", "func_110138_aP" },
  { "getTotalArmorValue", "func_70632_bB" }, { "getFoodStats", "func_71024_bL" },
  { "getFoodLevel", "func_75116_a" }, { "getHeldItem", "func_70694_bm" },
  { "getCurrentItem", "func_70448_g" }, { "getStackInSlot", "func_70301_a" },
  { "isUsingItem", "func_71039_bw" }, { "swingItem", "func_71038_i" },
  { "getKeyCode", "func_151463_i" }, { "setKeyBindState", "func_74510_a" },
  { "rayTraceBlocks", "func_72933_a" }, { "getBlock", "func_147439_a" },
  { "isAirBlock", "func_147437_c" }, { "attackEntity", "func_78764_a" },
  { "clickBlock", "func_180511_b" }, { "sendUseItem", "func_78769_a" },
  { "getLookVec", "func_70676_i" }, { "getAITarget", "func_70638_az" },
  { "getDistanceToEntity", "func_70032_d" },
  // Potions / Ambience / inventario (usados por los modulos de esos lotes).
  { "isPotionActive", "func_70644_a" }, { "removePotionEffect", "func_70690_d" },
  { "removePotionEffectClient", "func_70695_c" }, { "getPotionID", "func_76456_a" },
  { "getWorldTime", "func_72820_D" }, { "setWorldTime", "func_72877_b" },
  { "isRaining", "func_72896_J" }, { "isThundering", "func_72911_I" },
  { "getItemInUseCount", "func_71052_bv" }, { "getItemInUseDuration", "func_71057_bx" },
  { "getItemDamage", "func_77960_j" }, { "getMaxDamage", "func_77958_k" },
  { "setDead", "func_70106_y" }, { "isOnLadder", "func_70617_f_" },
  { "isInLava", "func_180799_ab" }, { "getAbsorptionAmount", "func_110139_bj" },
  { "getDisplayName", "func_145748_c_" }, { "getUnformattedText", "func_150260_c" },
};

static const char* SrgOf(const SrgPair* table, std::size_t n, const char* name) {
  if (!name) return nullptr;
  for (std::size_t i = 0; i < n; ++i) {
    if (std::strcmp(table[i].mcp, name) == 0) return table[i].srg;
  }
  return nullptr;
}
#define SRG_OF(table, name) SrgOf(table, sizeof(table) / sizeof(table[0]), name)

// Descriptor JNI -> nombre de tipo con puntos ("net.minecraft.util.FoodStats"),
// que es como se llaman los tipos en un runtime MCP/Forge.
static std::string TypeNameFromDescriptor(const char* s, int& i) {
  if (!s) return std::string();
  switch (s[i]) {
  case 'Z': ++i; return "boolean";
  case 'B': ++i; return "byte";
  case 'C': ++i; return "char";
  case 'S': ++i; return "short";
  case 'I': ++i; return "int";
  case 'J': ++i; return "long";
  case 'F': ++i; return "float";
  case 'D': ++i; return "double";
  case 'V': ++i; return "void";
  case 'L': {
    ++i;
    std::string out;
    while (s[i] && s[i] != ';') {
      const char c = s[i++];   // AVANZA SIEMPRE: sin esto, '/' se repetia sin fin
      out += (c == '/' ? '.' : c);
    }
    if (s[i] == ';') ++i;
    return out;
  }
  case '[':
    ++i;
    return TypeNameFromDescriptor(s, i) + "[]";
  default:
    ++i;
    return std::string();
  }
}

static bool DescriptorMatches(const char* sig, const std::vector<std::string>& params,
                             const std::string& ret) {
  if (!sig || sig[0] != '(') return false;
  int i = 1;
  std::vector<std::string> want;
  while (sig[i] && sig[i] != ')') {
    const int before = i;
    want.push_back(TypeNameFromDescriptor(sig, i));
    // Red de seguridad: un descriptor invalido no puede dejar el parser girando.
    if (i == before) return false;
  }
  if (sig[i] != ')') return false;
  ++i;
  if (TypeNameFromDescriptor(sig, i) != ret) return false;
  if (want.size() != params.size()) return false;
  for (std::size_t k = 0; k < want.size(); ++k) {
    if (want[k] != params[k]) return false;
  }
  return true;
}

static bool DescriptorIsType(const char* sig, const std::string& type) {
  if (!sig || sig[0] == '(') return false;
  int i = 0;
  return TypeNameFromDescriptor(sig, i) == type;
}

// Nombre binario con puntos de una clase (para cachear descubrimientos).
static std::string ClassNameOf(JNIEnv* env, jclass cls) {
  if (!env || !cls) return std::string();
  jclass cCls = env->FindClass("java/lang/Class");
  jmethodID mName = cCls ? env->GetMethodID(cCls, "getName", "()Ljava/lang/String;") : nullptr;
  std::string out;
  if (mName) {
    jstring js = (jstring)env->CallObjectMethod(cls, mName);
    if (js && !env->ExceptionCheck()) {
      const char* u = env->GetStringUTFChars(js, nullptr);
      if (u) {
        out = u;
        env->ReleaseStringUTFChars(js, u);
      }
    } else {
      env->ExceptionClear();
    }
    if (js) env->DeleteLocalRef(js);
  } else {
    env->ExceptionClear();
  }
  if (cCls) env->DeleteLocalRef(cCls);
  return out;
}

// Paso 3 para CAMPOS: el unico campo declarado (estatico o no segun `wantStatic`)
// cuyo tipo coincida con la firma. 0 o varios candidatos -> nullptr (fail-open).
static jfieldID DiscoverField(JNIEnv* env, jclass cls, const char* sig, bool wantStatic) {
  if (!env || !cls || !sig) return nullptr;
  jclass cCls = env->FindClass("java/lang/Class");
  jclass fCls = env->FindClass("java/lang/reflect/Field");
  jclass mCls = env->FindClass("java/lang/reflect/Modifier");
  jclass aCls = env->FindClass("java/lang/reflect/AccessibleObject");
  jmethodID mGet = cCls ? env->GetMethodID(cCls, "getDeclaredFields",
                                           "()[Ljava/lang/reflect/Field;") : nullptr;
  jmethodID mType = fCls ? env->GetMethodID(fCls, "getType", "()Ljava/lang/Class;") : nullptr;
  jmethodID mMods = fCls ? env->GetMethodID(fCls, "getModifiers", "()I") : nullptr;
  jmethodID mIsStatic = mCls ? env->GetStaticMethodID(mCls, "isStatic", "(I)Z") : nullptr;
  jmethodID mSetAcc = aCls ? env->GetMethodID(aCls, "setAccessible", "(Z)V") : nullptr;
  jfieldID found = nullptr;
  int matches = 0;
  jobjectArray arr = mGet ? (jobjectArray)env->CallObjectMethod(cls, mGet) : nullptr;
  if (arr && !env->ExceptionCheck()) {
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n; ++i) {
      jobject f = env->GetObjectArrayElement(arr, i);
      if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      bool isStatic = false;
      if (mMods && mIsStatic) {
        const jint mo = env->CallIntMethod(f, mMods);
        if (!env->ExceptionCheck()) {
          isStatic = env->CallStaticBooleanMethod(mCls, mIsStatic, mo) != 0;
        } else {
          env->ExceptionClear();
        }
      }
      if (isStatic != wantStatic) { env->DeleteLocalRef(f); continue; }
      jobject t = mType ? env->CallObjectMethod(f, mType) : nullptr;
      if (t && !env->ExceptionCheck()) {
        if (DescriptorIsType(sig, ClassNameOf(env, (jclass)t))) {
          if (mSetAcc) {
            env->CallVoidMethod(f, mSetAcc, (jboolean)true);
            if (env->ExceptionCheck()) env->ExceptionClear();
          }
          jfieldID fid = env->FromReflectedField(f);
          if (fid && !env->ExceptionCheck()) {
            found = fid;
            ++matches;
          } else {
            env->ExceptionClear();
          }
        }
        env->DeleteLocalRef(t);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(f);
    }
    env->DeleteLocalRef(arr);
  } else {
    env->ExceptionClear();
  }
  if (fCls) env->DeleteLocalRef(fCls);
  if (mCls) env->DeleteLocalRef(mCls);
  if (aCls) env->DeleteLocalRef(aCls);
  if (cCls) env->DeleteLocalRef(cCls);
  if (matches != 1) return nullptr;   // 0 o ambiguo: mejor fallar que acertar mal
  return found;
}

// Paso 3 para METODOS: el unico metodo declarado cuya firma (tipos de parametro
// + tipo de retorno, comparados como nombres de tipo MCP) coincida.
static jmethodID DiscoverMethod(JNIEnv* env, jclass cls, const char* sig, bool wantStatic) {
  if (!env || !cls || !sig || sig[0] != '(') return nullptr;
  jclass cCls = env->FindClass("java/lang/Class");
  jclass mCls = env->FindClass("java/lang/reflect/Method");
  jclass modCls = env->FindClass("java/lang/reflect/Modifier");
  jclass aCls = env->FindClass("java/lang/reflect/AccessibleObject");
  jmethodID mGet = cCls ? env->GetMethodID(cCls, "getDeclaredMethods",
                                           "()[Ljava/lang/reflect/Method;") : nullptr;
  jmethodID mParams = mCls ? env->GetMethodID(mCls, "getParameterTypes",
                                              "()[Ljava/lang/Class;") : nullptr;
  jmethodID mRet = mCls ? env->GetMethodID(mCls, "getReturnType", "()Ljava/lang/Class;") : nullptr;
  jmethodID mMods = mCls ? env->GetMethodID(mCls, "getModifiers", "()I") : nullptr;
  jmethodID mIsStatic = modCls ? env->GetStaticMethodID(modCls, "isStatic", "(I)Z") : nullptr;
  jmethodID mSetAcc = aCls ? env->GetMethodID(aCls, "setAccessible", "(Z)V") : nullptr;
  jmethodID found = nullptr;
  int matches = 0;
  jobjectArray arr = mGet ? (jobjectArray)env->CallObjectMethod(cls, mGet) : nullptr;
  if (arr && !env->ExceptionCheck()) {
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n; ++i) {
      jobject m = env->GetObjectArrayElement(arr, i);
      if (!m || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      bool isStatic = false;
      if (mMods && mIsStatic) {
        const jint mo = env->CallIntMethod(m, mMods);
        if (!env->ExceptionCheck()) {
          isStatic = env->CallStaticBooleanMethod(modCls, mIsStatic, mo) != 0;
        } else {
          env->ExceptionClear();
        }
      }
      if (isStatic != wantStatic) { env->DeleteLocalRef(m); continue; }
      bool ok = (mParams != nullptr) && (mRet != nullptr);
      std::vector<std::string> params;
      std::string ret;
      jobjectArray pa = mParams ? (jobjectArray)env->CallObjectMethod(m, mParams) : nullptr;
      if (pa && !env->ExceptionCheck()) {
        const jsize np = env->GetArrayLength(pa);
        for (jsize k = 0; k < np && ok; ++k) {
          jobject pt = env->GetObjectArrayElement(pa, k);
          if (pt && !env->ExceptionCheck()) {
            params.push_back(ClassNameOf(env, (jclass)pt));
            env->DeleteLocalRef(pt);
          } else {
            env->ExceptionClear();
            ok = false;
          }
        }
        env->DeleteLocalRef(pa);
      } else {
        env->ExceptionClear();
        ok = false;
      }
      if (ok) {
        jobject rt = env->CallObjectMethod(m, mRet);
        if (rt && !env->ExceptionCheck()) {
          ret = ClassNameOf(env, (jclass)rt);
          if (!DescriptorMatches(sig, params, ret)) ok = false;
          env->DeleteLocalRef(rt);
        } else {
          env->ExceptionClear();
          ok = false;
        }
      }
      if (ok) {
        if (mSetAcc) {
          env->CallVoidMethod(m, mSetAcc, (jboolean)true);
          if (env->ExceptionCheck()) env->ExceptionClear();
        }
        jmethodID mid = env->FromReflectedMethod(m);
        if (mid && !env->ExceptionCheck()) {
          found = mid;
          ++matches;
        } else {
          env->ExceptionClear();
        }
      }
      env->DeleteLocalRef(m);
    }
    env->DeleteLocalRef(arr);
  } else {
    env->ExceptionClear();
  }
  if (mCls) env->DeleteLocalRef(mCls);
  if (modCls) env->DeleteLocalRef(modCls);
  if (aCls) env->DeleteLocalRef(aCls);
  if (cCls) env->DeleteLocalRef(cCls);
  if (matches != 1) return nullptr;
  return found;
}

// --- Entradas publicas de la capa -------------------------------------------
// El cache guarda TAMBIEN los fallos (nullptr): el paso 3 es caro (reflexion) y
// el resultado no cambia para una clase ya cargada, asi que se intenta una vez.
static std::map<std::string, jfieldID>& FieldCache() {
  static std::map<std::string, jfieldID> c;
  return c;
}
static std::map<std::string, jmethodID>& MethodCache() {
  static std::map<std::string, jmethodID> c;
  return c;
}
static std::mutex& MemberCacheMutex() {
  static std::mutex m;
  return m;
}

static jfieldID MemberField(JNIEnv* env, jclass cls, const char* name, const char* sig) {
  if (!env || !cls || !name || !sig) return nullptr;
  jfieldID f = env->GetFieldID(cls, name, sig);      // MCP / SRG / notch directo
  if (f) return f;
  env->ExceptionClear();
  const char* srg = SRG_OF(kFieldSrg, name);         // tabla MCP -> SRG
  if (srg) {
    f = env->GetFieldID(cls, srg, sig);
    if (f) return f;
    env->ExceptionClear();
  }
  const std::string key = ClassNameOf(env, cls) + "|" + sig + "|i";
  {
    std::lock_guard<std::mutex> lock(MemberCacheMutex());
    auto it = FieldCache().find(key);
    if (it != FieldCache().end()) return it->second;
  }
  f = DiscoverField(env, cls, sig, false);           // descubrimiento por forma
  std::lock_guard<std::mutex> lock(MemberCacheMutex());
  FieldCache()[key] = f;
  return f;
}

static jfieldID StaticField(JNIEnv* env, jclass cls, const char* name, const char* sig) {
  if (!env || !cls || !name || !sig) return nullptr;
  jfieldID f = env->GetStaticFieldID(cls, name, sig);
  if (f) return f;
  env->ExceptionClear();
  const char* srg = SRG_OF(kFieldSrg, name);
  if (srg) {
    f = env->GetStaticFieldID(cls, srg, sig);
    if (f) return f;
    env->ExceptionClear();
  }
  const std::string key = ClassNameOf(env, cls) + "|" + sig + "|s";
  {
    std::lock_guard<std::mutex> lock(MemberCacheMutex());
    auto it = FieldCache().find(key);
    if (it != FieldCache().end()) return it->second;
  }
  f = DiscoverField(env, cls, sig, true);
  std::lock_guard<std::mutex> lock(MemberCacheMutex());
  FieldCache()[key] = f;
  return f;
}

static jmethodID MemberMethod(JNIEnv* env, jclass cls, const char* name, const char* sig) {
  if (!env || !cls || !name || !sig) return nullptr;
  jmethodID m = env->GetMethodID(cls, name, sig);
  if (m) return m;
  env->ExceptionClear();
  const char* srg = SRG_OF(kMethodSrg, name);
  if (srg) {
    m = env->GetMethodID(cls, srg, sig);
    if (m) return m;
    env->ExceptionClear();
  }
  const std::string key = ClassNameOf(env, cls) + "|" + sig + "|i";
  {
    std::lock_guard<std::mutex> lock(MemberCacheMutex());
    auto it = MethodCache().find(key);
    if (it != MethodCache().end()) return it->second;
  }
  m = DiscoverMethod(env, cls, sig, false);
  std::lock_guard<std::mutex> lock(MemberCacheMutex());
  MethodCache()[key] = m;
  return m;
}

static jmethodID StaticMethod(JNIEnv* env, jclass cls, const char* name, const char* sig) {
  if (!env || !cls || !name || !sig) return nullptr;
  jmethodID m = env->GetStaticMethodID(cls, name, sig);
  if (m) return m;
  env->ExceptionClear();
  const char* srg = SRG_OF(kMethodSrg, name);
  if (srg) {
    m = env->GetStaticMethodID(cls, srg, sig);
    if (m) return m;
    env->ExceptionClear();
  }
  const std::string key = ClassNameOf(env, cls) + "|" + sig + "|s";
  {
    std::lock_guard<std::mutex> lock(MemberCacheMutex());
    auto it = MethodCache().find(key);
    if (it != MethodCache().end()) return it->second;
  }
  m = DiscoverMethod(env, cls, sig, true);
  std::lock_guard<std::mutex> lock(MemberCacheMutex());
  MethodCache()[key] = m;
  return m;
}

// --- Capa Lunar Client -----------------------------------------------------
// g_isLunar: la JVM objetivo es Lunar (detectado por classpath / propiedades
// con "lunar" o por la ruta del proceso bajo .lunarclient).
// g_jniGameLoader: ClassLoader que SÍ ve las clases del juego. En
// vanilla/Forge el system loader suele bastar; en Lunar las clases viven en
// un loader aislado y FindClass directo falla o devuelve duplicados sin
// inicializar. Todo FindClass crítico posterior debe pasar por
// FindClassCached(), que usa Class.forName con este loader.
static bool g_isLunar = false;
static std::string g_lunarDetail;
// Loader del juego descubierto en ResolveMinecraftViaLoaders (el que SI ve
// las clases; en Lunar el system loader no las ve). Lo usa FindClassCached
// via Class.forName. Nombre propio para no colisionar con el g_gameLoader
// global de la seccion de combate.
static jobject g_jniGameLoader = nullptr;

bool IsLunar() { return g_isLunar; }
const char* LunarDetail() { return g_lunarDetail.c_str(); }
// Sonda currentScreen (ver JNI_Bridge.h): vía de resolución + clase runtime.
static std::string g_screenHow = "none";
static std::string g_screenClass = "none";
const char* ScreenHow() { return g_screenHow.c_str(); }
const char* ScreenClass() { return g_screenClass.c_str(); }

// Marco JNI con RAII: las referencias locales de los bucles se liberan solas
// aunque haya returns intermedios.
struct LocalFrame {
  JNIEnv* e;
  bool ok;
  LocalFrame(JNIEnv* env, int capacity) : e(env), ok(false) {
    if (e) ok = (e->PushLocalFrame(capacity) == 0);
  }
  ~LocalFrame() { if (ok) e->PopLocalFrame(nullptr); }
};

const char* StatusText() { return g_status.c_str(); }
JavaVM* VM() { return g_vm; }

JNIEnv* Env() {
  if (!g_vm) return nullptr;
  if (t_env) return t_env;
  JNIEnv* env = nullptr;
  if (g_vm->AttachCurrentThreadAsDaemon((void**)&env, nullptr) != JNI_OK) return nullptr;
  t_env = env;
  return env;
}

bool Attach() {
  jsize nVMs = 0;
  JavaVM* vms[8] = {};
  if (JNI_GetCreatedJavaVMs(vms, 8, &nVMs) != JNI_OK || nVMs == 0) {
    g_status = T("sin JVM (JNI_GetCreatedJavaVMs=0). Reintenta con MC abierto.");
    return false;
  }
  g_vm = vms[0];
  JNIEnv* env = Env();
  if (!env) {
    g_status = "AttachCurrentThread fallo";
    return false;
  }
  // Marcador de entrada (prueba de que el hilo del cliente corre).
  {
    char tmp[MAX_PATH] = {};
    if (GetTempPathA(MAX_PATH, tmp)) {
      std::string path = std::string(tmp) + "cloudclient_attach.log";
      HANDLE hf = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (hf != INVALID_HANDLE_VALUE) {
        char buf[128];
        int n = snprintf(buf, sizeof(buf), "attach tick=%llu\r\n",
                         (unsigned long long)GetTickCount64());
        DWORD w = 0;
        WriteFile(hf, buf, (DWORD)n, &w, nullptr);
        CloseHandle(hf);
      }
    }
  }
  g_status = T("JVM enganchada, resolviendo mappings...");
  return ResolveMappings();
}

void Detach() {
  if (g_jniGameLoader) {
    if (t_env) t_env->DeleteGlobalRef(g_jniGameLoader);
    g_jniGameLoader = nullptr;
  }
  g_isLunar = false;
  g_lunarDetail.clear();
  if (g_vm) g_vm->DetachCurrentThread();
  t_env = nullptr;
}

static jclass FindAny(JNIEnv* env, const char* a, const char* b) {
  jclass c = env->FindClass(a);
  if (c) { env->ExceptionClear(); return c; }
  env->ExceptionClear();
  c = env->FindClass(b);
  if (c) { env->ExceptionClear(); return c; }
  env->ExceptionClear();
  return nullptr;
}

// --- Detección Lunar -------------------------------------------------------
// Best-effort y barata: una sola vez por Attach. Mira (en orden):
//  1) java.class.path / lunar.version con "lunar",
//  2) ruta del proceso actual con ".lunarclient",
//  3) línea de comandos con "lunar".
// No falla nunca: si no puede leer algo, simplemente no marca Lunar.
static void DetectLunar(JNIEnv* env) {
  g_isLunar = false;
  g_lunarDetail.clear();
  auto mark = [&](const std::string& why) {
    g_isLunar = true;
    g_lunarDetail = why;
  };
  do {
    // 1) Propiedades del sistema.
    jclass sysCls = env->FindClass("java/lang/System");
    if (!sysCls) { env->ExceptionClear(); break; }
    jmethodID mProp =
        StaticMethod(env, sysCls, "getProperty", "(Ljava/lang/String;)Ljava/lang/String;");
    if (!mProp) { env->ExceptionClear(); env->DeleteLocalRef(sysCls); break; }
    auto getProp = [&](const char* k) -> std::string {
      jstring jk = env->NewStringUTF(k);
      if (!jk) return {};
      jstring jv = (jstring)env->CallStaticObjectMethod(sysCls, mProp, jk);
      env->DeleteLocalRef(jk);
      if (env->ExceptionCheck() || !jv) { env->ExceptionClear(); return {}; }
      const char* u = env->GetStringUTFChars(jv, nullptr);
      std::string v = u ? u : "";
      if (u) env->ReleaseStringUTFChars(jv, u);
      env->DeleteLocalRef(jv);
      return v;
    };
    const std::string cp = getProp("java.class.path");
    const std::string lv = getProp("lunar.version");
    env->DeleteLocalRef(sysCls);
    std::string cpl = cp, lvl = lv;
    for (char& c : cpl) c = (char)tolower((unsigned char)c);
    for (char& c : lvl) c = (char)tolower((unsigned char)c);
    if (cpl.find("lunar") != std::string::npos) { mark("classpath"); break; }
    if (!lvl.empty()) { mark("lunar.version=" + lv.substr(0, 32)); break; }
  } while (false);
  if (!g_isLunar) {
    char exe[MAX_PATH * 2] = {};
    if (GetModuleFileNameA(nullptr, exe, (DWORD)sizeof(exe))) {
      std::string p = exe;
      for (char& c : p) c = (char)tolower((unsigned char)c);
      if (p.find(".lunarclient") != std::string::npos || p.find("lunar") != std::string::npos)
        mark("exe-path");
    }
  }
  if (!g_isLunar) {
    // CommandLineW puede ser larga; basta con buscar "lunar" insensible.
    std::wstring cmd = GetCommandLineW();
    for (wchar_t& c : cmd) c = (wchar_t)towlower(c);
    if (cmd.find(L"lunar") != std::wstring::npos) mark("cmdline");
  }
}

// Registra el loader que resolvió Minecraft (solo se guarda la primera vez).
static void CacheGameLoader(JNIEnv* env, jobject loader, const char* clsName) {
  if (loader && !g_jniGameLoader) g_jniGameLoader = env->NewGlobalRef(loader);
  if (clsName) {
    if (!g_lunarDetail.empty()) g_lunarDetail += " ";
    g_lunarDetail += std::string("cls=") + clsName;
  }
}

// Nombre binario (con slashes) de una clase para construir firmas dinámicas.
static std::string ClassBinaryName(JNIEnv* env, jclass cls) {
  std::string out;
  jclass cCls = env->FindClass("java/lang/Class");
  if (!cCls) { env->ExceptionClear(); return out; }
  jmethodID mName = MemberMethod(env, cCls, "getName", "()Ljava/lang/String;");
  if (mName && !env->ExceptionCheck()) {
    jstring js = (jstring)env->CallObjectMethod(cls, mName);
    if (js && !env->ExceptionCheck()) {
      const char* u = env->GetStringUTFChars(js, nullptr);
      if (u) {
        out = u;
        env->ReleaseStringUTFChars(js, u);
      }
      for (char& c : out) if (c == '.') c = '/';
    } else {
      env->ExceptionClear();
    }
    if (js) env->DeleteLocalRef(js);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(cCls);
  return out;
}

// FindClass con loader del juego: si hay loader cacheado usa Class.forName;
// si no, cae a FindClass. En Lunar el system loader no ve las clases.
static jclass FindClassCached(JNIEnv* env, const char* name) {
  jobject loader = g_jniGameLoader;
  if (loader) {
    jclass cCls = env->FindClass("java/lang/Class");
    if (cCls) {
      jmethodID mFor = StaticMethod(env, 
          cCls, "forName", "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;");
      if (mFor && !env->ExceptionCheck()) {
        std::string dotted = name;
        for (char& c : dotted) if (c == '/') c = '.';
        jstring js = env->NewStringUTF(dotted.c_str());
        if (js) {
          jobject cls = env->CallStaticObjectMethod(cCls, mFor, js, (jboolean)false, loader);
          env->DeleteLocalRef(js);
          if (!env->ExceptionCheck() && cls) {
            env->DeleteLocalRef(cCls);
            return (jclass)cls; // local ref, el llamador la libera o globaliza
          }
          env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(cCls);
    } else {
      env->ExceptionClear();
    }
  }
  jclass c = env->FindClass(name);
  if (!c) env->ExceptionClear();
  return c;
}

// Busca un método estático sin args que devuelva la propia clase (el
// getMinecraft()/A()/func_155259_f de cada esquema) probando nombres
// conocidos con la firma construida del nombre binario real. Evita
// hardcodear "()Lave;" cuando Lunar renombre la clase.
static jmethodID FindMinecraftAccessor(JNIEnv* env, jclass mcCls, std::string& hitName) {
  hitName.clear();
  const std::string bin = ClassBinaryName(env, mcCls);
  if (bin.empty()) return nullptr;
  const std::string sig = "()L" + bin + ";";
  // Nombres conocidos del accessor: MCP (dev), **SRG de Forge 1.8.9**
  // (`func_71410_x`, que es el real en Lunar+Forge: el log de mappings de esa
  // instalacion lo confirma), notch (`A`) y el alternativo `func_155259_f`.
  static const char* kNames[] = {"getMinecraft", "func_71410_x", "A", "func_155259_f"};
  for (const char* n : kNames) {
    jmethodID m = StaticMethod(env, mcCls, n, sig.c_str());
    if (m && !env->ExceptionCheck()) { hitName = n; return m; }
    env->ExceptionClear();
  }
  // Ultimo recurso, independiente del nombre: el UNICO metodo estatico que
  // devuelve la propia clase.
  jmethodID shape = DiscoverMethod(env, mcCls, sig.c_str(), true);
  if (shape) { hitName = "shape"; return shape; }
  return nullptr;
}

// Descubrimiento de campo por subcadena de tipo (fase Lunar):
// recorre los campos declarados y devuelve el primero no-estático cuya
// firma contenga `typeSub` (p.ej. "EntityPlayerSP", "WorldClient",
// "GuiScreen", "MovingObjectPosition", "GameSettings", "Timer").
// En ofuscado puro los tipos también van ofuscados y no matchea: en ese
// caso devuelve null y el llamador deja el log para la siguiente iteración.
static jfieldID FindFieldByTypeSub(JNIEnv* env, jclass cls, const char* typeSub) {
  if (!cls || !typeSub) return nullptr;
  jclass cCls = env->FindClass("java/lang/Class");
  if (!cCls) { env->ExceptionClear(); return nullptr; }
  jmethodID mGF = MemberMethod(env, cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
  if (!mGF) { env->ExceptionClear(); env->DeleteLocalRef(cCls); return nullptr; }
  jfieldID found = nullptr;
  jobjectArray arr = (jobjectArray)env->CallObjectMethod(cls, mGF);
  if (arr && !env->ExceptionCheck()) {
    jclass fCls = env->FindClass("java/lang/reflect/Field");
    jmethodID mGT = fCls ? MemberMethod(env, fCls, "getType", "()Ljava/lang/Class;") : nullptr;
    jmethodID mTN = MemberMethod(env, cCls, "getName", "()Ljava/lang/String;");
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n && !found; ++i) {
      jobject f = env->GetObjectArrayElement(arr, i);
      if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (mGT && mTN) {
        jobject t = env->CallObjectMethod(f, mGT);
        if (t && !env->ExceptionCheck()) {
          jstring js = (jstring)env->CallObjectMethod(t, mTN);
          std::string tn;
          if (js && !env->ExceptionCheck()) {
            const char* u = env->GetStringUTFChars(js, nullptr);
            if (u) { tn = u; env->ReleaseStringUTFChars(js, u); }
          } else {
            env->ExceptionClear();
          }
          if (js) env->DeleteLocalRef(js);
          if (tn.find(typeSub) != std::string::npos) {
            jfieldID fid = env->FromReflectedField(f);
            if (fid && !env->ExceptionCheck()) found = fid;
            else env->ExceptionClear();
          }
          env->DeleteLocalRef(t);
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(f);
    }
    if (fCls) env->DeleteLocalRef(fCls);
    env->DeleteLocalRef(arr);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(cCls);
  return found;
}

bool IsMinecraftFound() { return g_resolved; }

static void DumpMappings(JNIEnv* env, bool ok);
static std::string JStr(JNIEnv* env, jstring js);
static std::string LowerStr(std::string s);
static jclass CachedClass(JNIEnv* env, const char* name);
// Resolucion MCP -> SRG -> notch (ver definicion mas abajo). Declaradas aqui
// porque las usan funciones que viven antes de su definicion.
static jfieldID FindField3(JNIEnv* env, jclass cls, const char* mcp, const char* srg,
                           const char* obf, const char* sig);
static jmethodID FindMethod3(JNIEnv* env, jclass cls, const char* mcp, const char* srg,
                             const char* obf, const char* sig);
static jobject GameLoader();
static jobject FindStaticInstanceOn(JNIEnv* env, jclass cls);
static std::string& LoaderLine() {
  static std::string s;
  return s;
}
static jobject g_earlyInstance = nullptr; // instancia conseguida en el paso 1
static void SetEarlyInstance(jobject inst) {
  JNIEnv* e = Env();
  if (g_earlyInstance && e) { e->DeleteGlobalRef(g_earlyInstance); g_earlyInstance = nullptr; }
  if (inst && e) g_earlyInstance = e->NewGlobalRef(inst);
}
// Prueba cada ClassLoader de los hilos vivos: forName("ave") + A().
// Devuelve instancia (local ref) o nullptr; deja el resumen en tries.
static jobject ResolveMinecraftViaLoaders(JNIEnv* env, std::string& tries) {
  tries.clear();
  jclass tCls = env->FindClass("java/lang/Thread");
  if (!tCls) { env->ExceptionClear(); return nullptr; }
  jmethodID mActive = StaticMethod(env, tCls, "activeCount", "()I");
  jmethodID mEnum = StaticMethod(env, tCls, "enumerate", "([Ljava/lang/Thread;)I");
  jmethodID mName = MemberMethod(env, tCls, "getName", "()Ljava/lang/String;");
  jmethodID mLoader = MemberMethod(env, tCls, "getContextClassLoader", "()Ljava/lang/ClassLoader;");
  jclass cCls = env->FindClass("java/lang/Class");
  jmethodID mFor = cCls ? StaticMethod(env, cCls, "forName",
      "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;") : nullptr;
  jobject found = nullptr;
  if (mActive && mEnum && mName && mLoader && mFor) {
    const jint n = env->CallStaticIntMethod(tCls, mActive);
    if (!env->ExceptionCheck() && n > 0 && n < 4096) {
      jobjectArray arr = env->NewObjectArray(n * 2, tCls, nullptr);
      if (arr && !env->ExceptionCheck()) {
        const jint got = env->CallStaticIntMethod(tCls, mEnum, arr);
        if (!env->ExceptionCheck()) {
          std::vector<std::string> seen;
          int tried = 0;
          for (jint i = 0; i < got && !found && tried < 8; ++i) {
            jobject th = env->GetObjectArrayElement(arr, i);
            if (!th || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jstring jsN = (jstring)env->CallObjectMethod(th, mName);
            std::string nm = (jsN && !env->ExceptionCheck()) ? JStr(env, jsN) : "?";
            if (jsN) env->DeleteLocalRef(jsN);
            else env->ExceptionClear();
            jobject ldr = env->CallObjectMethod(th, mLoader);
            if (env->ExceptionCheck()) { env->ExceptionClear(); ldr = nullptr; }
            std::string li = "?";
            if (ldr) {
              jclass lCls = env->GetObjectClass(ldr);
              jmethodID mTS = MemberMethod(env, lCls, "toString", "()Ljava/lang/String;");
              if (mTS) {
                jstring js = (jstring)env->CallObjectMethod(ldr, mTS);
                if (js && !env->ExceptionCheck()) li = JStr(env, js).substr(0, 48);
                else env->ExceptionClear();
                if (js) env->DeleteLocalRef(js);
              } else {
                env->ExceptionClear();
              }
              env->DeleteLocalRef(lCls);
            }
            bool dup = false;
            for (const auto& s : seen) if (s == li) { dup = true; break; }
            if (ldr && !dup) {
              seen.push_back(li);
              ++tried;
              // Candidatos en orden: notch 1.8.9, MCP, y nombres vistos en
              // Lunar (el mapping exacto cambia por update; la validación por
              // forma —accessor o campo estático del mismo tipo— decide).
              static const char* kMcCandidates[] = {
                "ave",
                "net.minecraft.client.Minecraft",
                "com.lunarclient.client.Minecraft",
                "com.moonsworth.lunar.client.Minecraft",
              };
              for (const char* cand : kMcCandidates) {
                if (found) break;
                jstring jsC = env->NewStringUTF(cand);
                if (!jsC) { env->ExceptionClear(); continue; }
                jobject cls =
                    env->CallStaticObjectMethod(cCls, mFor, jsC, (jboolean)false, ldr);
                env->DeleteLocalRef(jsC);
                if (env->ExceptionCheck() || !cls) { env->ExceptionClear(); continue; }
                std::string hit;
                jmethodID mAcc = FindMinecraftAccessor(env, (jclass)cls, hit);
                jobject inst = nullptr;
                if (mAcc) {
                  inst = env->CallStaticObjectMethod((jclass)cls, mAcc);
                  if (env->ExceptionCheck()) { env->ExceptionClear(); inst = nullptr; }
                } else {
                  env->ExceptionClear();
                }
                tries += "[" + nm + ":" + cand + "=" + (inst ? "ok" : "null") + "]";
                if (inst) {
                  found = inst;
                  CacheGameLoader(env, ldr, cand);
                } else {
                  // Campo estatico del mismo tipo en ESTA clase.
                  jobject fi = FindStaticInstanceOn(env, (jclass)cls);
                  if (fi) {
                    tries += "[field=ok]";
                    found = fi;
                    CacheGameLoader(env, ldr, cand);
                  }
                }
                env->DeleteLocalRef(cls);
              }
              if (!found) tries += "[" + nm + ":noMc]";
            }
            if (ldr) env->DeleteLocalRef(ldr);
            env->DeleteLocalRef(th);
          }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(arr);
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  if (cCls) env->DeleteLocalRef(cCls);
  env->DeleteLocalRef(tCls);
  if (tries.empty()) tries = "noThreads";
  return found;
}
// ---------------------------------------------------------------------------
// Forge / Lunar Client + Forge: launchwrapper expone el ClassLoader REAL del
// juego en `net.minecraft.launchwrapper.Launch.classLoader` (estatico). Los
// hilos vivos pueden no tenerlo como context loader (Lunar lo reemplaza por el
// suyo y a veces el enumerado no sirve), asi que esta via es la que rescata el
// enganche cuando la enumeracion de hilos no encuentra la clase Minecraft. Si
// launchwrapper no esta (Lunar sin Forge, vanilla), devuelve null sin efectos.
// ---------------------------------------------------------------------------
static jobject ResolveMinecraftViaLaunchLoader(JNIEnv* env, std::string& tries) {
  if (!env) return nullptr;
  jclass launchCls = env->FindClass("net/minecraft/launchwrapper/Launch");
  if (!launchCls) { env->ExceptionClear(); return nullptr; }
  jfieldID fLoader = StaticField(env, 
      launchCls, "classLoader", "Lnet/minecraft/launchwrapper/LaunchClassLoader;");
  if (!fLoader) { env->ExceptionClear(); env->DeleteLocalRef(launchCls); return nullptr; }
  jobject loader = env->GetStaticObjectField(launchCls, fLoader);
  env->DeleteLocalRef(launchCls);
  if (env->ExceptionCheck() || !loader) { env->ExceptionClear(); return nullptr; }
  tries += "[launchClassLoader]";
  jclass cCls = env->FindClass("java/lang/Class");
  jmethodID mFor = cCls ? StaticMethod(env, cCls, "forName",
      "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;") : nullptr;
  jobject found = nullptr;
  static const char* kCandidates[] = { "net.minecraft.client.Minecraft", "ave",
                                       "com.lunarclient.client.Minecraft" };
  for (const char* cand : kCandidates) {
    if (found) break;
    if (!mFor) break;
    jstring js = env->NewStringUTF(cand);
    if (!js) { env->ExceptionClear(); continue; }
    jobject cls = env->CallStaticObjectMethod(cCls, mFor, js, (jboolean)false, loader);
    env->DeleteLocalRef(js);
    if (env->ExceptionCheck() || !cls) {
      env->ExceptionClear();
      tries += std::string("[") + cand + "=noCls]";
      continue;
    }
    std::string hit;
    jmethodID mAcc = FindMinecraftAccessor(env, (jclass)cls, hit);
    jobject inst = nullptr;
    if (mAcc) {
      inst = env->CallStaticObjectMethod((jclass)cls, mAcc);
      if (env->ExceptionCheck()) { env->ExceptionClear(); inst = nullptr; }
    }
    if (!inst) {
      jobject fi = FindStaticInstanceOn(env, (jclass)cls);
      if (fi) inst = fi;
    }
    tries += std::string("[") + cand + "=" + (inst ? "ok" : "null") + "]";
    if (inst) {
      found = inst;
      CacheGameLoader(env, loader, cand);
    }
    env->DeleteLocalRef(cls);
  }
  env->DeleteLocalRef(loader);
  if (cCls) env->DeleteLocalRef(cCls);
  return found;
}

// Variante de FindStaticInstance sobre una clase dada (sin globales).
static jobject FindStaticInstanceOn(JNIEnv* env, jclass cls) {
  jmethodID mFields = MemberMethod(env, env->GetObjectClass(cls), "getDeclaredFields",
                                       "()[Ljava/lang/reflect/Field;");
  if (!mFields) { env->ExceptionClear(); return nullptr; }
  jclass cCls = env->FindClass("java/lang/Class");
  jmethodID mName = cCls ? MemberMethod(env, cCls, "getName", "()Ljava/lang/String;") : nullptr;
  jstring jsCls = (mName && !env->ExceptionCheck())
      ? (jstring)env->CallObjectMethod(cls, mName) : nullptr;
  if (env->ExceptionCheck()) { env->ExceptionClear(); jsCls = nullptr; }
  std::string want = jsCls ? JStr(env, jsCls) : "";
  if (jsCls) env->DeleteLocalRef(jsCls);
  if (want.empty()) { if (cCls) env->DeleteLocalRef(cCls); return nullptr; }
  jobject found = nullptr;
  jobjectArray arr = (jobjectArray)env->CallObjectMethod(cls, mFields);
  if (arr && !env->ExceptionCheck()) {
    jclass fCls = env->FindClass("java/lang/reflect/Field");
    jclass modCls = env->FindClass("java/lang/reflect/Modifier");
    jclass accCls = env->FindClass("java/lang/reflect/AccessibleObject");
    jmethodID mGT = fCls ? MemberMethod(env, fCls, "getType", "()Ljava/lang/Class;") : nullptr;
    jmethodID mGM = fCls ? MemberMethod(env, fCls, "getModifiers", "()I") : nullptr;
    jmethodID mIsS = modCls ? StaticMethod(env, modCls, "isStatic", "(I)Z") : nullptr;
    jmethodID mAcc = accCls ? MemberMethod(env, accCls, "setAccessible", "(Z)V") : nullptr;
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n && !found; ++i) {
      jobject f = env->GetObjectArrayElement(arr, i);
      if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      bool isStatic = false;
      if (mGM && mIsS && !env->ExceptionCheck()) {
        const jint mo = env->CallIntMethod(f, mGM);
        if (!env->ExceptionCheck()) isStatic = env->CallStaticBooleanMethod(modCls, mIsS, mo) != 0;
        else env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      if (isStatic && mGT) {
        jobject t = env->CallObjectMethod(f, mGT);
        if (t && !env->ExceptionCheck() && mName) {
          jstring js = (jstring)env->CallObjectMethod(t, mName);
          std::string tn = (js && !env->ExceptionCheck()) ? JStr(env, js) : "";
          if (js) env->DeleteLocalRef(js);
          else env->ExceptionClear();
          if (mAcc) {
            env->CallVoidMethod(f, mAcc, (jboolean)true);
            if (env->ExceptionCheck()) env->ExceptionClear();
          }
          if (tn == want) {
            jfieldID fid = env->FromReflectedField(f);
            if (fid && !env->ExceptionCheck()) {
              found = env->GetStaticObjectField(cls, fid);
              if (env->ExceptionCheck()) { env->ExceptionClear(); found = nullptr; }
            } else {
              env->ExceptionClear();
            }
          }
          env->DeleteLocalRef(t);
        } else {
          env->ExceptionClear();
        }
      }
      env->DeleteLocalRef(f);
    }
    if (fCls) env->DeleteLocalRef(fCls);
    if (modCls) env->DeleteLocalRef(modCls);
    if (accCls) env->DeleteLocalRef(accCls);
    env->DeleteLocalRef(arr);
  } else {
    env->ExceptionClear();
  }
  if (cCls) env->DeleteLocalRef(cCls);
  return found;
}

// Busca un campo estatico cuyo tipo sea la propia clase (instancia singleton).
static jobject FindStaticInstance(JNIEnv* env, jclass cls);

bool ResolveMappings() {
  JNIEnv* env = Env();
  if (!env) return false;

  // 0) Detección Lunar (barata, una vez por Attach). No altera la vía
  // vanilla: solo marca el modo y ayuda al diagnóstico.
  DetectLunar(env);

  // 1) Clase Minecraft: se prueba cada ClassLoader de los hilos vivos con
  // varios candidatos (notch/MCP/Lunar) y se queda el PRIMERO cuyo accessor
  // devuelva instancia o tenga campo estático del mismo tipo.
  // (FindClass desde hilo nativo puede devolver duplicados sin inicializar,
  // y en Lunar el loader aislado es el único que ve el juego: por eso se
  // cachea en CacheGameLoader y el resto usa FindClassCached.)
  g_minecraftClass = nullptr;
  {
    std::string tries;
    jobject inst = ResolveMinecraftViaLoaders(env, tries);
    // Forge / Lunar+Forge: si la enumeracion de hilos no sirvio, launchwrapper
    // tiene el ClassLoader real del juego.
    if (!inst) {
      jobject viaLaunch = ResolveMinecraftViaLaunchLoader(env, tries);
      if (viaLaunch) inst = viaLaunch;
    }
    LoaderLine() = tries;
    if (inst) {
      jclass realCls = env->GetObjectClass(inst);
      if (realCls && !env->ExceptionCheck())
        g_minecraftClass = (jclass)env->NewGlobalRef(realCls);
      else
        env->ExceptionClear();
      if (realCls) env->DeleteLocalRef(realCls);
      // Reutiliza la instancia ya conseguida mas abajo.
      extern void SetEarlyInstance(jobject);
      SetEarlyInstance(inst);
      env->DeleteLocalRef(inst);
    }
  }
  if (!g_minecraftClass) {
    // Fallback con loader cacheado (Lunar) o system loader (vanilla).
    static const char* kFallback[] = {
      "net/minecraft/client/Minecraft",
      "ave",
      "com/lunarclient/client/Minecraft",
      "com/moonsworth/lunar/client/Minecraft",
    };
    for (const char* fb : kFallback) {
      if (g_minecraftClass) break;
      jclass c = FindClassCached(env, fb);
      if (c) {
        // Validar por forma antes de aceptar (accessor o instancia estática).
        std::string hit;
        const bool okShape =
            FindMinecraftAccessor(env, c, hit) != nullptr || FindStaticInstanceOn(env, c) != nullptr;
        env->ExceptionClear();
        if (okShape) {
          // Sin loader cacheado aún (p.ej. vino por system loader): no hay
          // loader que cachear aquí; se cacheará al resolver el siguiente
          // paso si DetectLunar marcó el modo.
          g_minecraftClass = c;
        } else {
          env->DeleteLocalRef(c);
        }
      }
    }
  }
  if (!g_minecraftClass) {
    g_status = T("Minecraft class no encontrada");
    DumpMappings(env, false);
    return false;
  }
  g_minecraftClass = (jclass)env->NewGlobalRef(g_minecraftClass);

  // 2) Accessor de instancia: MCP "getMinecraft", notch "A", SRG
  // "func_155259_f", con la firma construida del nombre binario real para
  // sobrevivir a renombres de Lunar.
  std::string accHit;
  g_getMinecraft = FindMinecraftAccessor(env, g_minecraftClass, accHit);
  // El accessor es OPCIONAL: si no esta, sirve la instancia temprana del paso 1
  // o el campo estatico del mismo tipo. Antes se abortaba aqui cuando no
  // existia "getMinecraft"/"A"/"func_155259_f", que es justo lo que dejaba a
  // Lunar+Forge (donde el accessor es `func_71410_x`) SIN enganche y con todos
  // los modulos JNI inertes.
  if (!LoaderLine().empty()) LoaderLine() += " ";
  LoaderLine() += g_getMinecraft ? ("acc=" + accHit) : std::string("acc=none");

  // 2) Instancia: la del paso 1 si ya se consiguio, si no A(), si no campo S.
  jobject mc = nullptr;
  if (g_earlyInstance) {
    mc = env->NewLocalRef(g_earlyInstance);
    if (env->ExceptionCheck() || !mc) { env->ExceptionClear(); mc = nullptr; }
    else LoaderLine() += " inst=early";
  }
  if (!mc && g_getMinecraft) {
    mc = env->CallStaticObjectMethod(g_minecraftClass, g_getMinecraft);
    if (env->ExceptionCheck() || !mc) {
      env->ExceptionClear();
      mc = FindStaticInstance(env, g_minecraftClass);
      if (env->ExceptionCheck()) { env->ExceptionClear(); mc = nullptr; }
      if (mc) LoaderLine() += " inst=staticField";
      else LoaderLine() += " inst=none";
    } else {
      LoaderLine() += " inst=methodA";
    }
  }
  if (!mc) {
    g_status = "instancia de Minecraft no encontrada";
    DumpMappings(env, false);
    return false;
  }
  g_minecraft = env->NewGlobalRef(mc);
  env->DeleteLocalRef(mc);

  // 3) thePlayer / theWorld (nombres primero; por tipo MCP como fallback
  // Lunar: si Lunar renombra campos pero conserva tipos MCP, esto rescata la
  // paridad sin hardcodear el nombre nuevo).
  g_fThePlayer = MemberField(env, g_minecraftClass, "thePlayer", "Lnet/minecraft/client/entity/EntityPlayerSP;");
  if (!g_fThePlayer) {
    // Forge en PRODUCCION (Lunar+Forge): nombres SRG con clases MCP.
    env->ExceptionClear();
    g_fThePlayer = MemberField(env, g_minecraftClass, "field_71439_g",
                                   "Lnet/minecraft/client/entity/EntityPlayerSP;");
  }
  if (!g_fThePlayer) {
    env->ExceptionClear();
    g_fThePlayer = MemberField(env, g_minecraftClass, "h", "Lbew;");
    if (!g_fThePlayer) {
      env->ExceptionClear();
      g_fThePlayer = MemberField(env, g_minecraftClass, "h", "Laqu;");
    }
    if (g_fThePlayer) g_isObfuscated = true;
  }
  if (!g_fThePlayer) {
    env->ExceptionClear();
    g_fThePlayer = FindFieldByTypeSub(env, g_minecraftClass, "EntityPlayerSP");
    if (!g_fThePlayer) env->ExceptionClear();
  }

  g_fTheWorld = MemberField(env, g_minecraftClass, "theWorld", "Lnet/minecraft/client/multiplayer/WorldClient;");
  if (!g_fTheWorld) {
    // Forge en PRODUCCION (Lunar+Forge): theWorld es field_71441_e.
    env->ExceptionClear();
    g_fTheWorld = MemberField(env, g_minecraftClass, "field_71441_e",
                                  "Lnet/minecraft/client/multiplayer/WorldClient;");
  }
  if (!g_fTheWorld) {
    env->ExceptionClear();
    g_fTheWorld = MemberField(env, g_minecraftClass, "f", "Lbdb;");
  }
  if (!g_fTheWorld) {
    env->ExceptionClear();
    g_fTheWorld = FindFieldByTypeSub(env, g_minecraftClass, "WorldClient");
    if (!g_fTheWorld) env->ExceptionClear();
  }

  // 4) currentScreen (para saber si hay inventario/chat)
  g_fCurrentScreen = MemberField(env, g_minecraftClass, "currentScreen", "Lnet/minecraft/client/gui/GuiScreen;");
  if (g_fCurrentScreen) {
    g_screenHow = "mcp";
  } else {
    env->ExceptionClear();
    g_fCurrentScreen = MemberField(env, g_minecraftClass, "m", "Laxu;");
    if (g_fCurrentScreen) g_screenHow = "notch-m";
  }
  if (!g_fCurrentScreen) {
    env->ExceptionClear();
    g_fCurrentScreen = FindFieldByTypeSub(env, g_minecraftClass, "GuiScreen");
    if (g_fCurrentScreen) g_screenHow = "shape";
    else { env->ExceptionClear(); g_screenHow = "none"; }
  }

  // 5) rightClickDelayTimer (para FastPlace)
  g_fRightClickDelay = MemberField(env, g_minecraftClass, "rightClickDelayTimer", "I");
  if (!g_fRightClickDelay) {
    env->ExceptionClear();
    g_fRightClickDelay = MemberField(env, g_minecraftClass, "ap", "I");
  }

  // 6) objectMouseOver (para Triggerbot)
  g_fObjectMouseOver = MemberField(env, g_minecraftClass, "objectMouseOver", "Lnet/minecraft/util/MovingObjectPosition;");
  if (!g_fObjectMouseOver) {
    env->ExceptionClear();
    g_fObjectMouseOver = MemberField(env, g_minecraftClass, "s", "Lbpx;");
  }
  if (!g_fObjectMouseOver) {
    env->ExceptionClear();
    g_fObjectMouseOver = FindFieldByTypeSub(env, g_minecraftClass, "MovingObjectPosition");
    if (!g_fObjectMouseOver) env->ExceptionClear();
  }

  // 7) Resolucion de List y playerEntities para AimAssist (vía loader del
  // juego: en Lunar el system loader no ve estas clases).
  jclass listCls = FindClassCached(env, "java/util/List");
  if (listCls) {
    g_listClass = (jclass)env->NewGlobalRef(listCls);
    g_listSize = MemberMethod(env, g_listClass, "size", "()I");
    g_listGet = MemberMethod(env, g_listClass, "get", "(I)Ljava/lang/Object;");
    env->DeleteLocalRef(listCls);
  }

  if (g_fTheWorld) {
    jclass worldCls = FindClassCached(
        env, g_isObfuscated ? "bdb" : "net/minecraft/client/multiplayer/WorldClient");
    if (!worldCls && g_isLunar) {
      // En Lunar el nombre notch puede variar: deducirlo del valor real del
      // campo theWorld en vez de adivinarlo.
      env->ExceptionClear();
      jobject w = g_minecraft ? env->GetObjectField(g_minecraft, g_fTheWorld) : nullptr;
      if (!env->ExceptionCheck() && w) {
        worldCls = env->GetObjectClass(w);
        env->DeleteLocalRef(w);
      } else {
        env->ExceptionClear();
      }
    }
    if (worldCls) {
      g_fPlayerEntities = FindField3(env, worldCls, "playerEntities", "field_73010_i", "j",
                                     "Ljava/util/List;");
      if (!g_fPlayerEntities) {
        env->ExceptionClear();
        // Fallback Lunar: primer campo List del world (playerEntities suele
        // ser la única List raíz). Se valida por uso, no por nombre.
        jclass cCls = env->FindClass("java/lang/Class");
        if (cCls) {
          jmethodID mGF =
              MemberMethod(env, cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
          if (mGF && !env->ExceptionCheck()) {
            jobjectArray arr = (jobjectArray)env->CallObjectMethod(worldCls, mGF);
            if (arr && !env->ExceptionCheck()) {
              jclass fCls = env->FindClass("java/lang/reflect/Field");
              jmethodID mGT =
                  fCls ? MemberMethod(env, fCls, "getType", "()Ljava/lang/Class;") : nullptr;
              jmethodID mTN =
                  MemberMethod(env, cCls, "getName", "()Ljava/lang/String;");
              const jsize n = env->GetArrayLength(arr);
              for (jsize i = 0; i < n && !g_fPlayerEntities; ++i) {
                jobject f = env->GetObjectArrayElement(arr, i);
                if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
                if (mGT && mTN) {
                  jobject t = env->CallObjectMethod(f, mGT);
                  if (t && !env->ExceptionCheck()) {
                    jstring js = (jstring)env->CallObjectMethod(t, mTN);
                    std::string tn;
                    if (js && !env->ExceptionCheck()) {
                      const char* u = env->GetStringUTFChars(js, nullptr);
                      if (u) { tn = u; env->ReleaseStringUTFChars(js, u); }
                    } else {
                      env->ExceptionClear();
                    }
                    if (js) env->DeleteLocalRef(js);
                    if (tn == "java.util.List") {
                      jfieldID fid = env->FromReflectedField(f);
                      if (fid && !env->ExceptionCheck()) {
                        // Aceptar solo si al leerla hay una List real.
                        jobject w2 = g_minecraft
                                         ? env->GetObjectField(g_minecraft, g_fTheWorld)
                                         : nullptr;
                        if (!env->ExceptionCheck() && w2) {
                          jobject lv = env->GetObjectField(w2, fid);
                          if (!env->ExceptionCheck() && lv) {
                            g_fPlayerEntities = fid;
                            env->DeleteLocalRef(lv);
                          } else {
                            env->ExceptionClear();
                          }
                          env->DeleteLocalRef(w2);
                        } else {
                          env->ExceptionClear();
                        }
                      } else {
                        env->ExceptionClear();
                      }
                    }
                    env->DeleteLocalRef(t);
                  } else {
                    env->ExceptionClear();
                  }
                } else {
                  env->ExceptionClear();
                }
                env->DeleteLocalRef(f);
              }
              if (fCls) env->DeleteLocalRef(fCls);
              env->DeleteLocalRef(arr);
            } else {
              env->ExceptionClear();
            }
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(cCls);
        }
      }
      env->DeleteLocalRef(worldCls);
    } else {
      env->ExceptionClear();
    }
  }

  // MovingObjectPosition.entityHit (misma deducción por valor si el nombre falla)
  jclass mopCls = FindClassCached(
      env, g_isObfuscated ? "bpx" : "net/minecraft/util/MovingObjectPosition");
  if (mopCls) {
    g_fEntityHit = MemberField(env, mopCls, g_isObfuscated ? "d" : "entityHit", g_isObfuscated ? "Lpk;" : "Lnet/minecraft/entity/Entity;");
    env->DeleteLocalRef(mopCls);
  }

  // 8) org.lwjgl.input.Mouse para control del cursor (vía loader del juego).
  // Si Lunar reemplazara el manejo de input, esto falla en fail-open y el
  // congelado de cámara degrada a drenar deltas + bloqueo WndProc (capas 2+3).
  jclass mouseCls = FindClassCached(env, "org/lwjgl/input/Mouse");
  if (mouseCls) {
    g_mouseClass = (jclass)env->NewGlobalRef(mouseCls);
    g_setGrabbed = StaticMethod(env, g_mouseClass, "setGrabbed", "(Z)V");
    g_isGrabbed = StaticMethod(env, g_mouseClass, "isGrabbed", "()Z");
    env->DeleteLocalRef(mouseCls);
  } else {
    env->ExceptionClear();
  }

  if (!g_fThePlayer || !g_fTheWorld) {
    env->ExceptionClear();
    g_status = "thePlayer/theWorld no encontrados";
    DumpMappings(env, false);
    return false;
  }

  g_resolved = true;
  if (g_isLunar)
    g_status = g_isObfuscated ? "Enganchado (Lunar 1.8.9 obf)" : "Enganchado (Lunar 1.8.9)";
  else
    g_status = g_isObfuscated ? "Enganchado (Vanilla 1.8.9 obf)" : "Enganchado (MCP / Forge 1.8.9)";
  DumpMappings(env, true);
  return true;
}

// Diagnostico de mappings (%TEMP%\cloudclient_mappings.log): vuelca el esquema real
// de nombres del runtime (MCP / SRG / notch) para los mappings que fallen.
// Se ejecuta siempre (resuelva o no), una vez por arranque.
static jobject FindStaticInstance(JNIEnv* env, jclass cls) {
  jmethodID mFields = MemberMethod(env, env->GetObjectClass(cls), "getDeclaredFields",
                                       "()[Ljava/lang/reflect/Field;");
  if (!mFields) { env->ExceptionClear(); return nullptr; }
  // Nombre runtime de la clase para comparar tipos.
  jclass cCls = env->FindClass("java/lang/Class");
  jmethodID mName = cCls ? MemberMethod(env, cCls, "getName", "()Ljava/lang/String;") : nullptr;
  jstring jsCls = (mName && !env->ExceptionCheck())
      ? (jstring)env->CallObjectMethod(cls, mName) : nullptr;
  if (env->ExceptionCheck()) { env->ExceptionClear(); jsCls = nullptr; }
  std::string want = jsCls ? JStr(env, jsCls) : "";
  if (jsCls) env->DeleteLocalRef(jsCls);
  if (want.empty() || !mFields) { if (cCls) env->DeleteLocalRef(cCls); return nullptr; }
  jobject found = nullptr;
  jobjectArray arr = (jobjectArray)env->CallObjectMethod(cls, mFields);
  if (arr && !env->ExceptionCheck()) {
    jclass fCls = env->FindClass("java/lang/reflect/Field");
    jclass modCls = env->FindClass("java/lang/reflect/Modifier");
    jmethodID mGT = fCls ? MemberMethod(env, fCls, "getType", "()Ljava/lang/Class;") : nullptr;
    jmethodID mGM = fCls ? MemberMethod(env, fCls, "getModifiers", "()I") : nullptr;
    jmethodID mIsS = modCls ? StaticMethod(env, modCls, "isStatic", "(I)Z") : nullptr;
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n && !found; ++i) {
      jobject f = env->GetObjectArrayElement(arr, i);
      if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      bool isStatic = false;
      if (mGM && mIsS && !env->ExceptionCheck()) {
        const jint mo = env->CallIntMethod(f, mGM);
        if (!env->ExceptionCheck()) isStatic = env->CallStaticBooleanMethod(modCls, mIsS, mo) != 0;
        else env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      std::string tn;
      if (isStatic && mGT) {
        jobject t = env->CallObjectMethod(f, mGT);
        if (t && !env->ExceptionCheck() && mName) {
          jstring js = (jstring)env->CallObjectMethod(t, mName);
          if (js && !env->ExceptionCheck()) tn = JStr(env, js);
          else env->ExceptionClear();
          if (js) env->DeleteLocalRef(js);
          // Hacerlo accesible (setAccessible vive en AccessibleObject,
          // superclase de Field: GetMethodID NO hereda).
          jclass accCls = env->FindClass("java/lang/reflect/AccessibleObject");
          jmethodID mAcc = accCls ? MemberMethod(env, accCls, "setAccessible", "(Z)V") : nullptr;
          if (mAcc) {
            env->CallVoidMethod(f, mAcc, (jboolean)true);
            if (env->ExceptionCheck()) env->ExceptionClear();
          } else {
            env->ExceptionClear();
          }
          if (accCls) env->DeleteLocalRef(accCls);
          if (tn == want) {
            jfieldID fid = env->FromReflectedField(f);
            if (fid && !env->ExceptionCheck()) {
              found = env->GetStaticObjectField(cls, fid);
              if (env->ExceptionCheck()) { env->ExceptionClear(); found = nullptr; }
            } else {
              env->ExceptionClear();
            }
          }
          env->DeleteLocalRef(t);
        } else {
          env->ExceptionClear();
        }
      }
      env->DeleteLocalRef(f);
    }
    if (fCls) env->DeleteLocalRef(fCls);
    if (modCls) env->DeleteLocalRef(modCls);
    env->DeleteLocalRef(arr);
  } else {
    env->ExceptionClear();
  }
  if (cCls) env->DeleteLocalRef(cCls);
  return found;
}
static void DumpClassMembers(JNIEnv* env, HANDLE hf, const char* tag, jclass cls) {
  if (!cls) return;
  jclass cCls = env->GetObjectClass(cls);
  jmethodID mName = MemberMethod(env, cCls, "getName", "()Ljava/lang/String;");
  std::string cname = "?";
  if (mName) {
    jstring js = (jstring)env->CallObjectMethod(cls, mName);
    if (js && !env->ExceptionCheck()) cname = JStr(env, js);
    else env->ExceptionClear();
    if (js) env->DeleteLocalRef(js);
  } else {
    env->ExceptionClear();
  }
  std::string head = std::string("[") + tag + "] class=" + cname + "\r\n";
  DWORD w = 0;
  WriteFile(hf, head.c_str(), (DWORD)head.size(), &w, nullptr);
  jmethodID mFields = MemberMethod(env, cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
  jmethodID mMethods = MemberMethod(env, cCls, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;");
  if (mFields) {
    jobjectArray arr = (jobjectArray)env->CallObjectMethod(cls, mFields);
    if (arr && !env->ExceptionCheck()) {
      jclass fCls = env->FindClass("java/lang/reflect/Field");
      jmethodID mFN = fCls ? MemberMethod(env, fCls, "getName", "()Ljava/lang/String;") : nullptr;
      jmethodID mGT = fCls ? MemberMethod(env, fCls, "getType", "()Ljava/lang/Class;") : nullptr;
      jmethodID mGM = fCls ? MemberMethod(env, fCls, "getModifiers", "()I") : nullptr;
      jclass modCls = env->FindClass("java/lang/reflect/Modifier");
      jmethodID mIsS = modCls ? StaticMethod(env, modCls, "isStatic", "(I)Z") : nullptr;
      const jsize n = env->GetArrayLength(arr);
      std::string line = "  fields(" + std::to_string((int)n) + "): ";
      for (jsize i = 0; i < n; ++i) {
        jobject f = env->GetObjectArrayElement(arr, i);
        if (f && mFN && !env->ExceptionCheck()) {
          jstring js = (jstring)env->CallObjectMethod(f, mFN);
          std::string fn = (js && !env->ExceptionCheck()) ? JStr(env, js) : "?";
          if (js) env->DeleteLocalRef(js);
          else env->ExceptionClear();
          std::string tn = "?"; bool st = false;
          if (mGT) {
            jobject t = env->CallObjectMethod(f, mGT);
            if (t && !env->ExceptionCheck() && mName) {
              jstring jt = (jstring)env->CallObjectMethod(t, mName);
              if (jt && !env->ExceptionCheck()) tn = JStr(env, jt);
              else env->ExceptionClear();
              if (jt) env->DeleteLocalRef(jt);
            } else {
              env->ExceptionClear();
            }
            if (t) env->DeleteLocalRef(t);
          }
          if (mGM && mIsS) {
            const jint mo = env->CallIntMethod(f, mGM);
            if (!env->ExceptionCheck()) st = env->CallStaticBooleanMethod(modCls, mIsS, mo) != 0;
            else env->ExceptionClear();
          }
          // Acorta tipos java.lang.* para que el log quepa en una linea.
          if (tn.rfind("java.lang.", 0) == 0) tn = tn.substr(10);
          if (tn.rfind("net.minecraft.", 0) == 0) tn = tn.substr(14);
          line += fn + ":" + tn + (st ? ":S " : " ");
          if (env->ExceptionCheck()) env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        if (f) env->DeleteLocalRef(f);
      }
      line += "\r\n";
      WriteFile(hf, line.c_str(), (DWORD)line.size(), &w, nullptr);
      if (modCls) env->DeleteLocalRef(modCls);
      if (fCls) env->DeleteLocalRef(fCls);
      env->DeleteLocalRef(arr);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  if (mMethods) {
    jobjectArray arr = (jobjectArray)env->CallObjectMethod(cls, mMethods);
    if (arr && !env->ExceptionCheck()) {
      jclass mCls = env->FindClass("java/lang/reflect/Method");
      jmethodID mTS = mCls ? MemberMethod(env, mCls, "toString", "()Ljava/lang/String;") : nullptr;
      const jsize n = env->GetArrayLength(arr);
      std::string line = "  methods(" + std::to_string((int)n) + "): ";
      for (jsize i = 0; i < n; ++i) {
        jobject m = env->GetObjectArrayElement(arr, i);
        if (m && mTS && !env->ExceptionCheck()) {
          jstring js = (jstring)env->CallObjectMethod(m, mTS);
          if (js && !env->ExceptionCheck()) {
            std::string ms = JStr(env, js);
            // Recorta el prefijo "ave." / modificadores para comparar rapido.
            line += ms + " | ";
          } else {
            env->ExceptionClear();
          }
          if (js) env->DeleteLocalRef(js);
        } else {
          env->ExceptionClear();
        }
        if (m) env->DeleteLocalRef(m);
      }
      line += "\r\n";
      WriteFile(hf, line.c_str(), (DWORD)line.size(), &w, nullptr);
      if (mCls) env->DeleteLocalRef(mCls);
      env->DeleteLocalRef(arr);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(cCls);
}

static void DumpMappings(JNIEnv* env, bool ok) {
  char tmp[MAX_PATH] = {};
  if (!GetTempPathA(MAX_PATH, tmp)) return;
  std::string path = std::string(tmp) + "cloudclient_mappings.log";
  HANDLE hf = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (hf == INVALID_HANDLE_VALUE) return;
  DWORD w = 0;
  std::string head = std::string("resolved=") + (ok ? "1" : "0") +
                     " obf=" + (g_isObfuscated ? "1" : "0") +
                     " lunar=" + (g_isLunar ? "1" : "0") +
                     " lunarDetail=" + g_lunarDetail +
                     " status=" + g_status + "\r\n";
  WriteFile(hf, head.c_str(), (DWORD)head.size(), &w, nullptr);
  if (!LoaderLine().empty()) {
    std::string ll = LoaderLine() + "\r\n";
    WriteFile(hf, ll.c_str(), (DWORD)ll.size(), &w, nullptr);
  }
  auto probe = [&](const char* label, bool found) {
    std::string l = std::string("probe ") + label + "=" + (found ? "1" : "0") + "\r\n";
    WriteFile(hf, l.c_str(), (DWORD)l.size(), &w, nullptr);
  };
  // Accessor de instancia en los esquemas reales. La firma se construye del
  // nombre binario REAL de la clase: los sondes viejos usaban "()Lave;" para SRG
  // y notch y por eso daban 0 aunque el metodo existiera.
  if (g_minecraftClass) {
    const std::string bin = ClassBinaryName(env, g_minecraftClass);
    const std::string sig = "()L" + bin + ";";
    probe("getMinecraft_MCP", StaticMethod(env, g_minecraftClass, "getMinecraft", sig.c_str()) != nullptr);
    env->ExceptionClear();
    probe("getMinecraft_SRG", StaticMethod(env, g_minecraftClass, "func_71410_x", sig.c_str()) != nullptr);
    env->ExceptionClear();
    probe("getMinecraft_SRG_alt", StaticMethod(env, g_minecraftClass, "func_155259_f", sig.c_str()) != nullptr);
    env->ExceptionClear();
    probe("getMinecraft_notch", StaticMethod(env, g_minecraftClass, "A", "()Lave;") != nullptr);
    env->ExceptionClear();
  }
  DumpClassMembers(env, hf, "Minecraft", g_minecraftClass);
  // Instancias reales (sus clases dicen el esquema sin adivinar).
  jobject player = nullptr, world = nullptr;
  if (g_fThePlayer && g_minecraft)
    player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
  if (g_fTheWorld && g_minecraft)
    world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
  if (player) {
    jclass pCls = env->GetObjectClass(player);
    DumpClassMembers(env, hf, "thePlayer", pCls);
    env->DeleteLocalRef(pCls);
    env->DeleteLocalRef(player);
  }
  if (world) {
    jclass wCls = env->GetObjectClass(world);
    DumpClassMembers(env, hf, "theWorld", wCls);
    env->DeleteLocalRef(wCls);
    env->DeleteLocalRef(world);
  }
  // GameSettings + KeyBinding (nombres reales de keyBindSneak).
  if (g_minecraft) {
    jclass mcCls = env->GetObjectClass(g_minecraft);
    jfieldID fSet = MemberField(env, mcCls, "gameSettings", "Lnet/minecraft/client/settings/GameSettings;");
    if (!fSet) { env->ExceptionClear(); fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;"); }
    if (!fSet) {
      // Barrrido por tipo: busca el campo cuyo tipo se llame *GameSettings.
      env->ExceptionClear();
      jclass cCls = env->FindClass("java/lang/Class");
      jmethodID mGF = cCls ? MemberMethod(env, cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;") : nullptr;
      if (mGF) {
        jobjectArray arr = (jobjectArray)env->CallObjectMethod(mcCls, mGF);
        if (arr && !env->ExceptionCheck()) {
          jclass fCls = env->FindClass("java/lang/reflect/Field");
          jmethodID mFN = fCls ? MemberMethod(env, fCls, "getName", "()Ljava/lang/String;") : nullptr;
          jmethodID mGT = fCls ? MemberMethod(env, fCls, "getType", "()Ljava/lang/Class;") : nullptr;
          jmethodID mTN = cCls ? MemberMethod(env, cCls, "getName", "()Ljava/lang/String;") : nullptr;
          const jsize n = env->GetArrayLength(arr);
          for (jsize i = 0; i < n && !fSet; ++i) {
            jobject f = env->GetObjectArrayElement(arr, i);
            if (f && mGT && mTN && !env->ExceptionCheck()) {
              jobject t = env->CallObjectMethod(f, mGT);
              if (t && !env->ExceptionCheck()) {
                jstring js = (jstring)env->CallObjectMethod(t, mTN);
                std::string tn = (js && !env->ExceptionCheck()) ? JStr(env, js) : "";
                if (js) env->DeleteLocalRef(js);
                if (tn.find("GameSettings") != std::string::npos && mFN) {
                  jstring jn = (jstring)env->CallObjectMethod(f, mFN);
                  std::string fn = (jn && !env->ExceptionCheck()) ? JStr(env, jn) : "";
                  if (jn) env->DeleteLocalRef(jn);
                  std::string l = std::string("found gameSettings field=") + fn + " type=" + tn + "\r\n";
                  WriteFile(hf, l.c_str(), (DWORD)l.size(), &w, nullptr);
                }
                env->DeleteLocalRef(t);
              } else {
                env->ExceptionClear();
              }
            } else {
              env->ExceptionClear();
            }
            if (f) env->DeleteLocalRef(f);
          }
          if (fCls) env->DeleteLocalRef(fCls);
          env->DeleteLocalRef(arr);
        } else {
          env->ExceptionClear();
        }
      }
      if (cCls) env->DeleteLocalRef(cCls);
    }
    jobject gs = (fSet && !env->ExceptionCheck()) ? env->GetObjectField(g_minecraft, fSet) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); gs = nullptr; }
    if (gs) {
      jclass gsCls = env->GetObjectClass(gs);
      DumpClassMembers(env, hf, "GameSettings", gsCls);
      env->DeleteLocalRef(gsCls);
      env->DeleteLocalRef(gs);
    }
    env->DeleteLocalRef(mcCls);
  }
  CloseHandle(hf);
}

bool IsInGui() {
  if (!g_resolved || !g_fCurrentScreen) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject screen = env->GetObjectField(g_minecraft, g_fCurrentScreen);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  if (!screen) { g_screenClass = "null"; return false; }
  // Nombre runtime de la clase del valor (sin mappings): getName es de
  // java.lang.Class, así que el methodID se saca de esa clase y se invoca
  // sobre el objeto Class. Revela el nombre real en Lunar/ofuscado y delata
  // un campo mal resuelto.
  {
    g_screenClass = "err";
    jclass vc = env->GetObjectClass(screen);
    if (vc && !env->ExceptionCheck()) {
      jclass cCls = FindClassCached(env, "java/lang/Class");
      jmethodID mTN =
          cCls ? MemberMethod(env, cCls, "getName", "()Ljava/lang/String;") : nullptr;
      if (mTN && !env->ExceptionCheck()) {
        jstring js = (jstring)env->CallObjectMethod(vc, mTN);
        if (js && !env->ExceptionCheck()) {
          const char* u = env->GetStringUTFChars(js, nullptr);
          if (u) {
            g_screenClass = u;
            env->ReleaseStringUTFChars(js, u);
          }
        } else {
          env->ExceptionClear();
        }
        if (js) env->DeleteLocalRef(js);
      } else {
        env->ExceptionClear();
      }
      if (cCls) env->DeleteLocalRef(cCls);
      env->DeleteLocalRef(vc);
    } else {
      env->ExceptionClear();
    }
  }
  // Validación de tipo cuando la clase resuelve (MCP/Forge): evita falsos
  // positivos si el campo apuntó a otro objeto no-nulo en un entorno raro.
  // En ofuscado la clase no resuelve y se confía en non-null (como antes).
  bool inGui = true;
  jclass guiCls = CachedClass(env, "net/minecraft/client/gui/GuiScreen");
  if (guiCls) {
    inGui = env->IsInstanceOf(screen, guiCls) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); inGui = true; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(screen);
  return inGui;
}

int GetHurtTime() {
  if (!g_resolved) return 0;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return 0;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return 0; }

  jclass pClass = env->GetObjectClass(player);
  // hurtTime: MCP `hurtTime`, SRG `field_70737_aN`, notch `au` (y `av` en
  // algunas builds 1.8.9).
  jfieldID fHurt = FindField3(env, pClass, "hurtTime", "field_70737_aN", "au", "I");
  if (!fHurt) { env->ExceptionClear(); fHurt = MemberField(env, pClass, "av", "I"); }

  int hurt = 0;
  if (fHurt) {
    hurt = env->GetIntField(player, fHurt);
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);
  return hurt;
}

// EntityLivingBase.landMovementFactor: el `speed` que el juego pasa a
// moveFlying (~0.1 en tierra). Sin el, FastAccel usa un limite ~10x mayor y
// deja de actuar. <0 si no resuelve.
float GetLandMovementFactor() {
  if (!g_resolved) return -1.0f;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1.0f;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return -1.0f; }
  jclass pClass = env->GetObjectClass(player);
  jfieldID f = MemberField(env, pClass, "landMovementFactor", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, pClass, "field_70743_bD", "F"); }
  float value = -1.0f;
  if (f) {
    value = env->GetFloatField(player, f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); value = -1.0f; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);
  return value;
}

// ticksExisted del jugador local. Es el contador de tick del juego: lo usan los
// modulos que editan motion para aplicar el cambio UNA sola vez por tick.
int GetLocalTicks() {  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return -1; }

  jclass pClass = env->GetObjectClass(player);
  jfieldID fTicks = MemberField(env, pClass, "ticksExisted", "I");
  if (!fTicks) { env->ExceptionClear(); fTicks = MemberField(env, pClass, "field_70173_aa", "I"); }

  int ticks = -1;
  if (fTicks) {
    ticks = env->GetIntField(player, fTicks);
    if (env->ExceptionCheck()) { env->ExceptionClear(); ticks = -1; }
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);
  return ticks;
}

bool SetRightClickDelay(int delayTicks) {
  if (!g_resolved || !g_fRightClickDelay) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  env->SetIntField(g_minecraft, g_fRightClickDelay, delayTicks);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  return true;
}

bool IsLookingAtEntity() {
  if (!g_resolved || !g_fObjectMouseOver || !g_fEntityHit) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mop) { env->ExceptionClear(); return false; }

  jobject hit = env->GetObjectField(mop, g_fEntityHit);
  bool found = (hit != nullptr);
  if (hit) env->DeleteLocalRef(hit);
  env->DeleteLocalRef(mop);
  return found;
}

bool GetLookedEntityYaw(float& yaw) {
  yaw = 0.0f;
  if (!g_resolved || !g_fObjectMouseOver || !g_fEntityHit) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mop) { env->ExceptionClear(); return false; }
  jobject hit = env->GetObjectField(mop, g_fEntityHit);
  bool ok = false;
  if (hit && !env->ExceptionCheck()) {
    jclass c = env->GetObjectClass(hit);
    jfieldID f = MemberField(env, c, "rotationYaw", "F");
    if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70177_z", "F"); }
    if (f) {
      yaw = env->GetFloatField(hit, f);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(c);
    env->DeleteLocalRef(hit);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mop);
  return ok;
}

// Mira sobre un BLOQUE alcanzable (objectMouseOver.typeOfHit == BLOCK).
//
// Es la senal que necesita el autoclicker para su "Break Blocks": con la mira
// sobre un bloque, un clic generado NO puede golpear a nadie (el trazado choca
// antes con el bloque), solo (re)inicia el picado. Por eso el modulo puede
// sostener el boton sin perder ningun ataque, y el picado arranca de verdad
// (curBlockDamageMP tarda ~1 tick en superar el umbral de IsHittingBlock, asi
// que "esperar a IsHittingBlock" llegaba siempre tarde y el UP del ciclo
// reiniciaba el progreso: el "a veces rompo bloques y a veces no").
//
// Solo lee el TIPO (ni posicion ni nombre del bloque): es barato, pero sigue
// siendo una consulta JNI, asi que el llamador la cachea (ver CombatModules).
bool IsLookingAtBlock() {
  if (!g_resolved || !g_fObjectMouseOver) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mop) { env->ExceptionClear(); return false; }

  bool isBlock = false;
  jclass mCls = env->GetObjectClass(mop);
  jfieldID fType = MemberField(env, mCls, "typeOfHit",
      "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
  if (!fType) {
    env->ExceptionClear();
    fType = MemberField(env, mCls, "field_72313_a",
        "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
  }
  if (fType) {
    jobject type = env->GetObjectField(mop, fType);
    if (type && !env->ExceptionCheck()) {
      jclass tCls = env->GetObjectClass(type);
      jmethodID mName = MemberMethod(env, tCls, "name", "()Ljava/lang/String;");
      if (!mName) { env->ExceptionClear(); mName = MemberMethod(env, tCls, "func_176610_l", "()Ljava/lang/String;"); }
      if (mName) {
        jstring js = (jstring)env->CallObjectMethod(type, mName);
        if (js && !env->ExceptionCheck()) {
          const char* utf = env->GetStringUTFChars(js, nullptr);
          if (utf) {
            isBlock = (strcmp(utf, "BLOCK") == 0);
            env->ReleaseStringUTFChars(js, utf);
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(js);
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(tCls);
      env->DeleteLocalRef(type);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mCls);
  env->DeleteLocalRef(mop);
  return isBlock;
}

// ---------------------------------------------------------------------------
// Resolucion de campos/metodos por las TRES convenciones de nombre del runtime:
//   * MCP   (cliente deobfuscado de desarrollo),
//   * SRG   (Forge en PRODUCCION: clases con nombre MCP y miembros `field_` /
//            `func_`; es el caso de **Lunar Client + Forge**),
//   * notch (vanilla ofuscado 1.8.9 / Lunar sin Forge).
// El orden importa (MCP -> SRG -> notch) y `srg`/`obf` pueden ser nullptr si ese
// esquema no existe para ese miembro. SIN el intento SRG, en un runtime
// Lunar+Forge las lecturas de posicion/estado fallaban TODAS (posX es
// field_70165_t, no `s`) y todo lo que depende de ellas quedaba inerte: camara
// del HUD/ESP (Chams), aim por posicion, sprint omni... El log %TEMP%\
// cloudclient_mappings.log dice que esquema usa el juego (obf=1 => notch).
// ---------------------------------------------------------------------------
static jfieldID FindField3(JNIEnv* env, jclass cls, const char* mcp, const char* srg,
                           const char* obf, const char* sig) {
  if (!cls || !sig) return nullptr;
  jfieldID f = mcp ? MemberField(env, cls, mcp, sig) : nullptr;
  if (!f && srg) { env->ExceptionClear(); f = MemberField(env, cls, srg, sig); }
  if (!f && obf) { env->ExceptionClear(); f = MemberField(env, cls, obf, sig); }
  if (!f) env->ExceptionClear();
  return f;
}

static jmethodID FindMethod3(JNIEnv* env, jclass cls, const char* mcp, const char* srg,
                             const char* obf, const char* sig) {
  if (!cls || !sig) return nullptr;
  jmethodID m = mcp ? MemberMethod(env, cls, mcp, sig) : nullptr;
  if (!m && srg) { env->ExceptionClear(); m = MemberMethod(env, cls, srg, sig); }
  if (!m && obf) { env->ExceptionClear(); m = MemberMethod(env, cls, obf, sig); }
  if (!m) env->ExceptionClear();
  return m;
}

bool GetLocalPlayer(double& x, double& y, double& z, float& yaw, float& pitch) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jfieldID fx = FindField3(env, eClass, "posX", "field_70165_t", "s", "D");
  jfieldID fy = FindField3(env, eClass, "posY", "field_70163_u", "t", "D");
  jfieldID fz = FindField3(env, eClass, "posZ", "field_70161_v", "u", "D");
  jfieldID fyaw = FindField3(env, eClass, "rotationYaw", "field_70177_z", "y", "F");
  jfieldID fpitch = FindField3(env, eClass, "rotationPitch", "field_70125_A", "z", "F");

  if (!fx || !fy || !fz || !fyaw || !fpitch) {
    env->ExceptionClear();
    env->DeleteLocalRef(eClass);
    env->DeleteLocalRef(player);
    return false;
  }

  x = env->GetDoubleField(player, fx);
  y = env->GetDoubleField(player, fy);
  z = env->GetDoubleField(player, fz);
  yaw = env->GetFloatField(player, fyaw);
  pitch = env->GetFloatField(player, fpitch);

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return true;
}

bool GetBestTarget(double& ex, double& ey, double& ez, float maxRange, float maxFov) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }

  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }

  int size = env->CallIntMethod(list, g_listSize);
  if (env->ExceptionCheck() || size <= 1) {
    env->ExceptionClear();
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }

  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  double bestDist = maxRange;
  bool found = false;

  for (int i = 0; i < size; i++) {
    jobject entity = env->CallObjectMethod(list, g_listGet, i);
    if (!entity) continue;

    // Saltar el propio jugador
    if (env->IsSameObject(entity, player)) {
      env->DeleteLocalRef(entity);
      continue;
    }

    jclass eCls = env->GetObjectClass(entity);
    jfieldID fx = MemberField(env, eCls, g_isObfuscated ? "s" : "posX", "D");
    jfieldID fy = MemberField(env, eCls, g_isObfuscated ? "t" : "posY", "D");
    jfieldID fz = MemberField(env, eCls, g_isObfuscated ? "u" : "posZ", "D");

    if (fx && fy && fz) {
      double tx = env->GetDoubleField(entity, fx);
      double ty = env->GetDoubleField(entity, fy);
      double tz = env->GetDoubleField(entity, fz);

      double dx = tx - px, dy = ty - py, dz = tz - pz;
      double dist = sqrt(dx * dx + dz * dz);

      if (dist <= bestDist && dist > 0.4) {
        // Angulo respecto al jugador
        float targetYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
        float dYaw = targetYaw - pyaw;
        while (dYaw > 180.f) dYaw -= 360.f;
        while (dYaw < -180.f) dYaw += 360.f;

        if (fabs(dYaw) <= maxFov) {
          bestDist = dist;
          ex = tx;
          ey = ty;
          ez = tz;
          found = true;
        }
      }
    } else {
      env->ExceptionClear();
    }

    env->DeleteLocalRef(eCls);
    env->DeleteLocalRef(entity);
  }

  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return found;
}

bool ApplyReach(float distance) {
  // HONESTO: en 1.8.9 el alcance de entidad (3.0 m) esta cableado en el
  // raycast de getMouseOver: no existe un campo "entityReach" que editar por
  // JNI (el de bloques es otro camino). Devolver true aqui seria mentir.
  // El Reach REAL vive en Modules::Reach::Update (VelocityReach.cpp):
  // asistencia por AttackEntityAt cuando el objetivo esta apuntado entre
  // 3.0 m y el alcance configurado (el servidor ve paquetes de ataque
  // legitimos). Este stub queda en false a proposito.
  (void)distance;
  if (!g_resolved) return false;
  return false;
}

bool ApplyVelocity(float horizontalPct, float verticalPct, float chance, bool onlyHurt) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  // Si onlyHurt esta activo, solo aplicamos cuando hay daño registrado
  if (onlyHurt) {
    int hurt = GetHurtTime();
    if (hurt <= 0) return false;
  }

  // Comprobar chance aleatorio
  if (chance < 100.0f) {
    if (Random::Float(0.0f, 100.0f) > chance) return false;
  }

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jfieldID fmx = FindField3(env, eClass, "motionX", "field_70159_w", "v", "D");
  jfieldID fmy = FindField3(env, eClass, "motionY", "field_70181_x", "w", "D");
  jfieldID fmz = FindField3(env, eClass, "motionZ", "field_70179_y", "x", "D");
  if (!fmx || !fmy || !fmz) {
    env->ExceptionClear();
    fmx = MemberField(env, eClass, "motionX", "D");
    fmy = MemberField(env, eClass, "motionY", "D");
    fmz = MemberField(env, eClass, "motionZ", "D");
  }

  if (fmx && fmy && fmz) {
    double mx = env->GetDoubleField(player, fmx);
    double my = env->GetDoubleField(player, fmy);
    double mz = env->GetDoubleField(player, fmz);

    double hScale = horizontalPct / 100.0;
    env->SetDoubleField(player, fmx, mx * hScale);
    env->SetDoubleField(player, fmz, mz * hScale);

    if (verticalPct < 100.0f) {
      env->SetDoubleField(player, fmy, my * (verticalPct / 100.0));
    }
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return true;
}

bool SetMouseGrabbed(bool grabbed) {
  JNIEnv* env = Env();
  if (!env) return false;

  jclass cls = g_mouseClass;
  jmethodID mid = g_setGrabbed;

  if (!cls || !mid) {
    jclass localCls = FindClassCached(env, "org/lwjgl/input/Mouse");
    if (!localCls) {
      env->ExceptionClear();
      return false;
    }
    mid = StaticMethod(env, localCls, "setGrabbed", "(Z)V");
    if (!mid) {
      env->ExceptionClear();
      env->DeleteLocalRef(localCls);
      return false;
    }
    cls = localCls;
  }

  env->CallStaticVoidMethod(cls, mid, (jboolean)grabbed);
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
  }

  if (cls != g_mouseClass) {
    env->DeleteLocalRef(cls);
  }
  return true;
}

bool IsMouseGrabbed() {
  JNIEnv* env = Env();
  if (!env) return false;

  jclass cls = g_mouseClass;
  jmethodID mid = g_isGrabbed;

  if (!cls || !mid) {
    jclass localCls = FindClassCached(env, "org/lwjgl/input/Mouse");
    if (!localCls) {
      env->ExceptionClear();
      return false;
    }
    mid = StaticMethod(env, localCls, "isGrabbed", "()Z");
    if (!mid) {
      env->ExceptionClear();
      env->DeleteLocalRef(localCls);
      return false;
    }
    cls = localCls;
  }

  jboolean res = env->CallStaticBooleanMethod(cls, mid);
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
    res = false;
  }

  if (cls != g_mouseClass) {
    env->DeleteLocalRef(cls);
  }
  return res != 0;
}

// ---------------------------------------------------------------------------
// Congelado de camara en 3 capas (todas activas mientras el menu vive):
//   1) SetMouseFrozen(true): override nativo de Mouse.getDX/getDY via
//      RegisterNatives => SIEMPRE devuelven 0 a Minecraft. Es la unica
//      tecnica independiente del orden interno de LWJGL (poll antes o
//      despues del swap de buffers) y del guard interno del juego.
//   2) DrainMouseDeltas: consume getDX/getDY y pone a CERO los campos
//      estaticos dx/dy de LWJGL 2 (por si la capa 1 no esta disponible).
//   3) SetMouseGrabbed(false): el codigo de camara de 1.8 respete o no
//      isGrabbed(), con las capas 1 y 2 la rotacion queda anulada.
// ---------------------------------------------------------------------------
static void EnsureMouseBindings(JNIEnv* env) {
  if (!g_mouseClass) {
    jclass localCls = FindClassCached(env, "org/lwjgl/input/Mouse");
    if (!localCls) { env->ExceptionClear(); return; }
    g_mouseClass = (jclass)env->NewGlobalRef(localCls);
    env->DeleteLocalRef(localCls);
  }
  if (!g_getDX) { g_getDX = StaticMethod(env, g_mouseClass, "getDX", "()I"); if (env->ExceptionCheck()) env->ExceptionClear(); }
  if (!g_getDY) { g_getDY = StaticMethod(env, g_mouseClass, "getDY", "()I"); if (env->ExceptionCheck()) env->ExceptionClear(); }
  if (!g_fMouseDx) { g_fMouseDx = StaticField(env, g_mouseClass, "dx", "I"); if (env->ExceptionCheck()) env->ExceptionClear(); }
  if (!g_fMouseDy) { g_fMouseDy = StaticField(env, g_mouseClass, "dy", "I"); if (env->ExceptionCheck()) env->ExceptionClear(); }
}

bool DrainMouseDeltas() {
  JNIEnv* env = Env();
  if (!env) return false;
  EnsureMouseBindings(env);
  if (!g_mouseClass) return false;

  bool ok = false;
  if (g_getDX) { env->CallStaticIntMethod(g_mouseClass, g_getDX); ok = true; }
  if (g_getDY) { env->CallStaticIntMethod(g_mouseClass, g_getDY); }
  if (env->ExceptionCheck()) env->ExceptionClear();

  // Cero fisico de los acumuladores estaticos dx/dy de LWJGL 2: aunque el
  // juego vuelva a leerlos en el mismo frame, la camara no recibe nada.
  if (g_fMouseDx) env->SetStaticIntField(g_mouseClass, g_fMouseDx, (jint)0);
  if (g_fMouseDy) env->SetStaticIntField(g_mouseClass, g_fMouseDy, (jint)0);
  if (env->ExceptionCheck()) env->ExceptionClear();
  return ok;
}

// ---- Capa 1: override nativo de getDX/getDY ----
typedef jint (JNICALL* MouseDeltaFn)(JNIEnv*, jclass);

static jint JNICALL HookedGetDX(JNIEnv* env, jclass cls) {
  if (s_mouseMode.load(std::memory_order_relaxed) == 2 && s_realGetDX) {
    const jint v = ((MouseDeltaFn)s_realGetDX)(env, cls);
    s_captureDX.fetch_add(v, std::memory_order_relaxed);
    return 0;
  }
  return 0;
}

static jint JNICALL HookedGetDY(JNIEnv* env, jclass cls) {
  if (s_mouseMode.load(std::memory_order_relaxed) == 2 && s_realGetDY) {
    const jint v = ((MouseDeltaFn)s_realGetDY)(env, cls);
    s_captureDY.fetch_add(v, std::memory_order_relaxed);
    return 0;
  }
  return 0;
}

static bool ResolveRealMouseNatives() {
  if (s_realGetDX && s_realGetDY) return true;
  // La implementacion nativa original vive exportada en la DLL de LWJGL.
  const char* names[] = { "lwjgl.dll", "lwjgl64.dll", "lwjgl32.dll" };
  HMODULE lw = nullptr;
  for (const char* n : names) { lw = GetModuleHandleA(n); if (lw) break; }
  if (!lw) {
    for (const char* n : names) { lw = LoadLibraryA(n); if (lw) break; }
  }
  if (!lw) return false;
  s_realGetDX = (void*)GetProcAddress(lw, "Java_org_lwjgl_input_Mouse_getDX");
  s_realGetDY = (void*)GetProcAddress(lw, "Java_org_lwjgl_input_Mouse_getDY");
  return s_realGetDX && s_realGetDY;
}

// Registra el modo de raton:
//   0 normal (nativos originales),
//   1 congelado (getDX/getDY -> 0 para el menu),
//   2 captura (getDX/getDY -> 0 para el juego + deltas acumulados para Free Look).
static bool ApplyMouseMode(int mode) {
  if (s_mouseMode.load() == mode) return true;
  JNIEnv* env = Env();
  if (!env) return false;
  EnsureMouseBindings(env);
  if (!g_mouseClass) return false;
  if (!ResolveRealMouseNatives()) return false;

  JNINativeMethod methods[2];
  methods[0].name = (char*)"getDX"; methods[0].signature = (char*)"()I";
  methods[1].name = (char*)"getDY"; methods[1].signature = (char*)"()I";
  const bool hook = (mode == 1 || mode == 2);
  methods[0].fnPtr = hook ? (void*)&HookedGetDX : s_realGetDX;
  methods[1].fnPtr = hook ? (void*)&HookedGetDY : s_realGetDY;

  if (env->RegisterNatives(g_mouseClass, methods, 2) != JNI_OK) {
    if (env->ExceptionCheck()) env->ExceptionClear();
    return false;
  }
  s_mouseMode.store(mode);
  if (mode == 1) {
    DrainMouseDeltas();
  } else {
    s_captureDX.store(0);
    s_captureDY.store(0);
  }
  return true;
}

bool SetMouseFrozen(bool freeze) {
  if (freeze) return ApplyMouseMode(1);
  // Si Free Look tiene la captura, el menu no debe devolver el raton al juego.
  if (s_mouseMode.load() == 1) return ApplyMouseMode(0);
  return true;
}

bool SetMouseCapture(bool capture) {
  if (capture) {
    if (s_mouseMode.load() == 2) return true;
    // El menu congelado tiene prioridad sobre Free Look.
    if (s_mouseMode.load() == 1) return false;
    return ApplyMouseMode(2);
  }
  if (s_mouseMode.load() == 2) return ApplyMouseMode(0);
  return true;
}

bool ConsumeMouseDelta(int& dx, int& dy) {
  dx = s_captureDX.exchange(0);
  dy = s_captureDY.exchange(0);
  return s_mouseMode.load() == 2;
}

bool SetPlayerAngles(float yaw, float pitch) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jfieldID fyaw = FindField3(env, eClass, "rotationYaw", "field_70177_z", "y", "F");
  jfieldID fpitch = FindField3(env, eClass, "rotationPitch", "field_70125_A", "z", "F");
  if (fyaw && fpitch) {
    env->SetFloatField(player, fyaw, yaw);
    env->SetFloatField(player, fpitch, pitch);
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return true;
}

bool SetThirdPersonView(int view) {
  if (view < 0 || view > 2) return false;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;

  jclass clsMc = env->GetObjectClass(g_minecraft);
  if (!clsMc) { env->ExceptionClear(); return false; }
  jfieldID fSet = MemberField(env, clsMc, "gameSettings",
                              "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) {
    env->ExceptionClear();
    fSet = MemberField(env, clsMc, "field_71474_y",
                       "Lnet/minecraft/client/settings/GameSettings;");
  }
  env->DeleteLocalRef(clsMc);
  if (!fSet) return false;

  jobject gs = env->GetObjectField(g_minecraft, fSet);
  if (env->ExceptionCheck() || !gs) { env->ExceptionClear(); return false; }
  jclass gsCls = env->GetObjectClass(gs);
  bool ok = false;
  if (gsCls) {
    jfieldID fTp = MemberField(env, gsCls, "thirdPersonView", "I");
    if (!fTp) { env->ExceptionClear(); fTp = MemberField(env, gsCls, "field_74320_O", "I"); }
    if (fTp) {
      env->SetIntField(gs, fTp, (jint)view);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(gsCls);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(gs);
  return ok;
}

bool SetBodyAngles(float bodyYaw, float headYaw) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  bool ok = false;
  if (c) {
    jfieldID fb = MemberField(env, c, "renderYawOffset", "F");
    if (!fb) { env->ExceptionClear(); fb = MemberField(env, c, "field_70761_aq", "F"); }
    jfieldID fh = MemberField(env, c, "rotationYawHead", "F");
    if (!fh) { env->ExceptionClear(); fh = MemberField(env, c, "field_70759_as", "F"); }
    if (fb) env->SetFloatField(player, fb, bodyYaw);
    if (fh) env->SetFloatField(player, fh, headYaw);
    ok = (fb || fh) && !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
    env->DeleteLocalRef(c);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(player);
  return ok;
}

// ---------------------------------------------------------------------------
// Free Look: camara independiente del cuerpo.
//
// El juego calcula la camara a partir de Minecraft.renderViewEntity. Para no
// tocar la rotacion que se envia al servidor se usa una entidad dummy como
// renderViewEntity: su posicion sigue al jugador y su rotacion es la de la
// camara libre. El cuerpo (thePlayer.rotationYaw/Pitch) se queda congelado
// porque SetMouseCapture devuelve 0 a Mouse.getDX/getDY y acumula los deltas.
// Al desactivar se restaura el renderViewEntity original y se gira el cuerpo
// hacia la ultima camara (mismo comportamiento que FreeLookModule).
// ---------------------------------------------------------------------------
static jclass ResolveEntityClass(JNIEnv* env, jobject player) {
  jclass c = env->GetObjectClass(player);
  if (!c) { env->ExceptionClear(); return nullptr; }
  jclass obj = env->FindClass("java/lang/Object");
  for (;;) {
    jclass sup = env->GetSuperclass(c);
    if (!sup || env->ExceptionCheck()) { env->ExceptionClear(); break; }
    if (obj && env->IsSameObject(sup, obj)) { env->DeleteLocalRef(sup); break; }
    env->DeleteLocalRef(c);
    c = sup;
    if (!c) break;
  }
  if (obj) env->DeleteLocalRef(obj);
  return c;
}

// Busca un constructor con `arity` parametros cuyo primero sea el mundo.
static jmethodID FindCtorArity(JNIEnv* env, jclass cls, jobject world, int arity) {
  jclass classCls = env->FindClass("java/lang/Class");
  jclass ctorCls = env->FindClass("java/lang/reflect/Constructor");
  if (!classCls || !ctorCls) { env->ExceptionClear(); return nullptr; }
  jmethodID getCtors = env->GetMethodID(classCls, "getDeclaredConstructors",
                                        "()[Ljava/lang/reflect/Constructor;");
  jmethodID getParams = env->GetMethodID(ctorCls, "getParameterTypes",
                                         "()[Ljava/lang/Class;");
  jmethodID isAssignable = env->GetMethodID(classCls, "isAssignableFrom",
                                            "(Ljava/lang/Class;)Z");
  jclass worldCls = env->GetObjectClass(world);
  jmethodID result = nullptr;
  jobjectArray arr = (getCtors && worldCls)
      ? (jobjectArray)env->CallObjectMethod(cls, getCtors) : nullptr;
  if (arr && !env->ExceptionCheck()) {
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n && !result; ++i) {
      jobject ctor = env->GetObjectArrayElement(arr, i);
      if (!ctor || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      jobjectArray params = (jobjectArray)env->CallObjectMethod(ctor, getParams);
      if (params && !env->ExceptionCheck() && env->GetArrayLength(params) == arity) {
        jclass p0 = (jclass)env->GetObjectArrayElement(params, 0);
        if (p0 && !env->ExceptionCheck()) {
          const jboolean ok = env->CallBooleanMethod(p0, isAssignable, worldCls);
          if (!env->ExceptionCheck() && ok) {
            result = env->FromReflectedMethod(ctor);
            if (env->ExceptionCheck()) { env->ExceptionClear(); result = nullptr; }
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(p0);
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(params);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(ctor);
    }
    env->DeleteLocalRef(arr);
  } else {
    env->ExceptionClear();
  }
  if (worldCls) env->DeleteLocalRef(worldCls);
  if (classCls) env->DeleteLocalRef(classCls);
  if (ctorCls) env->DeleteLocalRef(ctorCls);
  return result;
}

static jobject MakeGameProfile(JNIEnv* env) {
  jclass gpCls = FindClassCached(env, "com/mojang/authlib/GameProfile");
  if (!gpCls) { env->ExceptionClear(); return nullptr; }
  jclass uuidCls = env->FindClass("java/util/UUID");
  jmethodID random = uuidCls
      ? env->GetStaticMethodID(uuidCls, "randomUUID", "()Ljava/util/UUID;") : nullptr;
  jmethodID ctor = env->GetMethodID(gpCls, "<init>",
                                    "(Ljava/util/UUID;Ljava/lang/String;)V");
  jobject profile = nullptr;
  if (random && ctor) {
    jobject uuid = env->CallStaticObjectMethod(uuidCls, random);
    jstring name = env->NewStringUTF("FreeLook");
    if (uuid && name && !env->ExceptionCheck()) {
      profile = env->NewObject(gpCls, ctor, uuid, name);
      if (env->ExceptionCheck()) { env->ExceptionClear(); profile = nullptr; }
    } else {
      env->ExceptionClear();
    }
    if (uuid) env->DeleteLocalRef(uuid);
    if (name) env->DeleteLocalRef(name);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(gpCls);
  if (uuidCls) env->DeleteLocalRef(uuidCls);
  return profile;
}

static bool ResolveFreeLookFields(JNIEnv* env, jclass cls) {
  g_flPosX = FindField3(env, cls, "posX", "field_70165_t", "s", "D");
  g_flPosY = FindField3(env, cls, "posY", "field_70163_u", "t", "D");
  g_flPosZ = FindField3(env, cls, "posZ", "field_70161_v", "u", "D");
  g_flPrevX = FindField3(env, cls, "prevPosX", "field_70169_q", "p", "D");
  g_flPrevY = FindField3(env, cls, "prevPosY", "field_70167_r", "q", "D");
  g_flPrevZ = FindField3(env, cls, "prevPosZ", "field_70166_s", "r", "D");
  g_flLastX = FindField3(env, cls, "lastTickPosX", "field_70142_S", "P", "D");
  g_flLastY = FindField3(env, cls, "lastTickPosY", "field_70137_T", "Q", "D");
  g_flLastZ = FindField3(env, cls, "lastTickPosZ", "field_70136_U", "R", "D");
  g_flYaw = FindField3(env, cls, "rotationYaw", "field_70177_z", "y", "F");
  g_flPitch = FindField3(env, cls, "rotationPitch", "field_70125_A", "z", "F");
  g_flPrevYaw = FindField3(env, cls, "prevRotationYaw", "field_70126_B", "A", "F");
  g_flPrevPitch = FindField3(env, cls, "prevRotationPitch", "field_70127_C", "B", "F");
  return g_flPosX && g_flPosY && g_flPosZ && g_flPrevX && g_flPrevY && g_flPrevZ &&
         g_flYaw && g_flPitch && g_flPrevYaw && g_flPrevPitch;
}

static float EyeHeightOf(JNIEnv* env, jobject entity, jmethodID mid, float fallback) {
  if (!mid || !entity) return fallback;
  const jfloat v = env->CallFloatMethod(entity, mid);
  if (env->ExceptionCheck() || v <= 0.0f) { env->ExceptionClear(); return fallback; }
  return v;
}

static bool UpdateDummyTransform(JNIEnv* env, jobject player, float yaw, float pitch) {
  if (!g_flDummy || !g_flPosX || !g_flYaw || !g_flPitch) return false;
  double x = 0.0, y = 0.0, z = 0.0;
  float pyaw = 0.0f, ppitch = 0.0f;
  if (!GetLocalPlayer(x, y, z, pyaw, ppitch)) return false;
  const float playerEye = EyeHeightOf(env, player, g_flEyeHeight, 1.62f);
  const double dummyY = y + (double)playerEye - (double)g_flDummyEye;

  env->SetDoubleField(g_flDummy, g_flPosX, x);
  env->SetDoubleField(g_flDummy, g_flPosY, dummyY);
  env->SetDoubleField(g_flDummy, g_flPosZ, z);
  if (g_flPrevX) env->SetDoubleField(g_flDummy, g_flPrevX, x);
  if (g_flPrevY) env->SetDoubleField(g_flDummy, g_flPrevY, dummyY);
  if (g_flPrevZ) env->SetDoubleField(g_flDummy, g_flPrevZ, z);
  if (g_flLastX) env->SetDoubleField(g_flDummy, g_flLastX, x);
  if (g_flLastY) env->SetDoubleField(g_flDummy, g_flLastY, dummyY);
  if (g_flLastZ) env->SetDoubleField(g_flDummy, g_flLastZ, z);
  env->SetFloatField(g_flDummy, g_flYaw, yaw);
  env->SetFloatField(g_flDummy, g_flPitch, pitch);
  if (g_flPrevYaw) env->SetFloatField(g_flDummy, g_flPrevYaw, yaw);
  if (g_flPrevPitch) env->SetFloatField(g_flDummy, g_flPrevPitch, pitch);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  return true;
}

bool BeginFreeLookCamera() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;

  EndFreeLookCamera();
  g_flDummyEye = 1.62f;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !player || !world) {
    env->ExceptionClear();
    if (player) env->DeleteLocalRef(player);
    if (world) env->DeleteLocalRef(world);
    return false;
  }

  jclass entityCls = ResolveEntityClass(env, player);
  if (!entityCls) {
    env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
    return false;
  }
  const std::string entityName = ClassNameOf(env, entityCls);
  std::string slash = entityName;
  for (char& c : slash) if (c == '.') c = '/';
  if (slash.empty()) {
    env->DeleteLocalRef(entityCls);
    env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
    return false;
  }

  jclass mcCls = env->GetObjectClass(g_minecraft);
  const std::string setSig = "(L" + slash + ";)V";
  const std::string getSig = "()L" + slash + ";";
  if (!g_flSetView) {
    g_flSetView = MemberMethod(env, mcCls, "setRenderViewEntity", setSig.c_str());
    if (!g_flSetView) { env->ExceptionClear(); g_flSetView = MemberMethod(env, mcCls, "func_175607_a", setSig.c_str()); }
    if (!g_flSetView) { env->ExceptionClear(); g_flSetView = MemberMethod(env, mcCls, "a", setSig.c_str()); }
  }
  if (!g_flGetView) {
    g_flGetView = MemberMethod(env, mcCls, "getRenderViewEntity", getSig.c_str());
    if (!g_flGetView) { env->ExceptionClear(); g_flGetView = MemberMethod(env, mcCls, "func_175606_aa", getSig.c_str()); }
    if (!g_flGetView) { env->ExceptionClear(); g_flGetView = MemberMethod(env, mcCls, "ac", getSig.c_str()); }
  }
  if (!g_flSetView) {
    env->DeleteLocalRef(mcCls);
    env->DeleteLocalRef(entityCls);
    env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
    return false;
  }

  if (g_flGetView) {
    jobject cur = env->CallObjectMethod(g_minecraft, g_flGetView);
    if (env->ExceptionCheck()) { env->ExceptionClear(); cur = nullptr; }
    if (cur) {
      g_flSavedView = env->NewGlobalRef(cur);
      env->DeleteLocalRef(cur);
    }
  }

  jobject dummy = nullptr;
  // 1) EntityOtherPlayerMP: altura de ojos de jugador (1.62), sin efectos.
  jclass other = FindClassCached(env, "net/minecraft/client/entity/EntityOtherPlayerMP");
  if (!other) { env->ExceptionClear(); other = FindClassCached(env, "bex"); }
  if (other) {
    jobject profile = MakeGameProfile(env);
    jmethodID ctor = profile ? FindCtorArity(env, other, world, 2) : nullptr;
    if (ctor && profile) {
      dummy = env->NewObject(other, ctor, world, profile);
      if (env->ExceptionCheck()) { env->ExceptionClear(); dummy = nullptr; }
    }
    if (profile) env->DeleteLocalRef(profile);
    env->DeleteLocalRef(other);
  }
  // 2) EntityArmorStand: EntityLivingBase con altura de ojos valida.
  if (!dummy) {
    jclass stand = FindClassCached(env, "net/minecraft/entity/item/EntityArmorStand");
    if (!stand) { env->ExceptionClear(); stand = FindClassCached(env, "um"); }
    if (stand) {
      jmethodID ctor = FindCtorArity(env, stand, world, 4);
      if (ctor) {
        dummy = env->NewObject(stand, ctor, world, (jdouble)0.0, (jdouble)0.0, (jdouble)0.0);
        if (env->ExceptionCheck()) { env->ExceptionClear(); dummy = nullptr; }
      }
      env->DeleteLocalRef(stand);
    }
  }
  // 3) Entity base (ultimo recurso; altura de ojos 0, se compensa la camara).
  if (!dummy) {
    jmethodID ctor = FindCtorArity(env, entityCls, world, 1);
    if (ctor) {
      dummy = env->NewObject(entityCls, ctor, world);
      if (env->ExceptionCheck()) { env->ExceptionClear(); dummy = nullptr; }
    }
  }

  if (!dummy) {
    if (g_flSavedView) { env->DeleteGlobalRef(g_flSavedView); g_flSavedView = nullptr; }
    env->DeleteLocalRef(mcCls);
    env->DeleteLocalRef(entityCls);
    env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
    return false;
  }

  g_flDummy = env->NewGlobalRef(dummy);
  env->DeleteLocalRef(dummy);

  jclass dummyCls = env->GetObjectClass(g_flDummy);
  if (!dummyCls || !ResolveFreeLookFields(env, dummyCls)) {
    if (dummyCls) env->DeleteLocalRef(dummyCls);
    EndFreeLookCamera();
    env->DeleteLocalRef(mcCls);
    env->DeleteLocalRef(entityCls);
    env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
    return false;
  }
  if (!g_flEyeHeight) {
    // Resolver en la clase base Entity: el ID sirve para el dummy y para el
    // jugador (resolverlo en EntityArmorStand daba un ID de otra rama).
    g_flEyeHeight = FindMethod3(env, entityCls, "getEyeHeight", "func_70047_e", "aS", "()F");
  }
  g_flDummyEye = EyeHeightOf(env, g_flDummy, g_flEyeHeight, 0.0f);
  env->DeleteLocalRef(dummyCls);

  env->CallVoidMethod(g_minecraft, g_flSetView, g_flDummy);
  if (env->ExceptionCheck()) env->ExceptionClear();

  double px = 0.0, py = 0.0, pz = 0.0;
  float pyaw = 0.0f, ppitch = 0.0f;
  if (GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    UpdateDummyTransform(env, player, pyaw, ppitch);
  }

  env->DeleteLocalRef(mcCls);
  env->DeleteLocalRef(entityCls);
  env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return true;
}

bool UpdateFreeLookCamera(float yaw, float pitch) {
  if (!g_flDummy) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }

  bool ok = UpdateDummyTransform(env, player, yaw, pitch);
  if (g_flGetView) {
    jobject cur = env->CallObjectMethod(g_minecraft, g_flGetView);
    if (env->ExceptionCheck()) { env->ExceptionClear(); cur = nullptr; }
    if (!cur || !env->IsSameObject(cur, g_flDummy)) {
      env->CallVoidMethod(g_minecraft, g_flSetView, g_flDummy);
      if (env->ExceptionCheck()) env->ExceptionClear();
      ok = true;
    }
    if (cur) env->DeleteLocalRef(cur);
  }
  env->DeleteLocalRef(player);
  return ok;
}

void EndFreeLookCamera() {
  JNIEnv* env = Env();
  if (env && g_minecraft && g_flSetView) {
    jobject restore = g_flSavedView;
    if (!restore) {
      restore = env->GetObjectField(g_minecraft, g_fThePlayer);
    }
    if (restore) {
      env->CallVoidMethod(g_minecraft, g_flSetView, restore);
      if (env->ExceptionCheck()) env->ExceptionClear();
      if (restore != g_flSavedView) env->DeleteLocalRef(restore);
    }
  }
  if (env) {
    if (g_flDummy) { env->DeleteGlobalRef(g_flDummy); g_flDummy = nullptr; }
    if (g_flSavedView) { env->DeleteGlobalRef(g_flSavedView); g_flSavedView = nullptr; }
  } else {
    g_flDummy = nullptr;
    g_flSavedView = nullptr;
  }
  g_flDummyEye = 1.62f;
}

bool SetTimerSpeed(float speed) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID fTimer = MemberField(env, mcCls, g_isObfuscated ? "Y" : "timer", g_isObfuscated ? "Lavl;" : "Lnet/minecraft/util/Timer;");
  if (!fTimer) {
    env->ExceptionClear();
    env->DeleteLocalRef(mcCls);
    return false;
  }

  jobject timerObj = env->GetObjectField(g_minecraft, fTimer);
  if (env->ExceptionCheck() || !timerObj) {
    env->ExceptionClear();
    env->DeleteLocalRef(mcCls);
    return false;
  }

  jclass timerCls = env->GetObjectClass(timerObj);
  jfieldID fSpeed = MemberField(env, timerCls, g_isObfuscated ? "d" : "timerSpeed", "F");
  if (fSpeed) {
    env->SetFloatField(timerObj, fSpeed, speed);
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(timerCls);
  env->DeleteLocalRef(timerObj);
  env->DeleteLocalRef(mcCls);
  return true;
}

bool SetMotion(double mx, double my, double mz) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jfieldID fmx = FindField3(env, eClass, "motionX", "field_70159_w", "v", "D");
  jfieldID fmy = FindField3(env, eClass, "motionY", "field_70181_x", "w", "D");
  jfieldID fmz = FindField3(env, eClass, "motionZ", "field_70179_y", "x", "D");
  if (fmx && fmy && fmz) {
    env->SetDoubleField(player, fmx, mx);
    env->SetDoubleField(player, fmy, my);
    env->SetDoubleField(player, fmz, mz);
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return true;
}

bool GetMotion(double& mx, double& my, double& mz) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jfieldID fmx = FindField3(env, eClass, "motionX", "field_70159_w", "v", "D");
  jfieldID fmy = FindField3(env, eClass, "motionY", "field_70181_x", "w", "D");
  jfieldID fmz = FindField3(env, eClass, "motionZ", "field_70179_y", "x", "D");
  bool ok = false;
  if (fmx && fmy && fmz) {
    mx = env->GetDoubleField(player, fmx);
    my = env->GetDoubleField(player, fmy);
    mz = env->GetDoubleField(player, fmz);
    ok = true;
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return ok;
}

bool IsOnGround() {
  if (!g_resolved) return true;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return true;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return true; }
  jclass eClass = env->GetObjectClass(player);

  jfieldID fG = FindField3(env, eClass, "onGround", "field_70122_E", "C", "Z");
  bool og = true;
  if (fG) {
    og = env->GetBooleanField(player, fG) != 0;
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return og;
}

double GetFallDistance() {
  if (!g_resolved) return 0.0;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return 0.0;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return 0.0; }
  jclass eClass = env->GetObjectClass(player);

  jfieldID fFall = FindField3(env, eClass, "fallDistance", "field_70073_R", "O", "F");
  float fall = 0.0f;
  if (fFall) {
    fall = env->GetFloatField(player, fFall);
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return (double)fall;
}

bool IsSprinting() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jmethodID mSprint = FindMethod3(env, eClass, "isSprinting", "func_70051_ag", "ax", "()Z");
  bool sp = false;
  if (mSprint) {
    sp = env->CallBooleanMethod(player, mSprint) != 0;
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return sp;
}

bool SetSprinting(bool sprint) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jmethodID mSprint = FindMethod3(env, eClass, "setSprinting", "func_70031_b", "d", "(Z)V");
  if (mSprint) {
    env->CallVoidMethod(player, mSprint, (jboolean)sprint);
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return true;
}

bool IsSneaking() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jmethodID mSneak = FindMethod3(env, eClass, "isSneaking", "func_70093_af", "aw", "()Z");
  bool sn = false;
  if (mSneak) {
    sn = env->CallBooleanMethod(player, mSneak) != 0;
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return sn;
}

bool SetSneaking(bool sneak) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eClass = env->GetObjectClass(player);

  jmethodID mSneak = MemberMethod(env, eClass, g_isObfuscated ? "c" : "setSneaking", "(Z)V");
  if (mSneak) {
    env->CallVoidMethod(player, mSneak, (jboolean)sneak);
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(eClass);
  env->DeleteLocalRef(player);
  return true;
}

int GetCurrentItemIndex() {
  if (!g_resolved) return 0;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return 0;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return 0; }
  jclass pClass = env->GetObjectClass(player);

  jfieldID fInv = MemberField(env, pClass, g_isObfuscated ? "bi" : "inventory", g_isObfuscated ? "Lwm;" : "Lnet/minecraft/entity/player/InventoryPlayer;");
  int slot = 0;
  if (fInv) {
    jobject inv = env->GetObjectField(player, fInv);
    if (inv) {
      jclass invCls = env->GetObjectClass(inv);
      jfieldID fSlot = MemberField(env, invCls, g_isObfuscated ? "c" : "currentItem", "I");
      if (fSlot) {
        slot = env->GetIntField(inv, fSlot);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(invCls);
      env->DeleteLocalRef(inv);
    }
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);
  return slot;
}

bool SetCurrentItemIndex(int slot) {
  if (!g_resolved || slot < 0 || slot > 8) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pClass = env->GetObjectClass(player);

  jfieldID fInv = MemberField(env, pClass, g_isObfuscated ? "bi" : "inventory", g_isObfuscated ? "Lwm;" : "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (fInv) {
    jobject inv = env->GetObjectField(player, fInv);
    if (inv) {
      jclass invCls = env->GetObjectClass(inv);
      jfieldID fSlot = MemberField(env, invCls, g_isObfuscated ? "c" : "currentItem", "I");
      if (fSlot) {
        env->SetIntField(inv, fSlot, slot);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(invCls);
      env->DeleteLocalRef(inv);
    }
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);

  // Hacerlo visible al servidor: el cambio por campo solo NO envia C09 (lo
  // envia el manejador de teclas vanilla). Sin este paquete el servidor
  // resolveria con el arma anterior (AttributeSwap/AutoBurn/AutoBlock...).
  {
    LocalFrame frame(env, 32);
    if (frame.ok) SendHeldChange(slot);
  }
  return true;
}

bool SwingItem() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pClass = env->GetObjectClass(player);

  jmethodID mSwing = MemberMethod(env, pClass, g_isObfuscated ? "bw" : "swingItem", "()V");
  if (!mSwing) {
    env->ExceptionClear();
    mSwing = MemberMethod(env, pClass, "bv", "()V");
  }
  if (mSwing) {
    env->CallVoidMethod(player, mSwing);
  } else {
    env->ExceptionClear();
  }

  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);
  return true;
}

// Swing SOLO del cliente: ejecuta la implementacion base (EntityLivingBase,
// llamada NO virtual) para animar el brazo SIN enviar el C0A (Animation).
//
// Por que existe (2026-09-23, alerta real de Grim "failed Post animation v1.8"):
// EntityPlayerSP SOBRESCRIBE swingItem() para mandar el C0APacketAnimation en el
// acto, asi que cualquier modulo que llamara a JNI::SwingItem() desde su hilo
// enviaba un paquete de ACCION en un punto aleatorio del tick. El check "Post"
// de Grim ordena las acciones respecto al packet de tick: si un action llega
// DESPUES del flying y antes de la transaccion (algo que el cliente vanilla no
// produce) lo marca, y nombra el primer paquete de la cola => "animation v1.8".
// Para los swings COSMETICOS (golpe cancelado, "swing visual", particulas) no
// hace falta paquete: con la animacion local basta y el servidor no ve nada
// fuera de orden. La implementacion base ya comprueba `worldObj instanceof
// WorldServer` antes de emitir, asi que en el cliente no manda nada.
bool SwingItemVisual() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }

  jclass base = CachedClass(env, "net/minecraft/entity/EntityLivingBase");
  jmethodID mSwing = base ? MemberMethod(env, base, "swingItem", "()V") : nullptr;
  if (base && !mSwing) {
    env->ExceptionClear();
    mSwing = MemberMethod(env, base, "func_71038_i", "()V");
  }
  bool ok = false;
  if (base && mSwing) {
    env->CallNonvirtualVoidMethod(player, base, mSwing);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  // Si la llamada base no resuelve, se mantiene el comportamiento antiguo
  // (swing con paquete): mejor un paquete de mas que perder la animacion.
  if (!ok) ok = SwingItem();

  env->DeleteLocalRef(player);
  return ok;
}

bool IsHoldingWeapon() {
  bool weapon = false, tool = false, block = false;
  GetHeldKind(weapon, tool, block);
  // Fallback historico: si el item no se pudo identificar se asume arma para
  // no desactivar los modulos que dependen de este chequeo.
  if (!weapon && !tool && !block) {
    if (!g_resolved) return true;
    return true;
  }
  return weapon;
}

bool IsHoldingBlock() {
  bool weapon = false, tool = false, block = false;
  GetHeldKind(weapon, tool, block);
  if (!weapon && !tool && !block) return true; // fallback historico
  return block;
}

bool IsHoldingTool() {
  bool weapon = false, tool = false, block = false;
  GetHeldKind(weapon, tool, block);
  if (!weapon && !tool && !block) return true; // fallback historico
  return tool;
}

// ===========================================================================
//  LECTURAS BEST-EFFORT POR REFLEXION (nombre del jugador y ping)
// ---------------------------------------------------------------------------
// Los nombres de metodos cambian segun el jar: MCP usa nombres humanos
// ("getName"), SRG usa "func_70005_c_" y vanilla usa nombres cortos. Adivinar
// DESCRIPTORES es inviable en ofuscado (llevan nombres de clase cortos), asi
// que aqui se busca por java.lang.reflect: nombre + numero de parametros. Si
// una version no expone el metodo, se devuelve "" / -1 y la interfaz lo muestra
// como desconocido: NUNCA se inventa un valor.
//
// Solo se prueban nombres de la lista: nada de candidatos genericos (una letra
// suelta podria coincidir con un metodo con efectos secundarios, como enviar un
// paquete).
// ===========================================================================
static jclass LocalClass(JNIEnv* env, const char* name) {
  jclass c = env->FindClass(name);
  if (!c) env->ExceptionClear();
  return c;
}

// obj.getClass() como referencia local (o nullptr).
static jclass ClassOf(JNIEnv* env, jobject obj) {
  if (!obj) return nullptr;
  jclass objectClass = LocalClass(env, "java/lang/Object");
  if (!objectClass) return nullptr;
  jmethodID getClass = MemberMethod(env, objectClass, "getClass", "()Ljava/lang/Class;");
  jclass cls = getClass ? (jclass)env->CallObjectMethod(obj, getClass) : nullptr;
  if (env->ExceptionCheck()) { env->ExceptionClear(); cls = nullptr; }
  env->DeleteLocalRef(objectClass);
  return cls;
}

// Valor de un campo buscado por nombre (sirve para publicos y privados).
static jobject FieldValue(JNIEnv* env, jobject obj, const char* const* names, int count) {
  jclass cls = ClassOf(env, obj);
  if (!cls) return nullptr;
  jclass fieldClass = LocalClass(env, "java/lang/reflect/Field");
  jmethodID get = fieldClass
      ? MemberMethod(env, fieldClass, "get", "(Ljava/lang/Object;)Ljava/lang/Object;") : nullptr;
  jmethodID find = MemberMethod(env, cls, "getDeclaredField",
                                    "(Ljava/lang/String;)Ljava/lang/reflect/Field;");
  if (!find) env->ExceptionClear();
  jobject result = nullptr;
  for (int i = 0; i < count && !result && find && get; ++i) {
    jstring name = env->NewStringUTF(names[i]);
    jobject field = env->CallObjectMethod(cls, find, name);
    env->DeleteLocalRef(name);
    if (env->ExceptionCheck()) { env->ExceptionClear(); field = nullptr; }
    if (!field) continue;
    // setAccessible(true): campos privados o de clases package-private
    // (mappings ofuscados): sin esto Field.get lanza IllegalAccessException.
    jmethodID setAcc = MemberMethod(env, fieldClass, "setAccessible", "(Z)V");
    if (setAcc) {
      env->CallVoidMethod(field, setAcc, (jboolean)true);
      if (env->ExceptionCheck()) env->ExceptionClear();
    }
    result = env->CallObjectMethod(field, get, obj);
    if (env->ExceptionCheck()) { env->ExceptionClear(); result = nullptr; }
    env->DeleteLocalRef(field);
  }
  if (fieldClass) env->DeleteLocalRef(fieldClass);
  env->DeleteLocalRef(cls);
  return result;
}

// Invoca un metodo buscado por nombre y numero de parametros (0 o 1).
static jobject CallByName(JNIEnv* env, jobject obj, const char* const* names, int count,
                          jobject arg) {
  jclass cls = ClassOf(env, obj);
  if (!cls) return nullptr;
  jclass methodClass = LocalClass(env, "java/lang/reflect/Method");
  jclass objectClass = LocalClass(env, "java/lang/Object");
  const int wantParams = arg ? 1 : 0;

  jmethodID listMethods = MemberMethod(env, cls, "getMethods", "()[Ljava/lang/reflect/Method;");
  jmethodID methodName = methodClass
      ? MemberMethod(env, methodClass, "getName", "()Ljava/lang/String;") : nullptr;
  jmethodID paramCount = methodClass
      ? MemberMethod(env, methodClass, "getParameterCount", "()I") : nullptr;
  jmethodID invoke = methodClass
      ? MemberMethod(env, methodClass, "invoke",
                         "(Ljava/lang/Object;[Ljava/lang/Object;)Ljava/lang/Object;") : nullptr;

  jobject result = nullptr;
  if (listMethods && methodName && paramCount && invoke && objectClass) {
    jobjectArray methods = (jobjectArray)env->CallObjectMethod(cls, listMethods);
    if (env->ExceptionCheck()) { env->ExceptionClear(); methods = nullptr; }
    const jsize total = methods ? env->GetArrayLength(methods) : 0;
    for (jsize i = 0; i < total && !result; ++i) {
      jobject method = env->GetObjectArrayElement(methods, i);
      if (!method) continue;

      const jint params = env->CallIntMethod(method, paramCount);
      if (env->ExceptionCheck() || params != wantParams) {
        env->ExceptionClear();
        env->DeleteLocalRef(method);
        continue;
      }
      jstring jname = (jstring)env->CallObjectMethod(method, methodName);
      if (env->ExceptionCheck()) { env->ExceptionClear(); jname = nullptr; }
      bool match = false;
      if (jname) {
        const char* utf = env->GetStringUTFChars(jname, nullptr);
        if (utf) {
          for (int k = 0; k < count && !match; ++k) match = (strcmp(utf, names[k]) == 0);
          env->ReleaseStringUTFChars(jname, utf);
        }
        env->DeleteLocalRef(jname);
      }
      if (!match) { env->DeleteLocalRef(method); continue; }

      // setAccessible(true): las clases del juego suelen ser package-private
      // (mappings ofuscados): sin esto, Method.invoke lanza
      // IllegalAccessException y la lectura devuelve null (era el fallo del
      // ping: getResponseTime via reflexion siempre fallaba).
      jmethodID setAcc = MemberMethod(env, methodClass, "setAccessible", "(Z)V");
      if (setAcc) {
        env->CallVoidMethod(method, setAcc, (jboolean)true);
        if (env->ExceptionCheck()) env->ExceptionClear();
      }
      jobjectArray args = env->NewObjectArray(wantParams, objectClass, arg);
      result = env->CallObjectMethod(method, invoke, obj, args);
      if (env->ExceptionCheck()) { env->ExceptionClear(); result = nullptr; }
      env->DeleteLocalRef(args);
      env->DeleteLocalRef(method);
    }
    if (methods) env->DeleteLocalRef(methods);
  }

  if (objectClass) env->DeleteLocalRef(objectClass);
  if (methodClass) env->DeleteLocalRef(methodClass);
  env->DeleteLocalRef(cls);
  return result;
}

// Nombres que puede tener cada paso segun el tipo de jar.
static const char* const kPlayerNameMethods[] = {
  "getName", "func_70005_c_", "getCommandSenderName", "e_", "h_", "d_",
};
static const char* const kUuidMethods[] = {
  "getUniqueID", "func_110124_au",
};
static const char* const kSendQueueFields[] = {
  "sendQueue", "field_71174_a",
};
static const char* const kGetPlayerInfoMethods[] = {
  "getPlayerInfo", "func_175102_a",
};
static const char* const kResponseTimeMethods[] = {
  "getResponseTime", "func_178853_c",
};
// Campo directo (fallback): responseTime (MCP) / field_178870_a (SRG 1.8.9).
static const char* const kResponseTimeFields[] = {
  "responseTime", "field_178870_a",
};
std::string GetLocalPlayerName() {
  if (!g_resolved || !g_fThePlayer) return {};
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return {};
  if (env->PushLocalFrame(64) != 0) return {};

  std::string out;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (player && !env->ExceptionCheck()) {
    jobject value = CallByName(env, player, kPlayerNameMethods, 6, nullptr);
    jclass stringClass = LocalClass(env, "java/lang/String");
    if (value && stringClass && env->IsInstanceOf(value, stringClass)) {
      const char* utf = env->GetStringUTFChars((jstring)value, nullptr);
      if (utf) {
        const std::string candidate(utf);
        // Validacion: 1-16 caracteres (limite de Minecraft) y sin espacios ni
        // caracteres de control, para no aceptar cualquier texto.
        bool valid = !candidate.empty() && candidate.size() <= 16;
        for (unsigned char c : candidate) {
          if (c < 0x20 || c == ' ') valid = false;
        }
        if (valid) out = candidate;
        env->ReleaseStringUTFChars((jstring)value, utf);
      }
    }
    if (stringClass) env->DeleteLocalRef(stringClass);
  } else {
    env->ExceptionClear();
  }
  env->PopLocalFrame(nullptr);
  return out;
}

int GetPingMs() {
  if (!g_resolved || !g_fThePlayer) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  if (env->PushLocalFrame(128) != 0) return -1;

  int ms = -1;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (player && !env->ExceptionCheck()) {
    // thePlayer.sendQueue -> NetHandlerPlayClient
    jobject netHandler = FieldValue(env, player, kSendQueueFields, 2);
    if (netHandler) {
      // getPlayerInfo(UUID) es la firma de 1.8-1.12; si no resuelve se prueba
      // con el nombre (1.12+ tambien admite String).
      jobject info = nullptr;
      jobject uuid = CallByName(env, player, kUuidMethods, 2, nullptr);
      if (uuid) info = CallByName(env, netHandler, kGetPlayerInfoMethods, 2, uuid);
      if (!info) {
        jobject name = CallByName(env, player, kPlayerNameMethods, 6, nullptr);
        jclass stringClass = LocalClass(env, "java/lang/String");
        const bool isString = name && stringClass && env->IsInstanceOf(name, stringClass);
        if (stringClass) env->DeleteLocalRef(stringClass);
        if (isString) info = CallByName(env, netHandler, kGetPlayerInfoMethods, 2, name);
      }
      if (info) {
        jobject value = CallByName(env, info, kResponseTimeMethods, 2, nullptr);
        jclass integerClass = LocalClass(env, "java/lang/Integer");
        jmethodID intValue = integerClass
            ? MemberMethod(env, integerClass, "intValue", "()I") : nullptr;
        if (value && intValue) {
          const jint v = env->CallIntMethod(value, intValue);
          if (env->ExceptionCheck()) {
            env->ExceptionClear();
          } else if (v >= 0 && v <= 2000) {
            ms = (int)v;
          }
        }
        if (integerClass) env->DeleteLocalRef(integerClass);
        // Fallback: si el metodo no resolvio (mappings raros), leer el CAMPO
        // responseTime directo del NetworkPlayerInfo (con setAccessible).
        if (ms < 0) {
          jobject fv = FieldValue(env, info, kResponseTimeFields, 2);
          jclass ic2 = LocalClass(env, "java/lang/Integer");
          jmethodID iv2 = ic2 ? MemberMethod(env, ic2, "intValue", "()I") : nullptr;
          if (fv && iv2) {
            const jint v = env->CallIntMethod(fv, iv2);
            if (env->ExceptionCheck()) {
              env->ExceptionClear();
            } else if (v >= 0 && v <= 2000) {
              ms = (int)v;
            }
          }
          if (ic2) env->DeleteLocalRef(ic2);
        }
      }
    }
  } else {
    env->ExceptionClear();
  }
  env->PopLocalFrame(nullptr);
  return ms;
}

// ===========================================================================
//  COMBATE DIRECTO (Forge/MCP: clases deobfuscadas; en vanilla ofuscado las
//  funciones devuelven false sin tocar nada). Todo es best-effort y null-safe.
// ===========================================================================

// Clases MCP cacheadas como global refs (FindClass por tick seria muy caro).
static jobject g_gameLoader = nullptr; // global ref al ClassLoader del juego

// Descubre el ClassLoader del juego via el hilo "Client thread" (nombre
// estable del hilo principal de Minecraft). Los hilos nativos adjuntados
// ven el system loader: con el cargarian duplicados sin inicializar.
static jobject FindGameLoader(JNIEnv* env) {
  jclass tCls = env->FindClass("java/lang/Thread");
  if (!tCls) { env->ExceptionClear(); return nullptr; }
  jmethodID mActive = StaticMethod(env, tCls, "activeCount", "()I");
  jmethodID mEnum = StaticMethod(env, tCls, "enumerate", "([Ljava/lang/Thread;)I");
  jmethodID mName = MemberMethod(env, tCls, "getName", "()Ljava/lang/String;");
  jmethodID mLoader = MemberMethod(env, tCls, "getContextClassLoader", "()Ljava/lang/ClassLoader;");
  jobject found = nullptr;
  if (mActive && mEnum && mName && mLoader) {
    const jint n = env->CallStaticIntMethod(tCls, mActive);
    if (!env->ExceptionCheck() && n > 0 && n < 4096) {
      jobjectArray arr = env->NewObjectArray(n * 2, tCls, nullptr);
      if (arr && !env->ExceptionCheck()) {
        const jint got = env->CallStaticIntMethod(tCls, mEnum, arr);
        if (!env->ExceptionCheck()) {
          jobject fallback = nullptr;
          for (jint i = 0; i < got && !found; ++i) {
            jobject th = env->GetObjectArrayElement(arr, i);
            if (!th || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jstring js = (jstring)env->CallObjectMethod(th, mName);
            std::string nm = (js && !env->ExceptionCheck()) ? JStr(env, js) : "";
            if (js) env->DeleteLocalRef(js);
            else env->ExceptionClear();
            jobject ldr = env->CallObjectMethod(th, mLoader);
            if (env->ExceptionCheck()) { env->ExceptionClear(); ldr = nullptr; }
            if (ldr) {
              if (nm == "Client thread" || nm == "main") {
                found = ldr; ldr = nullptr;
              } else if (!fallback) {
                fallback = ldr; ldr = nullptr;
              }
            }
            if (ldr) env->DeleteLocalRef(ldr);
            env->DeleteLocalRef(th);
          }
          if (!found) found = fallback;
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(arr);
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(tCls);
  if (!found) return nullptr;
  jobject global = env->NewGlobalRef(found);
  env->DeleteLocalRef(found);
  return global;
}

jobject GameLoader() {
  if (g_gameLoader) return g_gameLoader;
  JNIEnv* env = Env();
  if (!env) return nullptr;
  g_gameLoader = FindGameLoader(env);
  return g_gameLoader;
}

static jclass CachedClass(JNIEnv* env, const char* name) {
  static std::map<std::string, jclass> cache;
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  auto it = cache.find(name);
  if (it != cache.end()) return it->second;
  jclass local = env->FindClass(name);
  if (local) env->ExceptionClear();
  // Fallback: el ClassLoader del juego (hilos nativos ven el system loader
  // y cargan DUPLICADOS sin inicializar: sus estaticos son null).
  if (!local) {
    env->ExceptionClear();
    extern jobject GameLoader();
    jobject loader = GameLoader();
    if (loader) {
      jclass cCls = env->FindClass("java/lang/Class");
      jmethodID mFor = cCls ? StaticMethod(env, cCls, "forName",
          "(Ljava/lang/String;ZLjava/lang/ClassLoader;)Ljava/lang/Class;") : nullptr;
      if (mFor) {
        jstring js = env->NewStringUTF(name);
        if (js) {
          std::string dotted = name;
          for (auto& c : dotted) if (c == '/') c = '.';
          env->DeleteLocalRef(js);
          js = env->NewStringUTF(dotted.c_str());
          jobject cls = env->CallStaticObjectMethod(cCls, mFor, js, (jboolean)false, loader);
          if (!env->ExceptionCheck() && cls) local = (jclass)cls;
          else { env->ExceptionClear(); if (cls) env->DeleteLocalRef(cls); }
          env->DeleteLocalRef(js);
        }
      } else {
        env->ExceptionClear();
      }
      if (cCls) env->DeleteLocalRef(cCls);
    }
  }
  if (!local) { env->ExceptionClear(); return nullptr; }
  jclass global = (jclass)env->NewGlobalRef(local);
  env->DeleteLocalRef(local);
  if (!global) return nullptr;
  cache[name] = global;
  return global;
}

static bool IsInstance(JNIEnv* env, jobject obj, const char* className) {
  jclass cls = CachedClass(env, className);
  if (!cls) return false;
  return env->IsInstanceOf(obj, cls) != 0;
}

// Posicion de cualquier Entity (MCP + obf 1.8 s/t/u).
static bool EntPos(JNIEnv* env, jobject e, double& x, double& y, double& z) {
  jclass c = env->GetObjectClass(e);
  // MCP (dev) -> SRG (Forge/Lunar+Forge) -> notch (vanilla 1.8.9 obf).
  jfieldID fx = FindField3(env, c, "posX", "field_70165_t", "s", "D");
  jfieldID fy = FindField3(env, c, "posY", "field_70163_u", "t", "D");
  jfieldID fz = FindField3(env, c, "posZ", "field_70161_v", "u", "D");
  bool ok = false;
  if (fx && fy && fz) {
    x = env->GetDoubleField(e, fx);
    y = env->GetDoubleField(e, fy);
    z = env->GetDoubleField(e, fz);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return ok;
}

// ---------------------------------------------------------------------------
//  Textura de SKIN del jugador (la usa el Chams con modelo real)
// ---------------------------------------------------------------------------
// Cadena 1.8: AbstractClientPlayer.getLocationSkin() [func_110306_p]
//   -> Minecraft.getTextureManager() [func_110434_K]
//   -> TextureManager.getTexture(ResourceLocation) [func_110581_b]
//   -> ITextureObject.getGlTextureId() [func_110467_e]
// Devuelve el id GL de la textura, o 0 si algo no resuelve (el Chams cae
// entonces a color plano, nunca rompe).
static int PlayerSkinTexture(JNIEnv* env, jobject player) {
  if (!env || !player || !g_minecraft) return 0;
  int tex = 0;
  jclass clsP = env->GetObjectClass(player);
  if (!clsP) { env->ExceptionClear(); return 0; }
  jmethodID mSkin = MemberMethod(env, clsP, "getLocationSkin",
                                     "()Lnet/minecraft/util/ResourceLocation;");
  if (!mSkin) {
    env->ExceptionClear();
    mSkin = MemberMethod(env, clsP, "func_110306_p", "()Lnet/minecraft/util/ResourceLocation;");
  }
  env->DeleteLocalRef(clsP);
  if (!mSkin) { env->ExceptionClear(); return 0; }
  jobject loc = env->CallObjectMethod(player, mSkin);
  if (env->ExceptionCheck() || !loc) { env->ExceptionClear(); return 0; }
  jclass clsMc = env->GetObjectClass(g_minecraft);
  jmethodID mMgr = clsMc ? MemberMethod(env, 
      clsMc, "getTextureManager", "()Lnet/minecraft/client/renderer/texture/TextureManager;") : nullptr;
  if (!mMgr) {
    env->ExceptionClear();
    mMgr = clsMc ? MemberMethod(env, 
        clsMc, "func_110434_K", "()Lnet/minecraft/client/renderer/texture/TextureManager;") : nullptr;
  }
  if (clsMc) env->DeleteLocalRef(clsMc);
  jobject mgr = mMgr ? env->CallObjectMethod(g_minecraft, mMgr) : nullptr;
  if (env->ExceptionCheck() || !mgr) {
    env->ExceptionClear();
    env->DeleteLocalRef(loc);
    return 0;
  }
  jclass clsTm = env->GetObjectClass(mgr);
  jmethodID mGet = clsTm ? MemberMethod(env, 
      clsTm, "getTexture",
      "(Lnet/minecraft/util/ResourceLocation;)Lnet/minecraft/client/renderer/texture/ITextureObject;") : nullptr;
  if (!mGet) {
    env->ExceptionClear();
    mGet = clsTm ? MemberMethod(env, 
        clsTm, "func_110581_b",
        "(Lnet/minecraft/util/ResourceLocation;)Lnet/minecraft/client/renderer/texture/ITextureObject;") : nullptr;
  }
  if (clsTm) env->DeleteLocalRef(clsTm);
  jobject texObj = mGet ? env->CallObjectMethod(mgr, mGet, loc) : nullptr;
  if (env->ExceptionCheck() || !texObj) {
    env->ExceptionClear();
    env->DeleteLocalRef(mgr);
    env->DeleteLocalRef(loc);
    return 0;
  }
  jclass clsTex = env->GetObjectClass(texObj);
  jmethodID mId = clsTex ? MemberMethod(env, clsTex, "getGlTextureId", "()I") : nullptr;
  if (!mId) {
    env->ExceptionClear();
    mId = clsTex ? MemberMethod(env, clsTex, "func_110467_e", "()I") : nullptr;
  }
  if (clsTex) env->DeleteLocalRef(clsTex);
  if (mId) {
    tex = env->CallIntMethod(texObj, mId);
    if (env->ExceptionCheck()) { env->ExceptionClear(); tex = 0; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(texObj);
  env->DeleteLocalRef(mgr);
  env->DeleteLocalRef(loc);
  return tex;
}

// ---------------------------------------------------------------------------
//  Posicion INTERPOLADA de una entidad (lo que dibuja el juego en el frame)
// ---------------------------------------------------------------------------
// (2026-09-23) El juego renderiza las entidades en
//     lastTickPos + (pos - lastTickPos) * partialTicks
// El ESP/NameTags/Tracers leian solo `posX/Y/Z`, o sea la posicion del ULTIMO
// TICK: a 20 tps con 100+ FPS eso va un tick por detras y avanza a saltos de
// 1/20 s. De ahi la sensacion de que las cajas "no cuadran" con el modelo: la
// caja esta donde el jugador ESTABA, no donde se dibuja. Aqui se replica la
// interpolacion del juego (misma formula que usa RenderManager.renderEntityStatic).
// Devuelve false si no hay campos de lastTick (jars raros) — el llamante usa la
// posicion cruda.
static bool EntLastPos(JNIEnv* env, jobject e, double& x, double& y, double& z) {
  if (!e) return false;
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return false; }
  jfieldID fx = MemberField(env, c, "lastTickPosX", "D");
  if (!fx) { env->ExceptionClear(); fx = MemberField(env, c, "field_70142_S", "D"); }
  jfieldID fy = MemberField(env, c, "lastTickPosY", "D");
  if (!fy) { env->ExceptionClear(); fy = MemberField(env, c, "field_70137_T", "D"); }
  jfieldID fz = MemberField(env, c, "lastTickPosZ", "D");
  if (!fz) { env->ExceptionClear(); fz = MemberField(env, c, "field_70136_U", "D"); }
  bool ok = false;
  if (fx && fy && fz) {
    x = env->GetDoubleField(e, fx);
    y = env->GetDoubleField(e, fy);
    z = env->GetDoubleField(e, fz);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return ok;
}

// hurtTime de cualquier entidad viva (MCP + obf au/av conocidos).
static bool EntHurt(JNIEnv* env, jobject e, int& hurt) {
  jclass c = env->GetObjectClass(e);
  jfieldID f = MemberField(env, c, "hurtTime", "I");
  if (!f) { env->ExceptionClear(); f = MemberField(env, c, "au", "I"); }
  if (!f) { env->ExceptionClear(); f = MemberField(env, c, "av", "I"); }
  bool ok = false;
  if (f) {
    hurt = env->GetIntField(e, f);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return ok;
}

// Vida actual (20.0 si no se puede leer: fail-open para ordenar).
static float EntHealth(JNIEnv* env, jobject e) {
  jclass c = env->GetObjectClass(e);
  jmethodID m = MemberMethod(env, c, "getHealth", "()F");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_110143_aJ", "()F"); }
  float hp = 20.0f;
  if (m) {
    hp = env->CallFloatMethod(e, m);
    if (env->ExceptionCheck()) { env->ExceptionClear(); hp = 20.0f; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return hp;
}

static bool EntDead(JNIEnv* env, jobject e) {
  jclass c = env->GetObjectClass(e);
  jfieldID f = MemberField(env, c, "isDead", "Z");
  if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70128_L", "Z"); }
  bool dead = false;
  if (f) {
    dead = env->GetBooleanField(e, f) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); dead = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return dead;
}

static bool EntInvisible(JNIEnv* env, jobject e) {
  jclass c = env->GetObjectClass(e);
  jmethodID m = MemberMethod(env, c, "isInvisible", "()Z");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_82150_aj", "()Z"); }
  bool inv = false;
  if (m) {
    inv = env->CallBooleanMethod(e, m) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); inv = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return inv;
}

// PlayerControllerMP del cliente (MCP + SRG; sin intento obf).
static jobject PlayerControllerObj(JNIEnv* env) {
  if (!g_minecraft) return nullptr;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID f = MemberField(env, mcCls, "playerController",
                               "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
  if (!f) {
    env->ExceptionClear();
    f = MemberField(env, mcCls, "field_71442_b",
                        "Lnet/minecraft/client/multiplayer/PlayerControllerMP;");
  }
  jobject pc = nullptr;
  if (f) {
    pc = env->GetObjectField(g_minecraft, f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); pc = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return pc;
}

static bool CallAttackEntity(JNIEnv* env, jobject player, jobject target) {
  jobject pc = PlayerControllerObj(env);
  if (!pc) return false;
  jclass pcCls = env->GetObjectClass(pc);
  static const char* kDesc =
      "(Lnet/minecraft/entity/player/EntityPlayer;Lnet/minecraft/entity/Entity;)V";
  jmethodID m = MemberMethod(env, pcCls, "attackEntity", kDesc);
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, pcCls, "func_78764_a", kDesc); }
  bool ok = false;
  if (m) {
    env->CallVoidMethod(pc, m, player, target);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pcCls);
  env->DeleteLocalRef(pc);
  return ok;
}

// Lista de entidades cargadas del mundo (MCP + SRG).
static jobject LoadedEntities(JNIEnv* env, jobject world) {
  jclass wCls = env->GetObjectClass(world);
  jfieldID f = MemberField(env, wCls, "loadedEntityList", "Ljava/util/List;");
  if (!f) {
    env->ExceptionClear();
    f = MemberField(env, wCls, "field_72996_f", "Ljava/util/List;");
  }
  jobject list = nullptr;
  if (f) {
    list = env->GetObjectField(world, f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); list = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(wCls);
  return list;
}

// Mismo equipo de scoreboard (best-effort, fail-open: sin datos = no amigos).
// Nombre CRUDO del jugador (GameProfile.getName) para el scoreboard: getName()
// devuelve el nombre con formato de equipo en muchos servidores y rompia la
// busqueda de equipo. El llamante libera el jstring (puede ser nullptr).
static jstring RawPlayerName(JNIEnv* env, jobject obj) {
  if (!obj) return nullptr;
  jclass c = env->GetObjectClass(obj);
  if (!c) { env->ExceptionClear(); return nullptr; }
  jmethodID mProf = MemberMethod(env, c, "getGameProfile",
                                     "()Lcom/mojang/authlib/GameProfile;");
  if (!mProf) {
    env->ExceptionClear();
    mProf = MemberMethod(env, c, "func_146103_bH", "()Lcom/mojang/authlib/GameProfile;");
  }
  jobject prof = mProf ? env->CallObjectMethod(obj, mProf) : nullptr;
  if (env->ExceptionCheck()) { env->ExceptionClear(); prof = nullptr; }
  jstring out = nullptr;
  if (prof) {
    jclass pCls = env->GetObjectClass(prof);
    jmethodID mName = pCls ? MemberMethod(env, pCls, "getName", "()Ljava/lang/String;") : nullptr;
    if (mName) {
      jobject nm = env->CallObjectMethod(prof, mName);
      if (!env->ExceptionCheck() && nm) out = (jstring)nm;
      else env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    if (pCls) env->DeleteLocalRef(pCls);
    env->DeleteLocalRef(prof);
  }
  env->DeleteLocalRef(c);
  if (!out) {
    jstring alt = (jstring)CallByName(env, obj, kPlayerNameMethods, 6, nullptr);
    if (env->ExceptionCheck()) { env->ExceptionClear(); alt = nullptr; }
    return alt;
  }
  return out;
}

// Ultimo codigo de color del prefijo de equipo ("§x"); "" si no hay.
static std::string EffectiveColor(const std::string& s) {
  std::string last;
  for (size_t i = 0; i + 1 < s.size(); ++i) {
    const unsigned char c = (unsigned char)s[i];
    const unsigned char n = (unsigned char)s[i + 1];
    if (c == 0xC2 && i + 2 < s.size() && (unsigned char)s[i + 2] == 0xA7) {
      last = std::string("§") + s[i + 2];
      i += 2;
    } else if (s[i] == '&') {
      last = std::string("§") + s[i + 1];
      ++i;
    } else if (c == 0xA7) {
      last = std::string("§") + (char)n;
      ++i;
    }
  }
  return last;
}

// Colores neutros: sin color, blanco, gris, gris oscuro y reset.
static bool IsNeutralColor(const std::string& c) {
  if (c.empty()) return true;
  const char code = (c.size() >= 2) ? c[1] : '\0';
  switch (code) {
    case 'f': case 'F': case '7': case '8': case 'r': case 'R': case '\0':
      return true;
    default:
      return false;
  }
}

// Arma de mano ESTRICTA (spec JAR: holdingWeapon() = ItemSword o ItemAxe). A
// diferencia de IsHoldingWeapon() no hace fallback a true: sin item, o con un
// item no clasificable, devuelve false; asi "Weapon only" filtra de verdad.
static jobject EquippedStack(JNIEnv* env, jobject player);
bool IsHoldingSwordAxe() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject stack = EquippedStack(env, player);
  bool ok = false;
  if (stack) {
    jclass sCls = env->GetObjectClass(stack);
    jmethodID mItem = MemberMethod(env, sCls, "getItem", "()Lnet/minecraft/item/Item;");
    if (!mItem) {
      env->ExceptionClear();
      mItem = MemberMethod(env, sCls, "func_77973_b", "()Lnet/minecraft/item/Item;");
    }
    jobject item = mItem ? env->CallObjectMethod(stack, mItem) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
    if (item) {
      jclass sword = CachedClass(env, "net/minecraft/item/ItemSword");
      jclass axe = CachedClass(env, "net/minecraft/item/ItemAxe");
      ok = ((sword && env->IsInstanceOf(item, sword)) ||
            (axe && env->IsInstanceOf(item, axe))) ? true : false;
      env->DeleteLocalRef(item);
    }
    if (sCls) env->DeleteLocalRef(sCls);
    env->DeleteLocalRef(stack);
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool IsHoldingSword() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject stack = EquippedStack(env, player);
  bool ok = false;
  if (stack) {
    jclass sCls = env->GetObjectClass(stack);
    jmethodID mItem = MemberMethod(env, sCls, "getItem", "()Lnet/minecraft/item/Item;");
    if (!mItem) {
      env->ExceptionClear();
      mItem = MemberMethod(env, sCls, "func_77973_b", "()Lnet/minecraft/item/Item;");
    }
    jobject item = mItem ? env->CallObjectMethod(stack, mItem) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
    if (item) {
      jclass sword = CachedClass(env, "net/minecraft/item/ItemSword");
      ok = (sword && env->IsInstanceOf(item, sword)) ? true : false;
      env->DeleteLocalRef(item);
    }
    if (sCls) env->DeleteLocalRef(sCls);
    env->DeleteLocalRef(stack);
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool IsHoldingFood() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject stack = EquippedStack(env, player);
  bool ok = false;
  if (stack) {
    jclass sCls = env->GetObjectClass(stack);
    jmethodID mItem = MemberMethod(env, sCls, "getItem", "()Lnet/minecraft/item/Item;");
    if (!mItem) {
      env->ExceptionClear();
      mItem = MemberMethod(env, sCls, "func_77973_b", "()Lnet/minecraft/item/Item;");
    }
    jobject item = mItem ? env->CallObjectMethod(stack, mItem) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
    if (item) {
      jclass food = CachedClass(env, "net/minecraft/item/ItemFood");
      ok = (food && env->IsInstanceOf(item, food)) ? true : false;
      env->DeleteLocalRef(item);
    }
    if (sCls) env->DeleteLocalRef(sCls);
    env->DeleteLocalRef(stack);
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool IsHoldingPotion() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject stack = EquippedStack(env, player);
  bool ok = false;
  if (stack) {
    jclass sCls = env->GetObjectClass(stack);
    jmethodID mItem = MemberMethod(env, sCls, "getItem", "()Lnet/minecraft/item/Item;");
    if (!mItem) {
      env->ExceptionClear();
      mItem = MemberMethod(env, sCls, "func_77973_b", "()Lnet/minecraft/item/Item;");
    }
    jobject item = mItem ? env->CallObjectMethod(stack, mItem) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
    if (item) {
      jclass pot = CachedClass(env, "net/minecraft/item/ItemPotion");
      ok = (pot && env->IsInstanceOf(item, pot)) ? true : false;
      env->DeleteLocalRef(item);
    }
    if (sCls) env->DeleteLocalRef(sCls);
    env->DeleteLocalRef(stack);
  }
  env->DeleteLocalRef(player);
  return ok;
}

static bool SameTeam(JNIEnv* env, jobject world, jobject player, jobject entity) {
  // --- Comprobaciones del TargetComponent del JAR ---
  if (!player || !entity) return false;
  jclass aCls = env->GetObjectClass(player);
  jclass bCls = env->GetObjectClass(entity);
  if (aCls) {
    // isOnSameTeam (func_142014_c)
    jmethodID mOnSame = MemberMethod(env, aCls, "isOnSameTeam",
        "(Lnet/minecraft/entity/EntityLivingBase;)Z");
    if (!mOnSame) {
      env->ExceptionClear();
      mOnSame = MemberMethod(env, aCls, "func_142014_c",
          "(Lnet/minecraft/entity/EntityLivingBase;)Z");
    }
    if (mOnSame) {
      const jboolean r = env->CallBooleanMethod(player, mOnSame, entity);
      if (!env->ExceptionCheck() && r) {
        env->DeleteLocalRef(aCls);
        if (bCls) env->DeleteLocalRef(bCls);
        return true;
      }
      if (env->ExceptionCheck()) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    // Team de ambos (getTeam / func_96124_cp)
    jmethodID mTA = MemberMethod(env, aCls, "getTeam", "()Lnet/minecraft/scoreboard/Team;");
    if (!mTA) {
      env->ExceptionClear();
      mTA = MemberMethod(env, aCls, "func_96124_cp", "()Lnet/minecraft/scoreboard/Team;");
    }
    jmethodID mTB = bCls ? MemberMethod(env, bCls, "getTeam",
                                            "()Lnet/minecraft/scoreboard/Team;") : nullptr;
    if (!mTB) {
      env->ExceptionClear();
      mTB = bCls ? MemberMethod(env, bCls, "func_96124_cp",
                                   "()Lnet/minecraft/scoreboard/Team;") : nullptr;
    }
    jobject teamA = mTA ? env->CallObjectMethod(player, mTA) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); teamA = nullptr; }
    jobject teamB = mTB ? env->CallObjectMethod(entity, mTB) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); teamB = nullptr; }
    bool sameT = false;
    if (teamA && teamB) {
      jclass tCls = env->GetObjectClass(teamA);
      if (tCls) {
        // Team.isSameTeam (func_142054_a)
        jmethodID mIsSame = MemberMethod(env, tCls, "isSameTeam",
            "(Lnet/minecraft/scoreboard/Team;)Z");
        if (!mIsSame) {
          env->ExceptionClear();
          mIsSame = MemberMethod(env, tCls, "func_142054_a",
              "(Lnet/minecraft/scoreboard/Team;)Z");
        }
        if (mIsSame) {
          const jboolean r = env->CallBooleanMethod(teamA, mIsSame, teamB);
          if (!env->ExceptionCheck() && r) sameT = true;
          if (env->ExceptionCheck()) env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        // Nombre registrado del equipo (func_96661_b)
        jmethodID mReg = MemberMethod(env, tCls, "getRegisteredName",
                                          "()Ljava/lang/String;");
        if (!mReg) {
          env->ExceptionClear();
          mReg = MemberMethod(env, tCls, "func_96661_b", "()Ljava/lang/String;");
        }
        if (!sameT && mReg) {
          jstring ra = (jstring)env->CallObjectMethod(teamA, mReg);
          jstring rb = (jstring)env->CallObjectMethod(teamB, mReg);
          if (env->ExceptionCheck()) { env->ExceptionClear(); ra = rb = nullptr; }
          if (ra && rb) {
            const char* ca = env->GetStringUTFChars(ra, nullptr);
            const char* cb = env->GetStringUTFChars(rb, nullptr);
            if (ca && cb && ca[0] != '\0') {
              std::string sa(ca), sb(cb);
              for (size_t i = 0; i < sa.size(); ++i) sa[i] = (char)tolower((unsigned char)sa[i]);
              for (size_t i = 0; i < sb.size(); ++i) sb[i] = (char)tolower((unsigned char)sb[i]);
              if (sa == sb) sameT = true;
            }
            if (ca) env->ReleaseStringUTFChars(ra, ca);
            if (cb) env->ReleaseStringUTFChars(rb, cb);
          }
          if (ra) env->DeleteLocalRef(ra);
          if (rb) env->DeleteLocalRef(rb);
        } else {
          env->ExceptionClear();
        }
        // Prefijo de color del equipo (heuristica del JAR para servidores que
        // marcan el equipo con colores y no con scoreboard real).
        if (!sameT) {
          jmethodID mPre = MemberMethod(env, tCls, "getColorPrefix",
                                            "()Ljava/lang/String;");
          if (!mPre) {
            env->ExceptionClear();
            mPre = MemberMethod(env, tCls, "func_96668_e", "()Ljava/lang/String;");
          }
          if (mPre) {
            jstring pa = (jstring)env->CallObjectMethod(teamA, mPre);
            jstring pb = (jstring)env->CallObjectMethod(teamB, mPre);
            if (env->ExceptionCheck()) { env->ExceptionClear(); pa = pb = nullptr; }
            if (pa && pb) {
              const char* ca = env->GetStringUTFChars(pa, nullptr);
              const char* cb = env->GetStringUTFChars(pb, nullptr);
              if (ca && cb) {
                const std::string ea = EffectiveColor(std::string(ca));
                const std::string eb = EffectiveColor(std::string(cb));
                if (!ea.empty() && ea == eb && !IsNeutralColor(ea)) sameT = true;
              }
              if (ca) env->ReleaseStringUTFChars(pa, ca);
              if (cb) env->ReleaseStringUTFChars(pb, cb);
            }
            if (pa) env->DeleteLocalRef(pa);
            if (pb) env->DeleteLocalRef(pb);
          } else {
            env->ExceptionClear();
          }
        }
        env->DeleteLocalRef(tCls);
      } else {
        env->ExceptionClear();
      }
    }
    if (teamA) env->DeleteLocalRef(teamA);
    if (teamB) env->DeleteLocalRef(teamB);
    env->DeleteLocalRef(aCls);
    if (bCls) env->DeleteLocalRef(bCls);
    if (sameT) return true;
  } else {
    env->ExceptionClear();
  }
  jclass wCls = env->GetObjectClass(world);
  jmethodID mBoard = MemberMethod(env, wCls, "getScoreboard",
                                      "()Lnet/minecraft/scoreboard/Scoreboard;");
  if (!mBoard) {
    env->ExceptionClear();
    mBoard = MemberMethod(env, wCls, "func_96441_U",
                              "()Lnet/minecraft/scoreboard/Scoreboard;");
  }
  if (!mBoard) { env->ExceptionClear(); env->DeleteLocalRef(wCls); return false; }
  jobject board = env->CallObjectMethod(world, mBoard);
  env->DeleteLocalRef(wCls);
  if (!board || env->ExceptionCheck()) { env->ExceptionClear(); return false; }

  jstring nameA = RawPlayerName(env, player);
  jstring nameB = RawPlayerName(env, entity);
  bool same = false;
  if (nameA && nameB && !env->ExceptionCheck()) {
    jclass bCls = env->GetObjectClass(board);
    jmethodID mTeam = MemberMethod(env, bCls, "getPlayersTeam",
                                       "(Ljava/lang/String;)Lnet/minecraft/scoreboard/ScoreTeam;");
    if (!mTeam) {
      env->ExceptionClear();
      mTeam = MemberMethod(env, bCls, "func_96509_e",
                               "(Ljava/lang/String;)Lnet/minecraft/scoreboard/ScoreTeam;");
    }
    if (mTeam) {
      jobject tA = env->CallObjectMethod(board, mTeam, nameA);
      jobject tB = env->CallObjectMethod(board, mTeam, nameB);
      if (!env->ExceptionCheck()) same = (tA && tB && env->IsSameObject(tA, tB));
      else env->ExceptionClear();
      if (tA) env->DeleteLocalRef(tA);
      if (tB) env->DeleteLocalRef(tB);
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(bCls);
  } else {
    env->ExceptionClear();
  }
  if (nameA) env->DeleteLocalRef(nameA);
  if (nameB) env->DeleteLocalRef(nameB);
  env->DeleteLocalRef(board);
  return same;
}

// Item equipado ahora mismo (nullptr si mano vacia). El llamante libera.
static jobject EquippedStack(JNIEnv* env, jobject player) {
  jclass pClass = env->GetObjectClass(player);
  jmethodID m = MemberMethod(env, pClass, "getCurrentEquippedItem",
                                 "()Lnet/minecraft/item/ItemStack;");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, pClass, "bA", "()Lzx;"); }
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, pClass, "bZ", "()Lzx;"); }
  jobject stack = nullptr;
  if (m) {
    stack = env->CallObjectMethod(player, m);
    if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pClass);
  return stack;
}

// NetHandlerPlayClient (null en singleplayer).
static jobject NetHandlerObj(JNIEnv* env) {
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jmethodID m = MemberMethod(env, mcCls, "getNetHandler",
                                 "()Lnet/minecraft/client/network/NetHandlerPlayClient;");
  if (!m) {
    env->ExceptionClear();
    m = MemberMethod(env, mcCls, "func_147118_V",
                         "()Lnet/minecraft/client/network/NetHandlerPlayClient;");
  }
  jobject h = nullptr;
  if (m) {
    h = env->CallObjectMethod(g_minecraft, m);
    if (env->ExceptionCheck()) { env->ExceptionClear(); h = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return h;
}

// Item dentro de un ItemStack (nullptr si vacio). El llamante libera.
static jobject StackItem(JNIEnv* env, jobject stack) {
  if (!stack) return nullptr;
  jclass sCls = env->GetObjectClass(stack);
  jmethodID m = MemberMethod(env, sCls, "getItem", "()Lnet/minecraft/item/Item;");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, sCls, "func_77973_b", "()Lnet/minecraft/item/Item;"); }
  jobject item = nullptr;
  if (m) {
    item = env->CallObjectMethod(stack, m);
    if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(sCls);
  return item;
}

void GetHeldKind(bool& weapon, bool& tool, bool& block) {
  weapon = tool = block = false;
  if (!g_resolved) return;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return;
  LocalFrame frame(env, 64);
  if (!frame.ok) return;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return; }
  jobject stack = EquippedStack(env, player);
  if (!stack) { env->DeleteLocalRef(player); return; }
  jobject item = StackItem(env, stack);
  env->DeleteLocalRef(stack);
  if (!item) { env->DeleteLocalRef(player); return; }

  weapon = IsInstance(env, item, "net/minecraft/item/ItemSword") ||
           IsInstance(env, item, "net/minecraft/item/ItemAxe");
  tool = IsInstance(env, item, "net/minecraft/item/ItemTool") ||
         IsInstance(env, item, "net/minecraft/item/ItemShears") ||
         IsInstance(env, item, "net/minecraft/item/ItemHoe");
  block = IsInstance(env, item, "net/minecraft/item/ItemBlock");
  env->DeleteLocalRef(item);
  env->DeleteLocalRef(player);
}

bool AttackEntityAt(double x, double y, double z, float maxDist) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !player || !world) {
    env->ExceptionClear();
    return false;
  }

  double best = maxDist;
  bool hit = false;
  // Se ataca a la entidad (jugador o no) mas cercana al punto pedido: asi el
  // golpe registra aunque la mira vanilla no lo alcance (Reach) y sirve para
  // proyectiles (AntiFireball) y multitudes (Piercing).
  for (int pass = 0; pass < 2 && !hit; ++pass) {
    jobject list = (pass == 0) ? env->GetObjectField(world, g_fPlayerEntities)
                               : LoadedEntities(env, world);
    if (env->ExceptionCheck() || !list) { env->ExceptionClear(); continue; }
    const int size = env->CallIntMethod(list, g_listSize);
    if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - x, dy = ey - y, dz = ez - z;
        const double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d <= best) {
          best = d;
          if (CallAttackEntity(env, player, e)) hit = true;
        }
      }
      env->DeleteLocalRef(e);
      if (hit) break;
    }
  }
  env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return hit;
}

// UUIDs de la tab-list cacheados 2 s (para IgnoreBots sin escanear cada vez).
static std::vector<std::string> s_tabUuids;
static ULONGLONG s_tabStamp = 0;
static void RefreshTabUuids(JNIEnv* env) {
  const ULONGLONG now = GetTickCount64();
  if (now - s_tabStamp < 2000 && !s_tabUuids.empty()) return;
  s_tabStamp = now;
  s_tabUuids.clear();
  jobject handler = NetHandlerObj(env);
  if (!handler) return;
  jclass hCls = env->GetObjectClass(handler);
  jmethodID mMap = MemberMethod(env, hCls, "getPlayerInfoMap", "()Ljava/util/Collection;");
  if (!mMap) { env->ExceptionClear(); mMap = MemberMethod(env, hCls, "func_175106_d", "()Ljava/util/Collection;"); }
  if (mMap) {
    jobject col = env->CallObjectMethod(handler, mMap);
    if (col && !env->ExceptionCheck()) {
      jclass colCls = env->GetObjectClass(col);
      jmethodID mIt = MemberMethod(env, colCls, "iterator", "()Ljava/util/Iterator;");
      if (mIt && !env->ExceptionCheck()) {
        jobject it = env->CallObjectMethod(col, mIt);
        jclass itCls = it ? env->GetObjectClass(it) : nullptr;
        jmethodID mHas = itCls ? MemberMethod(env, itCls, "hasNext", "()Z") : nullptr;
        jmethodID mNext = itCls ? MemberMethod(env, itCls, "next", "()Ljava/lang/Object;") : nullptr;
        jclass infoCls = CachedClass(env, "net/minecraft/client/network/NetworkPlayerInfo");
        jmethodID mProf = infoCls ? MemberMethod(env, infoCls, "getGameProfile", "()Lcom/mojang/authlib/GameProfile;") : nullptr;
        if (!mProf) { env->ExceptionClear(); mProf = infoCls ? MemberMethod(env, infoCls, "func_178845_a", "()Lcom/mojang/authlib/GameProfile;") : nullptr; }
        jclass profCls = CachedClass(env, "com/mojang/authlib/GameProfile");
        jmethodID mId = profCls ? MemberMethod(env, profCls, "getId", "()Ljava/util/UUID;") : nullptr;
        jclass uuidCls = CachedClass(env, "java/util/UUID");
        jmethodID mStr = uuidCls ? MemberMethod(env, uuidCls, "toString", "()Ljava/lang/String;") : nullptr;
        if (it && mHas && mNext && mProf && mStr && !env->ExceptionCheck()) {
          for (int guard = 0; guard < 256; ++guard) {
            jboolean has = env->CallBooleanMethod(it, mHas);
            if (env->ExceptionCheck() || !has) { env->ExceptionClear(); break; }
            jobject info = env->CallObjectMethod(it, mNext);
            if (!info || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jobject prof = env->CallObjectMethod(info, mProf);
            if (prof && !env->ExceptionCheck()) {
              jobject uuid = env->CallObjectMethod(prof, mId);
              if (uuid && !env->ExceptionCheck()) {
                jstring js = (jstring)env->CallObjectMethod(uuid, mStr);
                if (js && !env->ExceptionCheck()) {
                  const char* utf = env->GetStringUTFChars(js, nullptr);
                  if (utf) {
                    s_tabUuids.push_back(utf);
                    env->ReleaseStringUTFChars(js, utf);
                  }
                } else {
                  env->ExceptionClear();
                }
              } else {
                env->ExceptionClear();
              }
              env->DeleteLocalRef(prof);
            } else {
              env->ExceptionClear();
            }
            env->DeleteLocalRef(info);
          }
        } else {
          env->ExceptionClear();
        }
        if (it) env->DeleteLocalRef(it);
        if (itCls) env->DeleteLocalRef(itCls);
        env->DeleteLocalRef(colCls);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(col);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(hCls);
  env->DeleteLocalRef(handler);
}

static bool UuidInTab(JNIEnv* env, jobject e) {
  jclass c = env->GetObjectClass(e);
  jmethodID mUuid = MemberMethod(env, c, "getUniqueID", "()Ljava/util/UUID;");
  if (!mUuid) { env->ExceptionClear(); mUuid = MemberMethod(env, c, "func_110124_au", "()Ljava/util/UUID;"); }
  bool listed = true; // fail-open sin datos
  if (mUuid) {
    jobject uuid = env->CallObjectMethod(e, mUuid);
    if (uuid && !env->ExceptionCheck()) {
      jclass uCls = env->GetObjectClass(uuid);
      jmethodID mStr = MemberMethod(env, uCls, "toString", "()Ljava/lang/String;");
      if (mStr) {
        jstring js = (jstring)env->CallObjectMethod(uuid, mStr);
        if (js && !env->ExceptionCheck()) {
          const char* utf = env->GetStringUTFChars(js, nullptr);
          if (utf) {
            const std::string id(utf);
            env->ReleaseStringUTFChars(js, utf);
            listed = false;
            for (const std::string& t : s_tabUuids) {
              if (t == id) { listed = true; break; }
            }
          }
        } else {
          env->ExceptionClear();
        }
      }
      env->DeleteLocalRef(uCls);
      env->DeleteLocalRef(uuid);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return listed;
}

// ---------------------------------------------------------------------------
//  Anti Bot (port de logic/utility/anti_bot.cpp)
// ---------------------------------------------------------------------------
// Slinky marca las entidades con el tag 2 desde su engine JVMTI; Cloud Client no
// puede tocar tags, asi que replica la heuristica en una tabla persistente por
// UUID y expone el resultado como un set de UUIDs "bot" que consultan los
// sitios de decision (GetLookedEntityFlags / AttackNearby / ESP / Aim).
// La tabla se reconstruye cada tick y se limpia al cambiar de mundo o al
// desactivar el modulo (anti_bot_on_tick / anti_bot_on_toggle).
struct AntiBotInfo {
  unsigned long long hi = 0;  // bits mas significativos del UUID
  double moved = 0.0;         // suma acumulada de dx^2 + dz^2
  unsigned char aged = 0;     // ya supero "min_age"
  unsigned char visible = 0;  // visto con armadura (o >= 21 ticks)
  unsigned char name_ok = 0;  // nombre con algun caracter valido
};
static std::map<std::string, AntiBotInfo> s_antiBotTable;
static std::set<std::string> s_antiBotBots;
static jobject s_antiBotWorld = nullptr;  // global ref del ultimo mundo visto

// prevPosX/Y/Z: Slinky usa prevPosX - posX (desplazamiento por tick).
static bool EntPrevPos(JNIEnv* env, jobject e, double& x, double& y, double& z) {
  if (!e) return false;
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return false; }
  jfieldID fx = FindField3(env, c, "prevPosX", "field_70169_q", "p", "D");
  jfieldID fy = FindField3(env, c, "prevPosY", "field_70167_r", "q", "D");
  jfieldID fz = FindField3(env, c, "prevPosZ", "field_70166_s", "r", "D");
  bool ok = false;
  if (fx && fy && fz) {
    x = env->GetDoubleField(e, fx);
    y = env->GetDoubleField(e, fy);
    z = env->GetDoubleField(e, fz);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return ok;
}

// UUID de la entidad como string (mismo formato que la tab-list) + bits altos.
static bool EntityUuidString(JNIEnv* env, jobject e, std::string& out,
                             unsigned long long* hiOut = nullptr) {
  if (!e) return false;
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return false; }
  jmethodID mUuid = MemberMethod(env, c, "getUniqueID", "()Ljava/util/UUID;");
  if (!mUuid) { env->ExceptionClear(); mUuid = MemberMethod(env, c, "func_110124_au", "()Ljava/util/UUID;"); }
  bool ok = false;
  if (mUuid) {
    jobject uuid = env->CallObjectMethod(e, mUuid);
    if (uuid && !env->ExceptionCheck()) {
      jclass uCls = env->GetObjectClass(uuid);
      jmethodID mStr = uCls ? MemberMethod(env, uCls, "toString", "()Ljava/lang/String;") : nullptr;
      if (mStr) {
        jstring js = (jstring)env->CallObjectMethod(uuid, mStr);
        if (js && !env->ExceptionCheck()) {
          const char* utf = env->GetStringUTFChars(js, nullptr);
          if (utf) { out = utf; ok = true; env->ReleaseStringUTFChars(js, utf); }
          env->DeleteLocalRef(js);
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      if (hiOut) {
        jmethodID mHi = uCls ? MemberMethod(env, uCls, "getMostSignificantBits", "()J") : nullptr;
        if (mHi) {
          jlong v = env->CallLongMethod(uuid, mHi);
          if (env->ExceptionCheck()) { env->ExceptionClear(); }
          else *hiOut = (unsigned long long)v;
        } else {
          env->ExceptionClear();
        }
      }
      if (uCls) env->DeleteLocalRef(uCls);
      env->DeleteLocalRef(uuid);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return ok;
}

// true si la entidad sigue marcada como bot por Anti Bot (sin tocar tab-list).
static bool AntiBotFlagged(JNIEnv* env, jobject e) {
  if (s_antiBotBots.empty()) return false;
  std::string id;
  if (!EntityUuidString(env, e, id)) return false;
  return s_antiBotBots.find(id) != s_antiBotBots.end();
}

// true si la entidad es un "bot" para los modulos que ignoran bots: la marca de
// Anti Bot o (Vape Hide Bots) un jugador fuera de la tab-list. Fail-open.
static bool IsBotEntity(JNIEnv* env, jobject e) {
  if (AntiBotFlagged(env, e)) return true;
  return !s_tabUuids.empty() && !UuidInTab(env, e);
}

// true si el jugador lleva alguna pieza de armadura (Slinky has_item 36-39).
static bool PlayerHasArmor(JNIEnv* env, jobject player) {
  jclass pCls = env->GetObjectClass(player);
  if (!pCls) { env->ExceptionClear(); return false; }
  jmethodID mEq = MemberMethod(env, pCls, "getEquipmentInSlot", "(I)Lnet/minecraft/item/ItemStack;");
  if (!mEq) { env->ExceptionClear(); mEq = MemberMethod(env, pCls, "func_130225_q", "(I)Lnet/minecraft/item/ItemStack;"); }
  bool has = false;
  if (mEq) {
    for (int slot = 1; slot <= 4; ++slot) {
      jobject st = env->CallObjectMethod(player, mEq, (jint)slot);
      if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (st) { has = true; env->DeleteLocalRef(st); break; }
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  return has;
}

// isInvisibleToPlayer(viewer) con fallback a isInvisible().
static bool EntInvisibleToPlayer(JNIEnv* env, jobject e, jobject viewer) {
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return false; }
  jmethodID m = MemberMethod(env, c, "isInvisibleToPlayer", "(Lnet/minecraft/entity/player/EntityPlayer;)Z");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_98034_c", "(Lnet/minecraft/entity/player/EntityPlayer;)Z"); }
  env->DeleteLocalRef(c);
  if (m && viewer) {
    bool inv = env->CallBooleanMethod(e, m, viewer) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); inv = false; }
    return inv;
  }
  env->ExceptionClear();
  return EntInvisible(env, e);
}

// isPlayerSleeping().
static bool EntSleeping(JNIEnv* env, jobject e) {
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return false; }
  jmethodID m = MemberMethod(env, c, "isPlayerSleeping", "()Z");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_70608_bn", "()Z"); }
  bool s = false;
  if (m) {
    s = env->CallBooleanMethod(e, m) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); s = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return s;
}

// ticksExisted.
static int EntTicksExisted(JNIEnv* env, jobject e) {
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return 0; }
  jfieldID f = MemberField(env, c, "ticksExisted", "I");
  if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70173_aa", "I"); }
  int n = 0;
  if (f) {
    n = env->GetIntField(e, f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); n = 0; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return n;
}

// Escanea el nombre buscando un caracter valido (A-Z/a-z, '_', 0-9), saltando
// los pares de codigo de color (0xA7 + caracter). Marca name_ok si lo halla.
static void AntiBotCheckName(JNIEnv* env, jobject e, AntiBotInfo& inf) {
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return; }
  jmethodID mName = MemberMethod(env, c, "getName", "()Ljava/lang/String;");
  if (!mName) { env->ExceptionClear(); mName = MemberMethod(env, c, "func_70005_c_", "()Ljava/lang/String;"); }
  if (!mName) { env->ExceptionClear(); mName = MemberMethod(env, c, "getCommandSenderName", "()Ljava/lang/String;"); }
  env->DeleteLocalRef(c);
  if (!mName) { env->ExceptionClear(); return; }
  jstring js = (jstring)env->CallObjectMethod(e, mName);
  if (env->ExceptionCheck() || !js) { env->ExceptionClear(); return; }
  const jsize len = env->GetStringLength(js);
  const jchar* ch = env->GetStringCritical(js, nullptr);
  if (ch) {
    bool ok = false;
    for (int j = 0; j < len; ++j) {
      unsigned d = ch[j];
      if (d == 0xa7) { ++j; continue; }
      if ((unsigned short)((d & 0xffdf) - 0x41) < 0x1a || d == 0x5f ||
          (unsigned short)(d - 0x30) <= 9) {
        ok = true;
        break;
      }
    }
    env->ReleaseStringCritical(js, ch);
    if (ok) inf.name_ok = 1;
  }
  env->DeleteLocalRef(js);
}

void UpdateAntiBot(bool alwaysStationary, int invalidUuid, bool sleeping,
                   bool alwaysInvis, float minAge, bool invalidUsername) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet || !g_minecraft) return;
  JNIEnv* env = Env();
  if (!env) return;
  LocalFrame frame(env, 512);
  if (!frame.ok) return;

  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck()) { env->ExceptionClear(); world = nullptr; }
  if (!world) { s_antiBotBots.clear(); return; }

  // Cambio de mundo: se descarta la tabla (anti_bot_on_tick).
  if (!s_antiBotWorld || !env->IsSameObject(world, s_antiBotWorld)) {
    if (s_antiBotWorld) env->DeleteGlobalRef(s_antiBotWorld);
    s_antiBotWorld = env->NewGlobalRef(world);
    s_antiBotTable.clear();
  }
  if (env->ExceptionCheck()) { env->ExceptionClear(); }

  jobject self = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }

  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    if (self) env->DeleteLocalRef(self);
    env->DeleteLocalRef(world);
    s_antiBotBots.clear();
    return;
  }

  std::set<std::string> flagged;
  const int size = env->CallIntMethod(list, g_listSize);
  if (env->ExceptionCheck()) env->ExceptionClear();
  for (int i = 0; i < size && !env->ExceptionCheck(); ++i) {
    jobject e = env->CallObjectMethod(list, g_listGet, i);
    if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if (self && env->IsSameObject(e, self)) { env->DeleteLocalRef(e); continue; }
    std::string id;
    unsigned long long hi = 0;
    if (!EntityUuidString(env, e, id, &hi)) { env->DeleteLocalRef(e); continue; }
    AntiBotInfo& inf = s_antiBotTable[id];
    inf.hi = hi;

    double px = 0, py = 0, pz = 0, qx = 0, qy = 0, qz = 0;
    if (EntPos(env, e, px, py, pz) && EntPrevPos(env, e, qx, qy, qz)) {
      const double dx = qx - px, dz = qz - pz;
      inf.moved += dx * dx + dz * dz;
    }

    bool bot = false;
    // always_stationary: se movio menos de 1.0 (en cuadrados) en total.
    if (alwaysStationary && inf.moved < 1.0) bot = true;
    // invalid_uuid: version 2 del UUID + (siempre | aun quieto).
    if (!bot && invalidUuid != 0) {
      const bool still = inf.moved < 1.0;
      const bool v2 = (invalidUuid == 2);
      if (((unsigned)inf.hi & 0xf000) == 0x2000 && (v2 || still)) bot = true;
    }
    // sleeping.
    if (!bot && sleeping && EntSleeping(env, e)) bot = true;
    // always_invis: invisible y sin armadura; con >= 21 ticks queda "visible".
    const int age = EntTicksExisted(env, e);
    if (!bot && alwaysInvis && !inf.visible) {
      const bool invisNoArmor = EntInvisibleToPlayer(env, e, self) && !PlayerHasArmor(env, e);
      if (invisNoArmor) {
        bot = true;            // goto bot: no se fija visible
      } else if (age >= 21) {
        inf.visible = 1;
      }
    }
    // min_age: entidad mas joven que el minimo.
    if (!bot && minAge > 0.0f && !inf.aged) {
      if (minAge > (float)age) bot = true;
      else inf.aged = 1;
    }
    // invalid_username: nombre sin ningun caracter valido.
    if (!bot && invalidUsername && !inf.name_ok) {
      AntiBotCheckName(env, e, inf);
      if (!inf.name_ok) bot = true;
    }

    if (bot) flagged.insert(id);
    env->DeleteLocalRef(e);
  }
  s_antiBotBots.swap(flagged);

  if (self) env->DeleteLocalRef(self);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
}

void ClearAntiBot() {
  s_antiBotTable.clear();
  s_antiBotBots.clear();
  if (s_antiBotWorld) {
    JNIEnv* env = Env();
    if (env) env->DeleteGlobalRef(s_antiBotWorld);
    s_antiBotWorld = nullptr;
  }
}

bool IsAntiBotFlagged(jobject entity) {
  if (!entity) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  return AntiBotFlagged(env, entity);
}

// ---------------------------------------------------------------------------
//  Friends (port de logic/utility/friends.cpp)
// ---------------------------------------------------------------------------
// Slinky marca con el flag 4 los UUIDs de la lista de amigos. Cloud Client no
// tiene tags: el set vive aqui y los sitios que calculan "friendly" lo
// consultan. La lista persiste al desactivar (el JAR solo limpia los tags) pero
// deja de aplicarse; se pierde al cerrar, como la tabla del JAR.
static std::set<std::string> s_friendUuids;
static bool s_friendsActive = false;

static bool IsFriendFlagged(JNIEnv* env, jobject e) {
  if (!s_friendsActive || s_friendUuids.empty()) return false;
  std::string id;
  if (!EntityUuidString(env, e, id)) return false;
  return s_friendUuids.find(id) != s_friendUuids.end();
}

void SetFriendsActive(bool on) { s_friendsActive = on; }

// friends_on_middle_click_add: alterna el jugador bajo la mira. Ignora bots al
// agregar (como entity_flags_has(...,2) del JAR). Devuelve 1=agregado,
// 0=quitado, -1=no habia jugador.
int ToggleFriendUnderCrosshair() {
  if (!g_resolved || !g_fObjectMouseOver || !g_fEntityHit || !g_minecraft) return -1;
  JNIEnv* env = Env();
  if (!env) return -1;
  LocalFrame frame(env, 128);
  if (!frame.ok) return -1;
  jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mop) { env->ExceptionClear(); return -1; }
  jobject hit = env->GetObjectField(mop, g_fEntityHit);
  env->DeleteLocalRef(mop);
  if (env->ExceptionCheck() || !hit) { env->ExceptionClear(); return -1; }
  jobject self = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
  const bool isPlayer = env->IsSameObject(hit, self) == JNI_FALSE &&
      (IsInstance(env, hit, "net/minecraft/client/entity/EntityOtherPlayerMP") ||
       IsInstance(env, hit, "net/minecraft/entity/player/EntityPlayer"));
  int result = -1;
  if (isPlayer) {
    std::string id;
    if (EntityUuidString(env, hit, id)) {
      auto it = s_friendUuids.find(id);
      if (it != s_friendUuids.end()) {
        s_friendUuids.erase(it);
        result = 0;
      } else {
        RefreshTabUuids(env);
        if (!IsBotEntity(env, hit)) {
          s_friendUuids.insert(id);
          result = 1;
        }
      }
    }
  }
  if (self) env->DeleteLocalRef(self);
  env->DeleteLocalRef(hit);
  return result;
}

bool GetLookedEntityFlags(bool& isPlayer, bool& bot, bool& friendly) {
  isPlayer = false;
  bot = false;
  friendly = false;
  if (!g_resolved || !g_fObjectMouseOver || !g_fEntityHit || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mop) { env->ExceptionClear(); return false; }
  jobject hit = env->GetObjectField(mop, g_fEntityHit);
  env->DeleteLocalRef(mop);
  if (env->ExceptionCheck() || !hit) { env->ExceptionClear(); return false; }
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  jobject self = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck()) { env->ExceptionClear(); world = self = nullptr; }
  // EntityOtherPlayerMP = representacion en el cliente de otro jugador; excluye
  // al propio jugador (EntityPlayerSP), igual que el is_instance_of de Slinky.
  // Fallback a EntityPlayer (su superclase) por si ese nombre no resuelve: en
  // ese caso el mismo chequeo de "no soy yo" mantiene al jugador local fuera.
  isPlayer = env->IsSameObject(hit, self) == JNI_FALSE &&
             (IsInstance(env, hit, "net/minecraft/client/entity/EntityOtherPlayerMP") ||
              IsInstance(env, hit, "net/minecraft/entity/player/EntityPlayer"));
  if (isPlayer && world) {
    RefreshTabUuids(env);
    if (IsBotEntity(env, hit)) bot = true;
    if (!bot) friendly = SameTeam(env, world, self, hit) || IsFriendFlagged(env, hit);
  }
  if (self) env->DeleteLocalRef(self);
  if (world) env->DeleteLocalRef(world);
  env->DeleteLocalRef(hit);
  return true;
}

int AttackNearby(float range, int mode, bool ignoreBots, bool ignoreFriends,
                 bool includeNonPlayers) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 256);
  if (!frame.ok) return -1;

  if (ignoreBots) RefreshTabUuids(env);
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !player || !world) { env->ExceptionClear(); return -1; }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) return -1;

  // Candidatos: jugadores + criaturas vivas no-jugador.
  struct Cand { double x, y, z; float hp; int hurt; };
  std::vector<Cand> cands;
  std::vector<jobject> objs; // refs globales temporales para atacar despues
  auto consider = [&](jobject e, bool isPlayer) {
    if (env->IsSameObject(e, player)) return;
    double ex, ey, ez;
    if (!EntPos(env, e, ex, ey, ez)) return;
    const double dx = ex - px, dy = ey - py, dz = ez - pz;
    if (sqrt(dx * dx + dy * dy + dz * dz) > range) return;
    if (!isPlayer) {
      if (!includeNonPlayers) return;
      if (!IsInstance(env, e, "net/minecraft/entity/EntityLivingBase")) return;
      if (IsInstance(env, e, "net/minecraft/entity/player/EntityPlayer")) return;
    }
    int hurt = 0;
    EntHurt(env, e, hurt);
    if (mode == 0 && hurt > 8) return; // cooldown profundo: golpe desperdiciado
    if (ignoreBots && (EntDead(env, e) || EntInvisible(env, e))) return;
    // Bots de anticheat: la marca de Anti Bot o un jugador fuera de la tab.
    if (ignoreBots && isPlayer && IsBotEntity(env, e)) return;
    if (ignoreFriends && isPlayer && (SameTeam(env, world, player, e) || IsFriendFlagged(env, e))) return;
    const float hp = EntHealth(env, e);
    cands.push_back({ex, ey, ez, hp, hurt});
    objs.push_back(env->NewGlobalRef(e));
  };

  jobject plist = env->GetObjectField(world, g_fPlayerEntities);
  if (plist && !env->ExceptionCheck()) {
    const int size = env->CallIntMethod(plist, g_listSize);
    if (!env->ExceptionCheck()) {
      for (int i = 0; i < size; ++i) {
        jobject e = env->CallObjectMethod(plist, g_listGet, i);
        if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        consider(e, true);
        env->DeleteLocalRef(e);
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }

  jobject elist = LoadedEntities(env, world);
  if (elist) {
    const int size = env->CallIntMethod(elist, g_listSize);
    if (!env->ExceptionCheck()) {
      for (int i = 0; i < size; ++i) {
        jobject e = env->CallObjectMethod(elist, g_listGet, i);
        if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        consider(e, false);
        env->DeleteLocalRef(e);
      }
    } else {
      env->ExceptionClear();
    }
  }

  // Health: los de menos vida primero; HurtTime: por distancia (ya vienen en
  // orden de lista, se ataca en ese orden).
  std::vector<size_t> order(cands.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  if (mode == 1) {
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return cands[a].hp < cands[b].hp; });
  }

  int done = 0;
  for (size_t k = 0; k < order.size() && done < 6; ++k) {
    if (CallAttackEntity(env, player, objs[order[k]])) ++done;
  }
  for (jobject o : objs) env->DeleteGlobalRef(o);

  env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return done;
}

bool GetTargetHurtTime(float maxRange, int& hurt) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;

  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);

  bool found = false;
  double best = maxRange;
  const int size = env->CallIntMethod(list, g_listSize);
  if (!env->ExceptionCheck()) {
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - px, dz = ez - pz;
        const double d = sqrt(dx * dx + dz * dz);
        if (d <= best) {
          int h = 0;
          if (EntHurt(env, e, h)) {
            best = d;
            hurt = h;
            found = true;
          }
        }
      }
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return found;
}

bool GetBestProjectile(double& x, double& y, double& z, float maxRange, float maxFov) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;

  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = LoadedEntities(env, world);
  if (!list) { env->DeleteLocalRef(world); return false; }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(world);
    return false;
  }

  bool found = false;
  double best = maxRange;
  const int size = (g_listSize) ? env->CallIntMethod(list, g_listSize) : 0;
  if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }
  for (int i = 0; i < size; ++i) {
    jobject e = (g_listGet) ? env->CallObjectMethod(list, g_listGet, i) : nullptr;
    if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    const bool proj = IsInstance(env, e, "net/minecraft/entity/projectile/EntityFireball") ||
                      IsInstance(env, e, "net/minecraft/entity/projectile/EntityThrowable");
    if (!proj) { env->DeleteLocalRef(e); continue; }
    double ex, ey, ez;
    if (EntPos(env, e, ex, ey, ez)) {
      const double dx = ex - px, dy = ey - py, dz = ez - pz;
      const double d = sqrt(dx * dx + dy * dy + dz * dz);
      if (d <= best) {
        float tyaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
        float dYaw = tyaw - pyaw;
        while (dYaw > 180.f) dYaw -= 360.f;
        while (dYaw < -180.f) dYaw += 360.f;
        if (fabs(dYaw) <= maxFov) {
          best = d;
          x = ex;
          y = ey;
          z = ez;
          found = true;
        }
      }
    }
    env->DeleteLocalRef(e);
  }
  env->DeleteLocalRef(world);
  return found;
}

bool GetProjectiles(std::vector<ProjectileEntity>& outList, float maxRange) {
  outList.clear();
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;

  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = LoadedEntities(env, world);
  if (!list) { env->DeleteLocalRef(world); return false; }

  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(world);
    return false;
  }

  const int size = (g_listSize) ? env->CallIntMethod(list, g_listSize) : 0;
  if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }

  for (int i = 0; i < size; ++i) {
    jobject e = (g_listGet) ? env->CallObjectMethod(list, g_listGet, i) : nullptr;
    if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }

    ProjectileType ptype = ProjectileType::Unknown;
    if (IsInstance(env, e, "net/minecraft/entity/projectile/EntityFireball")) {
      ptype = ProjectileType::Fireball;
    } else if (IsInstance(env, e, "net/minecraft/entity/projectile/EntityArrow")) {
      ptype = ProjectileType::Arrow;
    } else if (IsInstance(env, e, "net/minecraft/entity/item/EntityEnderPearl")) {
      ptype = ProjectileType::EnderPearl;
    } else if (IsInstance(env, e, "net/minecraft/entity/projectile/EntityThrowable")) {
      ptype = ProjectileType::Throwable;
    }

    if (ptype != ProjectileType::Unknown) {
      double ex = 0.0, ey = 0.0, ez = 0.0;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - px, dy = ey - py, dz = ez - pz;
        const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (dist <= (double)maxRange && dist > 0.5) {
          ProjectileEntity pe;
          pe.x = ex;
          pe.y = ey;
          pe.z = ez;
          pe.distance = (float)dist;
          pe.type = ptype;

          jclass eClass = env->GetObjectClass(e);
          jfieldID fmx = FindField3(env, eClass, "motionX", "field_70159_w", "v", "D");
          jfieldID fmy = FindField3(env, eClass, "motionY", "field_70181_x", "w", "D");
          jfieldID fmz = FindField3(env, eClass, "motionZ", "field_70179_y", "x", "D");
          jfieldID fpx = FindField3(env, eClass, "prevPosX", "field_70169_q", "p", "D");
          jfieldID fpy = FindField3(env, eClass, "prevPosY", "field_70167_r", "q", "D");
          jfieldID fpz = FindField3(env, eClass, "prevPosZ", "field_70166_s", "r", "D");

          if (fmx && fmy && fmz) {
            pe.motionX = env->GetDoubleField(e, fmx);
            pe.motionY = env->GetDoubleField(e, fmy);
            pe.motionZ = env->GetDoubleField(e, fmz);
          }
          if (fpx && fpy && fpz) {
            pe.prevX = env->GetDoubleField(e, fpx);
            pe.prevY = env->GetDoubleField(e, fpy);
            pe.prevZ = env->GetDoubleField(e, fpz);
          } else {
            pe.prevX = pe.x; pe.prevY = pe.y; pe.prevZ = pe.z;
          }
          env->DeleteLocalRef(eClass);

          outList.push_back(pe);
        }
      }
    }
    env->DeleteLocalRef(e);
  }

  env->DeleteLocalRef(world);
  return !outList.empty();
}

// Medidas originales por entityId (restauracion fiel, no valores asumidos).
static std::map<int, std::pair<float, float>> s_boxBase;
static std::mutex s_boxMutex;

static int EntId(JNIEnv* env, jobject e) {
  jclass c = env->GetObjectClass(e);
  jmethodID m = MemberMethod(env, c, "getEntityId", "()I");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_145782_y", "()I"); }
  int id = -1;
  if (m) {
    id = (int)env->CallIntMethod(e, m);
    if (env->ExceptionCheck()) { env->ExceptionClear(); id = -1; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return id;
}

struct BoxFields {
  jfieldID w = nullptr, h = nullptr;
  bool ok = false;
};
static BoxFields BoxFieldIds(JNIEnv* env, jobject e) {
  // Solo MCP/SRG: adivinar el nombre obf de width/height podria escribir en
  // otro campo float (vida, caida...) y eso seria peligroso. Sin mapping no se
  // toca nada.
  BoxFields out;
  jclass c = env->GetObjectClass(e);
  out.w = MemberField(env, c, "width", "F");
  if (!out.w) { env->ExceptionClear(); out.w = MemberField(env, c, "field_70130_N", "F"); }
  out.h = MemberField(env, c, "height", "F");
  if (!out.h) { env->ExceptionClear(); out.h = MemberField(env, c, "field_70131_O", "F"); }
  out.ok = (out.w && out.h);
  if (!out.ok) env->ExceptionClear();
  env->DeleteLocalRef(c);
  return out;
}

static bool ApplyBoxTo(JNIEnv* env, jobject e, int id, float w, float h) {
  const BoxFields f = BoxFieldIds(env, e);
  if (!f.ok) return false;
  {
    // Cachear la medida original una sola vez por entidad.
    std::lock_guard<std::mutex> lock(s_boxMutex);
    if (s_boxBase.find(id) == s_boxBase.end() && id >= 0) {
      const float bw = env->GetFloatField(e, f.w);
      const float bh = env->GetFloatField(e, f.h);
      if (!env->ExceptionCheck()) s_boxBase[id] = {bw, bh};
      else env->ExceptionClear();
    }
    if (s_boxBase.size() > 256) s_boxBase.clear();
  }
  env->SetFloatField(e, f.w, w);
  env->SetFloatField(e, f.h, h);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  // Recolocar el bounding box (opcional; si no resuelve se omite).
  jclass c = env->GetObjectClass(e);
  jmethodID mPos = MemberMethod(env, c, "setPosition", "(DDD)V");
  if (!mPos) { env->ExceptionClear(); mPos = MemberMethod(env, c, "func_70107_b", "(DDD)V"); }
  if (mPos) {
    double ex, ey, ez;
    if (EntPos(env, e, ex, ey, ez)) {
      env->CallVoidMethod(e, mPos, ex, ey, ez);
      if (env->ExceptionCheck()) env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return true;
}

bool ApplyHitboxExpand(float hExpand, float vExpand, int mode, bool includeMobs) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;

  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);

  // Modo Self: encoger la propia caja (mas dificil de golpear).
  if (mode == 2) {
    bool ok = false;
    if (player && !env->ExceptionCheck()) {
      const int id = EntId(env, player);
      ok = ApplyBoxTo(env, player, id, (std::max)(0.05f, 0.6f - hExpand), 1.8f);
    } else {
      env->ExceptionClear();
    }
    if (player) env->DeleteLocalRef(player);
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return ok;
  }

  bool touched = false;
  auto sweep = [&](jobject l, bool playersOnly) {
    const int size = env->CallIntMethod(l, g_listSize);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(l, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      if (!playersOnly) {
        if (!IsInstance(env, e, "net/minecraft/entity/EntityLivingBase")) {
          env->DeleteLocalRef(e);
          continue;
        }
        if (IsInstance(env, e, "net/minecraft/entity/player/EntityPlayer")) {
          env->DeleteLocalRef(e);
          continue; // jugadores ya cubiertos en la pasada 1
        }
      }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - px, dz = ez - pz;
        if (sqrt(dx * dx + dz * dz) <= 8.0) {
          const int id = EntId(env, e);
          if (ApplyBoxTo(env, e, id, 0.6f + hExpand, 1.8f + vExpand)) touched = true;
        }
      }
      env->DeleteLocalRef(e);
    }
  };

  sweep(list, true);
  if (includeMobs) {
    jobject elist = LoadedEntities(env, world);
    if (elist) sweep(elist, false);
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return touched;
}

bool RestoreHitboxes() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;

  // Restaurar desde la cache (barrido actual por si alguna entidad salio).
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  auto restoreList = [&](jobject l) {
    if (!l || !g_listSize || !g_listGet) return;
    const int size = env->CallIntMethod(l, g_listSize);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(l, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      const int id = EntId(env, e);
      float bw = 0.6f, bh = 1.8f;
      {
        std::lock_guard<std::mutex> lock(s_boxMutex);
        auto it = s_boxBase.find(id);
        if (it != s_boxBase.end()) {
          bw = it->second.first;
          bh = it->second.second;
        }
      }
      const BoxFields f = BoxFieldIds(env, e);
      if (f.ok) {
        env->SetFloatField(e, f.w, bw);
        env->SetFloatField(e, f.h, bh);
        if (env->ExceptionCheck()) env->ExceptionClear();
      }
      env->DeleteLocalRef(e);
    }
  };
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (list && !env->ExceptionCheck()) restoreList(list);
  else env->ExceptionClear();
  jobject elist = LoadedEntities(env, world);
  if (elist) restoreList(elist);
  {
    std::lock_guard<std::mutex> lock(s_boxMutex);
    s_boxBase.clear();
  }
  env->DeleteLocalRef(world);
  return true;
}

bool SuppressEntityHit() {
  if (!g_resolved || !g_fObjectMouseOver || !g_fEntityHit) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;

  jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mop) { env->ExceptionClear(); return false; }
  jobject hit = env->GetObjectField(mop, g_fEntityHit);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  bool suppressed = false;
  if (hit) {
    env->SetObjectField(mop, g_fEntityHit, nullptr);
    suppressed = !env->ExceptionCheck();
    if (!suppressed) env->ExceptionClear();
    env->DeleteLocalRef(hit);
  }
  return suppressed;
}

bool IsHittingBlock() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject pc = PlayerControllerObj(env);
  if (!pc) { env->DeleteLocalRef(player); return false; }
  jclass pcCls = env->GetObjectClass(pc);
  jfieldID f = MemberField(env, pcCls, "curBlockDamageMP", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, pcCls, "field_78770_f", "F"); }
  bool hitting = false;
  if (f) {
    hitting = env->GetFloatField(pc, f) > 0.02f;
    if (env->ExceptionCheck()) { env->ExceptionClear(); hitting = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pcCls);
  env->DeleteLocalRef(pc);
  env->DeleteLocalRef(player);
  return hitting;
}

// Slot del hotbar cuyo item es instancia de alguna de las clases dadas.
static int ScanHotbar(JNIEnv* env, const char** classes, int classCount,
                      bool byName, const char** nameParts, int nameCount) {
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return -1; }
  jclass pClass = env->GetObjectClass(player);
  jfieldID fInv = MemberField(env, pClass, "inventory",
                                  "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (!fInv) { env->ExceptionClear(); fInv = MemberField(env, pClass, "bi", "Lwm;"); }
  int found = -1;
  if (fInv) {
    jobject inv = env->GetObjectField(player, fInv);
    if (inv && !env->ExceptionCheck()) {
      jclass invCls = env->GetObjectClass(inv);
      jfieldID fMain = MemberField(env, invCls, "mainInventory", "[Lnet/minecraft/item/ItemStack;");
      if (!fMain) { env->ExceptionClear(); fMain = MemberField(env, invCls, "field_70462_a", "[Lnet/minecraft/item/ItemStack;"); }
      if (fMain) {
        jobjectArray arr = (jobjectArray)env->GetObjectField(inv, fMain);
        if (arr && !env->ExceptionCheck()) {
          const jsize n = env->GetArrayLength(arr);
          for (jsize i = 0; i < n && i < 9 && found < 0; ++i) {
            jobject stack = env->GetObjectArrayElement(arr, i);
            if (!stack || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jobject item = StackItem(env, stack);
            env->DeleteLocalRef(stack);
            if (!item) continue;
            for (int k = 0; k < classCount && found < 0; ++k) {
              if (IsInstance(env, item, classes[k])) found = (int)i;
            }
            if (found < 0 && byName) {
              jclass iCls = env->GetObjectClass(item);
              jmethodID m = MemberMethod(env, iCls, "getUnlocalizedName", "()Ljava/lang/String;");
              if (!m) { env->ExceptionClear(); m = MemberMethod(env, iCls, "func_77658_a", "()Ljava/lang/String;"); }
              if (m) {
                jstring js = (jstring)env->CallObjectMethod(item, m);
                if (js && !env->ExceptionCheck()) {
                  const char* utf = env->GetStringUTFChars(js, nullptr);
                  if (utf) {
                    for (int k = 0; k < nameCount && found < 0; ++k) {
                      if (strstr(utf, nameParts[k])) found = (int)i;
                    }
                    env->ReleaseStringUTFChars(js, utf);
                  }
                } else {
                  env->ExceptionClear();
                }
              } else {
                env->ExceptionClear();
              }
              env->DeleteLocalRef(iCls);
            }
            env->DeleteLocalRef(item);
          }
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(invCls);
      env->DeleteLocalRef(inv);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);
  return found;
}

int FindHotbarWeapon() {
  return FindHotbarWeaponExcluding(-1);
}

int FindHotbarWeaponExcluding(int excludeSlot) {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 64);
  if (!frame.ok) return -1;
  static const char* kWeapons[] = {
    "net/minecraft/item/ItemSword", "net/minecraft/item/ItemAxe",
  };
  const int first = ScanHotbar(env, kWeapons, 2, false, nullptr, 0);
  if (first < 0 || first != excludeSlot) return first;
  // El primero era el actual: buscar el siguiente arma a mano (barrido
  // directo porque ScanHotbar devuelve el primer match).
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return -1; }
  jclass pClass = env->GetObjectClass(player);
  jfieldID fInv = MemberField(env, pClass, "inventory",
                                  "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (!fInv) { env->ExceptionClear(); fInv = MemberField(env, pClass, "bi", "Lwm;"); }
  int found = -1;
  if (fInv) {
    jobject inv = env->GetObjectField(player, fInv);
    if (inv && !env->ExceptionCheck()) {
      jclass invCls = env->GetObjectClass(inv);
      jfieldID fMain = MemberField(env, invCls, "mainInventory", "[Lnet/minecraft/item/ItemStack;");
      if (!fMain) {
        env->ExceptionClear();
        fMain = MemberField(env, invCls, "field_70462_a", "[Lnet/minecraft/item/ItemStack;");
      }
      if (fMain) {
        jobjectArray arr = (jobjectArray)env->GetObjectField(inv, fMain);
        if (arr && !env->ExceptionCheck()) {
          const jsize n = env->GetArrayLength(arr);
          for (jsize i = 0; i < n && i < 9 && found < 0; ++i) {
            if ((int)i == excludeSlot) continue;
            jobject stack = env->GetObjectArrayElement(arr, i);
            if (!stack || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jobject item = StackItem(env, stack);
            env->DeleteLocalRef(stack);
            if (!item) continue;
            if (IsInstance(env, item, "net/minecraft/item/ItemSword") ||
                IsInstance(env, item, "net/minecraft/item/ItemAxe")) {
              found = (int)i;
            }
            env->DeleteLocalRef(item);
          }
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(invCls);
      env->DeleteLocalRef(inv);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);
  return found;
}

int FindHotbarBow() {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 64);
  if (!frame.ok) return -1;
  static const char* kBow[] = { "net/minecraft/item/ItemBow" };
  return ScanHotbar(env, kBow, 1, false, nullptr, 0);
}

// Lee (id, lvl) de cada encantamiento del stack. Vacio si no hay.
static void StackEnchants(JNIEnv* env, jobject stack,
                          std::vector<std::pair<int, int>>& out) {
  out.clear();
  jclass sCls = env->GetObjectClass(stack);
  jmethodID mTags = MemberMethod(env, sCls, "getEnchantmentTagList",
                                     "()Lnet/minecraft/nbt/NBTTagList;");
  if (!mTags) {
    env->ExceptionClear();
    mTags = MemberMethod(env, sCls, "func_77986_q",
                             "()Lnet/minecraft/nbt/NBTTagList;");
  }
  if (!mTags) { env->ExceptionClear(); env->DeleteLocalRef(sCls); return; }
  jobject tags = env->CallObjectMethod(stack, mTags);
  env->DeleteLocalRef(sCls);
  if (!tags || env->ExceptionCheck()) { env->ExceptionClear(); return; }
  jclass tCls = env->GetObjectClass(tags);
  jmethodID mCount = MemberMethod(env, tCls, "tagCount", "()I");
  if (!mCount) { env->ExceptionClear(); mCount = MemberMethod(env, tCls, "func_74770_b", "()I"); }
  jmethodID mAt = MemberMethod(env, tCls, "getCompoundTagAt", "(I)Lnet/minecraft/nbt/NBTTagCompound;");
  if (!mAt) {
    env->ExceptionClear();
    mAt = MemberMethod(env, tCls, "func_150305_b", "(I)Lnet/minecraft/nbt/NBTTagCompound;");
  }
  if (mCount && mAt && !env->ExceptionCheck()) {
    const jint n = env->CallIntMethod(tags, mCount);
    if (!env->ExceptionCheck()) {
      for (jint i = 0; i < n; ++i) {
        jobject cpd = env->CallObjectMethod(tags, mAt, i);
        if (!cpd || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        jclass cCls = env->GetObjectClass(cpd);
        jmethodID mShort = MemberMethod(env, cCls, "getShort", "(Ljava/lang/String;)S");
        if (!mShort) { env->ExceptionClear(); mShort = MemberMethod(env, cCls, "func_74765_d", "(Ljava/lang/String;)S"); }
        if (mShort) {
          jstring jId = env->NewStringUTF("id");
          jstring jLvl = env->NewStringUTF("lvl");
          const int id = (int)env->CallShortMethod(cpd, mShort, jId);
          const int lvl = (int)env->CallShortMethod(cpd, mShort, jLvl);
          if (!env->ExceptionCheck()) out.push_back({id, lvl});
          else env->ExceptionClear();
          env->DeleteLocalRef(jId);
          env->DeleteLocalRef(jLvl);
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(cCls);
        env->DeleteLocalRef(cpd);
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(tCls);
  env->DeleteLocalRef(tags);
}

int FindHotbarEnchanted() {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 128);
  if (!frame.ok) return -1;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return -1; }
  jclass pClass = env->GetObjectClass(player);
  jfieldID fInv = MemberField(env, pClass, "inventory",
                                  "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (!fInv) { env->ExceptionClear(); fInv = MemberField(env, pClass, "bi", "Lwm;"); }
  int best = -1, bestRank = -1, bestLvl = -1;
  if (fInv) {
    jobject inv = env->GetObjectField(player, fInv);
    if (inv && !env->ExceptionCheck()) {
      jclass invCls = env->GetObjectClass(inv);
      jfieldID fMain = MemberField(env, invCls, "mainInventory", "[Lnet/minecraft/item/ItemStack;");
      if (!fMain) {
        env->ExceptionClear();
        fMain = MemberField(env, invCls, "field_70462_a", "[Lnet/minecraft/item/ItemStack;");
      }
      if (fMain) {
        jobjectArray arr = (jobjectArray)env->GetObjectField(inv, fMain);
        if (arr && !env->ExceptionCheck()) {
          const jsize n = env->GetArrayLength(arr);
          std::vector<std::pair<int, int>> enchs;
          for (jsize i = 0; i < n && i < 9; ++i) {
            jobject stack = env->GetObjectArrayElement(arr, i);
            if (!stack || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jobject item = StackItem(env, stack);
            const bool weapon = item && (IsInstance(env, item, "net/minecraft/item/ItemSword") ||
                                         IsInstance(env, item, "net/minecraft/item/ItemAxe"));
            if (weapon) {
              StackEnchants(env, stack, enchs);
              // Ranking Grave: Knockback (19) > Fire Aspect (20) > Sharpness (16).
              for (const auto& e : enchs) {
                int rank = -1;
                if (e.first == 19) rank = 3;
                else if (e.first == 20) rank = 2;
                else if (e.first == 16) rank = 1;
                if (rank > bestRank || (rank == bestRank && e.second > bestLvl)) {
                  bestRank = rank;
                  bestLvl = e.second;
                  best = (int)i;
                }
              }
            }
            if (item) env->DeleteLocalRef(item);
            env->DeleteLocalRef(stack);
          }
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(invCls);
      env->DeleteLocalRef(inv);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pClass);
  env->DeleteLocalRef(player);
  return best;
}

bool IsInWater() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  jfieldID f = MemberField(env, c, "inWater", "Z");
  if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70171_ac", "Z"); }
  bool r = false;
  if (f) {
    r = env->GetBooleanField(player, f) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); r = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return r;
}

// isCollidedHorizontally (field_70123_F): FastLadder solo empuja si hay pared.
bool IsCollidedHorizontally() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  jfieldID f = MemberField(env, c, "isCollidedHorizontally", "Z");
  if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70123_F", "Z"); }
  bool r = false;
  if (f) {
    r = env->GetBooleanField(player, f) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); r = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return r;
}

// entityCollisionReduction (0..1): frenado que aplica el juego cuando otra
// entidad empuja al jugador. AntiPush del JAR la sube (0.5, o 1.0 con Max
// Power) y al apagarse restaura el valor que tenia.
bool GetEntityCollisionReduction(float& value) {
  value = 0.0f;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  jfieldID f = MemberField(env, c, "entityCollisionReduction", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70144_Y", "F"); }
  bool ok = false;
  if (f) {
    value = env->GetFloatField(player, f);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return ok;
}

bool SetEntityCollisionReduction(float value) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  jfieldID f = MemberField(env, c, "entityCollisionReduction", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70144_Y", "F"); }
  bool ok = false;
  if (f) {
    env->SetFloatField(player, f, value);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return ok;
}

// Entity.isInLava() (MCP) / func_180799_ab (SRG): el JAR lo usa como gate.
bool IsInLava() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  jmethodID m = MemberMethod(env, c, "isInLava", "()Z");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_180799_ab", "()Z"); }
  bool r = false;
  if (m) {
    const jboolean v = env->CallBooleanMethod(player, m);
    if (!env->ExceptionCheck()) r = v != 0;
    else env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return r;
}

bool IsOnLadder() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  jmethodID m = MemberMethod(env, c, "isOnLadder", "()Z");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_70617_f_", "()Z"); }
  bool r = false;
  if (m) {
    r = env->CallBooleanMethod(player, m) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); r = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return r;
}

// ===========================================================================
//  CAPA DE RED: retencion entrante sin tocar el pipeline.
// ---------------------------------------------------------------------------
// Grim y otros inspeccionan el pipeline de Netty buscando handlers ajenos
// (la firma clasica de los backtracks inyectados). Aqui no se anade ninguno:
// se usa ChannelConfig.setAutoRead(false) del propio Netty, que pausa las
// lecturas de TCP sin dejar rastro en el pipeline. Riesgo restante: retener
// demasiado (timeouts/keepalive) — por eso los modulos usan ventanas cortas.
// ===========================================================================
static std::mutex s_holdMutex;
static int s_holdCount = 0;

static jobject NetChannel(JNIEnv* env) {
  // NetHandlerPlayClient -> getNetworkManager() -> NetworkManager.channel
  // (MCP + SRG; sin intento obf).
  jobject handler = NetHandlerObj(env);
  if (!handler) return nullptr;

  jclass hCls = env->GetObjectClass(handler);
  jmethodID mMgr = MemberMethod(env, hCls, "getNetworkManager",
                                    "()Lnet/minecraft/network/NetworkManager;");
  if (!mMgr) {
    env->ExceptionClear();
    mMgr = MemberMethod(env, hCls, "func_147298_b",
                            "()Lnet/minecraft/network/NetworkManager;");
  }
  jobject mgr = nullptr;
  if (mMgr) {
    mgr = env->CallObjectMethod(handler, mMgr);
    if (env->ExceptionCheck()) { env->ExceptionClear(); mgr = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(hCls);
  env->DeleteLocalRef(handler);
  if (!mgr) return nullptr;

  jclass mCls = env->GetObjectClass(mgr);
  jfieldID fChan = MemberField(env, mCls, "channel", "Lio/netty/channel/Channel;");
  if (!fChan) {
    env->ExceptionClear();
    fChan = MemberField(env, mCls, "field_150724_d", "Lio/netty/channel/Channel;");
  }
  jobject chan = nullptr;
  if (fChan) {
    chan = env->GetObjectField(mgr, fChan);
    if (env->ExceptionCheck()) { env->ExceptionClear(); chan = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mCls);
  env->DeleteLocalRef(mgr);
  return chan;
}

static bool SetAutoRead(JNIEnv* env, bool read) {
  jobject chan = NetChannel(env);
  if (!chan) return false;
  jclass cCls = env->GetObjectClass(chan);
  jmethodID mCfg = MemberMethod(env, cCls, "config", "()Lio/netty/channel/ChannelConfig;");
  bool ok = false;
  if (mCfg && !env->ExceptionCheck()) {
    jobject cfg = env->CallObjectMethod(chan, mCfg);
    if (cfg && !env->ExceptionCheck()) {
      jclass cfgCls = env->GetObjectClass(cfg);
      jmethodID mAuto = MemberMethod(env, cfgCls, "setAutoRead", "(Z)Lio/netty/channel/ChannelConfig;");
      if (mAuto && !env->ExceptionCheck()) {
        env->CallObjectMethod(cfg, mAuto, (jboolean)read);
        ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(cfgCls);
      env->DeleteLocalRef(cfg);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(cCls);
  env->DeleteLocalRef(chan);
  return ok;
}

bool SetIncomingHeld(bool hold) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;

  std::lock_guard<std::mutex> lock(s_holdMutex);
  const int want = s_holdCount + (hold ? 1 : -1);
  const int next = (std::max)(0, want);
  // Solo se toca el canal en las transiciones 0<->1.
  bool ok = true;
  if ((s_holdCount == 0) != (next == 0)) {
    ok = SetAutoRead(env, next == 0);
  }
  if (ok) s_holdCount = next;
  return ok;
}

void ResetIncomingHold() {
  JNIEnv* env = Env();
  if (env && g_minecraft) {
    LocalFrame frame(env, 32);
    if (frame.ok) {
      std::lock_guard<std::mutex> lock(s_holdMutex);
      if (s_holdCount > 0) {
        if (SetAutoRead(env, true)) s_holdCount = 0;
      }
    }
  } else {
    std::lock_guard<std::mutex> lock(s_holdMutex);
    s_holdCount = 0;
  }
}

bool GetDisplaySize(int& w, int& h) {
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  // El ClassLoader del juego primero (en Lunar el system loader no ve todas las
  // clases); LWJGL esta en el classpath, asi que la via normal tambien vale.
  jclass dpy = FindClassCached(env, "org/lwjgl/opengl/Display");
  if (!dpy) { env->ExceptionClear(); return false; }
  jmethodID mW = StaticMethod(env, dpy, "getWidth", "()I");
  jmethodID mH = StaticMethod(env, dpy, "getHeight", "()I");
  bool ok = false;
  if (mW && mH) {
    w = (int)env->CallStaticIntMethod(dpy, mW);
    h = (int)env->CallStaticIntMethod(dpy, mH);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(dpy);
  return ok && w > 0 && h > 0;
}

float GetFov() {
  if (!g_resolved) return 70.0f;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return 70.0f;
  LocalFrame frame(env, 32);
  if (!frame.ok) return 70.0f;

  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID fSet = MemberField(env, mcCls, "gameSettings", "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) {
    env->ExceptionClear();
    fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");
  }
  float fov = 70.0f;
  if (fSet) {
    jobject gs = env->GetObjectField(g_minecraft, fSet);
    if (gs && !env->ExceptionCheck()) {
      jclass gsCls = env->GetObjectClass(gs);
      jfieldID fFov = MemberField(env, gsCls, "fovSetting", "F");
      if (!fFov) { env->ExceptionClear(); fFov = MemberField(env, gsCls, "field_74334_X", "F"); }
      if (fFov) {
        fov = env->GetFloatField(gs, fFov);
        if (env->ExceptionCheck() || fov < 30.0f || fov > 110.0f) {
          env->ExceptionClear();
          fov = 70.0f;
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(gsCls);
      env->DeleteLocalRef(gs);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return fov;
}

// ===========================================================================
//  ENVIO DE PAQUETES (solo construir + addToSendQueue; jamas se intercepta o
//  cancela nada: el pipeline queda intacto).
// ===========================================================================

static bool SendPacket(JNIEnv* env, jobject packet) {
  if (!packet) return false;
  jobject handler = NetHandlerObj(env);
  if (!handler) return false;
  jclass hCls = env->GetObjectClass(handler);
  jmethodID m = MemberMethod(env, hCls, "addToSendQueue", "(Lnet/minecraft/network/Packet;)V");
  if (!m) {
    env->ExceptionClear();
    m = MemberMethod(env, hCls, "func_147297_a", "(Lnet/minecraft/network/Packet;)V");
  }
  bool ok = false;
  if (m) {
    env->CallVoidMethod(handler, m, packet);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(hCls);
  env->DeleteLocalRef(handler);
  return ok;
}

bool SendHeldChange(int slot) {
  if (!g_resolved || slot < 0 || slot > 8) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jclass c09 = CachedClass(env, "net/minecraft/network/play/client/C09PacketHeldItemChange");
  if (!c09) return false;
  jmethodID ctor = MemberMethod(env, c09, "<init>", "(I)V");
  if (!ctor || env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  jobject pkt = env->NewObject(c09, ctor, (jint)slot);
  if (!pkt || env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  const bool ok = SendPacket(env, pkt);
  env->DeleteLocalRef(pkt);
  return ok;
}

bool SetItemInUse(int useTicks) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  // ItemStack en mano para setItemInUse(stack, ticks).
  jobject stack = EquippedStack(env, player);
  bool ok = false;
  if (stack) {
    jclass pCls = env->GetObjectClass(player);
    jmethodID m = MemberMethod(env, pCls, "setItemInUse",
                                   "(Lnet/minecraft/item/ItemStack;I)V");
    if (!m) { env->ExceptionClear(); m = MemberMethod(env, pCls, "func_71008_a", "(Lnet/minecraft/item/ItemStack;I)V"); }
    // En obf el descriptor lleva clases cortas: ultimo intento generico.
    if (!m) {
      env->ExceptionClear();
      m = MemberMethod(env, pCls, "func_71008_a", "(Lzx;I)V");
    }
    if (m) {
      env->CallVoidMethod(player, m, stack, (jint)useTicks);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pCls);
    env->DeleteLocalRef(stack);
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool ClearItemInUse() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jmethodID m = MemberMethod(env, pCls, "clearItemInUse", "()V");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, pCls, "func_71034_by", "()V"); }
  bool ok = false;
  if (m) {
    env->CallVoidMethod(player, m);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

// C08PacketPlayerBlockPlacement(ItemStack): paquete de "empezar a usar item".
//
// Es el mecanismo del modo Lag de Vape 4.21, verificado en su propio bytecode
// (gg/vape/module/combat/BlockHit.class del Vape421Native.dll: cancela todo
// C07PacketPlayerDigging RELEASE_USE_ITEM saliente para que el servidor nunca vea
// que sueltas). Aqui se consigue lo mismo SIN interceptar paquetes: mandamos el
// C08 a mano y NO tocamos el estado del cliente, asi que el juego nunca genera su
// propio C07 y el servidor permanece bloqueado hasta que llamemos a
// SendReleaseUse(). Ventaja: el cliente sigue a velocidad normal (igual que en el
// Vape) y no queda ningun estado local desincronizado.
bool SendUseItemBlock() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject stack = EquippedStack(env, player);
  bool ok = false;
  if (stack) {
    jclass c08 = CachedClass(env, "net/minecraft/network/play/client/C08PacketPlayerBlockPlacement");
    if (c08) {
      jmethodID ctor = MemberMethod(env, c08, "<init>", "(Lnet/minecraft/item/ItemStack;)V");
      if (!ctor) { env->ExceptionClear(); ctor = MemberMethod(env, c08, "<init>", "(Lzx;)V"); }
      if (ctor && !env->ExceptionCheck()) {
        jobject pkt = env->NewObject(c08, ctor, stack);
        if (pkt && !env->ExceptionCheck()) {
          ok = SendPacket(env, pkt);
          env->DeleteLocalRef(pkt);
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(stack);
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool SendReleaseUse() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jclass c07 = CachedClass(env, "net/minecraft/network/play/client/C07PacketPlayerDigging");
  jclass actCls = CachedClass(env, "net/minecraft/network/play/client/C07PacketPlayerDigging$Action");
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jclass faceCls = CachedClass(env, "net/minecraft/util/EnumFacing");
  if (!c07 || !actCls || !posCls || !faceCls) return false;
  jfieldID fAct = StaticField(env, actCls, "RELEASE_USE_ITEM",
                                        "Lnet/minecraft/network/play/client/C07PacketPlayerDigging$Action;");
  jfieldID fDown = StaticField(env, faceCls, "DOWN", "Lnet/minecraft/util/EnumFacing;");
  jmethodID posCtor = MemberMethod(env, posCls, "<init>", "(III)V");
  jmethodID c07Ctor = MemberMethod(env, c07, "<init>",
      "(Lnet/minecraft/network/play/client/C07PacketPlayerDigging$Action;Lnet/minecraft/util/BlockPos;Lnet/minecraft/util/EnumFacing;)V");
  if (!fAct || !fDown || !posCtor || !c07Ctor || env->ExceptionCheck()) {
    env->ExceptionClear();
    return false;
  }
  jobject pos = env->NewObject(posCls, posCtor, (jint)0, (jint)0, (jint)0);
  if (!pos || env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  jobject act = env->GetStaticObjectField(actCls, fAct);
  jobject down = env->GetStaticObjectField(faceCls, fDown);
  bool ok = false;
  if (act && down && !env->ExceptionCheck()) {
    jobject pkt = env->NewObject(c07, c07Ctor, act, pos, down);
    if (pkt && !env->ExceptionCheck()) {
      ok = SendPacket(env, pkt);
      env->DeleteLocalRef(pkt);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  if (act) env->DeleteLocalRef(act);
  if (down) env->DeleteLocalRef(down);
  env->DeleteLocalRef(pos);
  return ok;
}

bool SendCritPackets() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eCls = env->GetObjectClass(player);
  jfieldID fx = MemberField(env, eCls, "posX", "D");
  jfieldID fy = MemberField(env, eCls, "posY", "D");
  jfieldID fz = MemberField(env, eCls, "posZ", "D");
  if (!fx || !fy || !fz) {
    env->ExceptionClear();
    fx = MemberField(env, eCls, "s", "D");
    fy = MemberField(env, eCls, "t", "D");
    fz = MemberField(env, eCls, "u", "D");
  }
  bool ok = false;
  if (fx && fy && fz) {
    const double x = env->GetDoubleField(player, fx);
    const double y = env->GetDoubleField(player, fy);
    const double z = env->GetDoubleField(player, fz);
    if (!env->ExceptionCheck()) {
      jclass c04 = CachedClass(env, "net/minecraft/network/play/client/C03PacketPlayer$C04PacketPlayerPosition");
      if (c04) {
        jmethodID ctor = MemberMethod(env, c04, "<init>", "(DDDZ)V");
        if (ctor && !env->ExceptionCheck()) {
          jobject p1 = env->NewObject(c04, ctor, x, y + 0.0625, z, (jboolean)false);
          jobject p2 = env->NewObject(c04, ctor, x, y, z, (jboolean)false);
          if (p1 && p2 && !env->ExceptionCheck()) {
            ok = SendPacket(env, p1) && SendPacket(env, p2);
          } else {
            env->ExceptionClear();
          }
          if (p1) env->DeleteLocalRef(p1);
          if (p2) env->DeleteLocalRef(p2);
        } else {
          env->ExceptionClear();
        }
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(eCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool GetBowCharge(int& ticks) {
  ticks = -1;
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jmethodID m = MemberMethod(env, pCls, "getItemInUseCount", "()I");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, pCls, "func_71057_bx", "()I"); }
  bool ok = false;
  if (m) {
    const int count = (int)env->CallIntMethod(player, m);
    if (!env->ExceptionCheck()) {
      ticks = 72000 - count;
      ok = true;
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool StopUsingItem() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  // playerController.onStoppedUsingItem()
  jobject pc = PlayerControllerObj(env);
  bool ok = false;
  if (pc) {
    jclass pcCls = env->GetObjectClass(pc);
    jmethodID m = MemberMethod(env, pcCls, "onStoppedUsingItem", "()V");
    if (!m) { env->ExceptionClear(); m = MemberMethod(env, pcCls, "func_71034_by", "()V"); }
    if (m) {
      env->CallVoidMethod(pc, m);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pcCls);
    env->DeleteLocalRef(pc);
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool ClearClickDelay() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID f = MemberField(env, mcCls, "leftClickCounter", "I");
  if (!f) { env->ExceptionClear(); f = MemberField(env, mcCls, "field_71429_W", "I"); }
  bool ok = false;
  if (f) {
    if (env->GetIntField(g_minecraft, f) > 0) env->SetIntField(g_minecraft, f, (jint)0);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return ok;
}

int GetLeftClickCounter() {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID f = MemberField(env, mcCls, "leftClickCounter", "I");
  if (!f) { env->ExceptionClear(); f = MemberField(env, mcCls, "field_71429_W", "I"); }
  int value = -1;
  if (f) {
    value = (int)env->GetIntField(g_minecraft, f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); value = -1; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return value;
}

bool ClearBlockDelay() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject pc = PlayerControllerObj(env);
  bool ok = false;
  if (pc) {
    jclass pcCls = env->GetObjectClass(pc);
    jfieldID f = MemberField(env, pcCls, "blockHitDelay", "I");
    if (!f) { env->ExceptionClear(); f = MemberField(env, pcCls, "field_78778_j", "I"); }
    if (f) {
      if (env->GetIntField(pc, f) > 0) env->SetIntField(pc, f, (jint)0);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pcCls);
    env->DeleteLocalRef(pc);
  }
  return ok;
}

bool GetBlockDelay(int& delay) {
  delay = 0;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject pc = PlayerControllerObj(env);
  bool ok = false;
  if (pc) {
    jclass pcCls = env->GetObjectClass(pc);
    jfieldID f = MemberField(env, pcCls, "blockHitDelay", "I");
    if (!f) { env->ExceptionClear(); f = MemberField(env, pcCls, "field_78778_j", "I"); }
    if (f) {
      delay = env->GetIntField(pc, f);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pcCls);
    env->DeleteLocalRef(pc);
  }
  return ok;
}

bool SetBlockDelay(int delay) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject pc = PlayerControllerObj(env);
  bool ok = false;
  if (pc) {
    jclass pcCls = env->GetObjectClass(pc);
    jfieldID f = MemberField(env, pcCls, "blockHitDelay", "I");
    if (!f) { env->ExceptionClear(); f = MemberField(env, pcCls, "field_78778_j", "I"); }
    if (f) {
      env->SetIntField(pc, f, (jint)delay);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pcCls);
    env->DeleteLocalRef(pc);
  }
  return ok;
}

// ---------------------------------------------------------------------------
// Sneak KeyBinding por FORMA (vanilla ofuscado / Lunar).
//
// SetMoveKey solo prueba nombres MCP/SRG con firma MCP: en ofuscado el campo
// gameSettings, el keyBindSneak y la clase KeyBinding van renombrados y la
// firma tampoco coincide, así que SetSneakKey devolvía false SIEMPRE y el
// SafeWalk caía al plan B (flag visual + freno): no hacía FastBridge real.
//
// Resolución (una vez por sesión, cacheada en g_sneakBind):
//  1) gameSettings: nombres MCP/SRG; si no, tipo que contenga "GameSettings";
//     si no, heurística notch: el campo objeto cuya clase declara >=6 campos
//     del MISMO tipo objeto (los ~10 keyBinds; ninguna otra settings tiene
//     esa forma). Ese tipo repetido es la clase KeyBinding.
//  2) sneak: nombres MCP/SRG; si no, el candidato KeyBinding cuyo keyCode
//     leído sea un código de sneak físico (LCtrl=29, LShift=42, RShift=54).
//     Cubre el default; con sneak reasignado a otra tecla no matchea y se
//     mantiene el comportamiento anterior (fail-open, sin crash).
//  3) pressed: campo boolean (único, o por nombre); setKeyBindState: método
//     estático (IZ)V buscado por descriptor (los descriptores no se ofuscan
//     en forma: "(IZ)V" es igual en todos los esquemas).
// ---------------------------------------------------------------------------
struct SneakBinding {
  bool ok = false;
  jfieldID fSettings = nullptr;
  jfieldID fSneak = nullptr;
  jclass kbClass = nullptr; // global ref
  jfieldID fPressed = nullptr;
  jmethodID mState = nullptr;
  jint code = -1;
};
static SneakBinding g_sneakBind;
static bool g_sneakBindTried = false;
static std::string g_sneakHow = "no";

const char* SneakHow() { return g_sneakHow.c_str(); }

static jobjectArray DeclaredFieldsOf(JNIEnv* env, jclass cls) {
  jclass cCls = FindClassCached(env, "java/lang/Class");
  if (!cCls) return nullptr;
  jmethodID mGF = MemberMethod(env, cCls, "getDeclaredFields", "()[Ljava/lang/reflect/Field;");
  jobjectArray arr = nullptr;
  if (mGF && !env->ExceptionCheck()) {
    arr = (jobjectArray)env->CallObjectMethod(cls, mGF);
    if (env->ExceptionCheck()) { env->ExceptionClear(); arr = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(cCls);
  return arr;
}

static void MakeAccessible(JNIEnv* env, jobject f) {
  jclass accCls = FindClassCached(env, "java/lang/reflect/AccessibleObject");
  if (!accCls) return;
  jmethodID mAcc = MemberMethod(env, accCls, "setAccessible", "(Z)V");
  if (mAcc && !env->ExceptionCheck()) {
    env->CallVoidMethod(f, mAcc, (jboolean)true);
    if (env->ExceptionCheck()) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(accCls);
}

static std::string FieldTypeName(JNIEnv* env, jobject f) {
  std::string out;
  jclass fCls = FindClassCached(env, "java/lang/reflect/Field");
  if (!fCls) return out;
  jmethodID mGT = MemberMethod(env, fCls, "getType", "()Ljava/lang/Class;");
  jobject t = (mGT && !env->ExceptionCheck()) ? env->CallObjectMethod(f, mGT) : nullptr;
  if (env->ExceptionCheck() || !t) { env->ExceptionClear(); env->DeleteLocalRef(fCls); return out; }
  jclass cCls = FindClassCached(env, "java/lang/Class");
  jmethodID mTN = cCls ? MemberMethod(env, cCls, "getName", "()Ljava/lang/String;") : nullptr;
  if (mTN && !env->ExceptionCheck()) {
    jstring js = (jstring)env->CallObjectMethod(t, mTN);
    if (js && !env->ExceptionCheck()) {
      const char* u = env->GetStringUTFChars(js, nullptr);
      if (u) { out = u; env->ReleaseStringUTFChars(js, u); }
    } else {
      env->ExceptionClear();
    }
    if (js) env->DeleteLocalRef(js);
  } else {
    env->ExceptionClear();
  }
  if (cCls) env->DeleteLocalRef(cCls);
  env->DeleteLocalRef(t);
  env->DeleteLocalRef(fCls);
  return out;
}

static bool IsPrimitiveType(const std::string& tn) {
  return tn == "boolean" || tn == "byte" || tn == "char" || tn == "short" ||
         tn == "int" || tn == "long" || tn == "float" || tn == "double" || tn == "void";
}

// true si el Field reflejado es estático (leerlo con GetObjectField es
// comportamiento indefinido y puede tumbar la JVM: siempre filtrar antes de
// GetObjectField sobre campos descubiertos por forma).
static bool IsStaticField(JNIEnv* env, jobject f) {
  jclass fCls = FindClassCached(env, "java/lang/reflect/Field");
  if (!fCls) return true; // ante la duda, no tocar
  jmethodID mGM = MemberMethod(env, fCls, "getModifiers", "()I");
  bool isStatic = true;
  if (mGM && !env->ExceptionCheck()) {
    const jint mo = env->CallIntMethod(f, mGM);
    if (!env->ExceptionCheck()) {
      jclass modCls = FindClassCached(env, "java/lang/reflect/Modifier");
      jmethodID mIsS =
          modCls ? StaticMethod(env, modCls, "isStatic", "(I)Z") : nullptr;
      if (mIsS && !env->ExceptionCheck())
        isStatic = env->CallStaticBooleanMethod(modCls, mIsS, mo) != 0;
      else
        env->ExceptionClear();
      if (modCls) env->DeleteLocalRef(modCls);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(fCls);
  return isStatic;
}

// Métodos de instancia ()I de una clase (candidatos a getKeyCode), por forma.
static std::vector<jobject> NoArgIntMethods(JNIEnv* env, jclass cls) {
  std::vector<jobject> out;
  jclass cCls = FindClassCached(env, "java/lang/Class");
  if (!cCls) return out;
  jmethodID mGM = MemberMethod(env, cCls, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;");
  jobjectArray arr = (mGM && !env->ExceptionCheck())
                         ? (jobjectArray)env->CallObjectMethod(cls, mGM)
                         : nullptr;
  if (env->ExceptionCheck() || !arr) { env->ExceptionClear(); env->DeleteLocalRef(cCls); return out; }
  jclass mCls = FindClassCached(env, "java/lang/reflect/Method");
  jmethodID mMods = mCls ? MemberMethod(env, mCls, "getModifiers", "()I") : nullptr;
  jmethodID mParams =
      mCls ? MemberMethod(env, mCls, "getParameterCount", "()I") : nullptr;
  jmethodID mRet = mCls ? MemberMethod(env, mCls, "getReturnType", "()Ljava/lang/Class;") : nullptr;
  jclass modCls = FindClassCached(env, "java/lang/reflect/Modifier");
  jmethodID mIsS =
      modCls ? StaticMethod(env, modCls, "isStatic", "(I)Z") : nullptr;
  if (mMods && mParams && mRet && mIsS && !env->ExceptionCheck()) {
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n; ++i) {
      jobject m = env->GetObjectArrayElement(arr, i);
      if (!m || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      const jint mo = env->CallIntMethod(m, mMods);
      bool isStatic = false;
      if (!env->ExceptionCheck())
        isStatic = env->CallStaticBooleanMethod(modCls, mIsS, mo) != 0;
      else
        env->ExceptionClear();
      const jint pc = !env->ExceptionCheck() ? env->CallIntMethod(m, mParams) : -1;
      if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(m); continue; }
      bool retInt = false;
      if (!isStatic && pc == 0) {
        jobject rt = env->CallObjectMethod(m, mRet);
        if (rt && !env->ExceptionCheck()) {
          jmethodID mTN = MemberMethod(env, env->GetObjectClass(rt), "getName", "()Ljava/lang/String;");
          if (mTN) {
            jstring js = (jstring)env->CallObjectMethod(rt, mTN);
            if (js && !env->ExceptionCheck()) {
              const char* u = env->GetStringUTFChars(js, nullptr);
              retInt = u && std::string(u) == "int";
              if (u) env->ReleaseStringUTFChars(js, u);
            } else {
              env->ExceptionClear();
            }
            if (js) env->DeleteLocalRef(js);
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(rt);
        } else {
          env->ExceptionClear();
        }
      }
      if (retInt) out.push_back(m);
      else env->DeleteLocalRef(m);
    }
  } else {
    env->ExceptionClear();
  }
  if (modCls) env->DeleteLocalRef(modCls);
  if (mCls) env->DeleteLocalRef(mCls);
  env->DeleteLocalRef(arr);
  env->DeleteLocalRef(cCls);
  return out;
}

// Método estático (IZ)V de una clase (setKeyBindState), por descriptor.
static jmethodID StaticIZMethod(JNIEnv* env, jclass cls) {
  jmethodID found = nullptr;
  jclass cCls = FindClassCached(env, "java/lang/Class");
  if (!cCls) return nullptr;
  jmethodID mGM = MemberMethod(env, cCls, "getDeclaredMethods", "()[Ljava/lang/reflect/Method;");
  jobjectArray arr = (mGM && !env->ExceptionCheck())
                         ? (jobjectArray)env->CallObjectMethod(cls, mGM)
                         : nullptr;
  if (env->ExceptionCheck() || !arr) { env->ExceptionClear(); env->DeleteLocalRef(cCls); return nullptr; }
  jclass mCls = FindClassCached(env, "java/lang/reflect/Method");
  jmethodID mMods = mCls ? MemberMethod(env, mCls, "getModifiers", "()I") : nullptr;
  jmethodID mParams = mCls ? MemberMethod(env, mCls, "getParameterCount", "()I") : nullptr;
  jmethodID mRet = mCls ? MemberMethod(env, mCls, "getReturnType", "()Ljava/lang/Class;") : nullptr;
  jclass modCls = FindClassCached(env, "java/lang/reflect/Modifier");
  jmethodID mIsS = modCls ? StaticMethod(env, modCls, "isStatic", "(I)Z") : nullptr;
  jclass parCls = FindClassCached(env, "java/lang/reflect/Parameter");
  if (mMods && mParams && mRet && mIsS && !env->ExceptionCheck()) {
    const jsize n = env->GetArrayLength(arr);
    for (jsize i = 0; i < n && !found; ++i) {
      jobject m = env->GetObjectArrayElement(arr, i);
      if (!m || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      MakeAccessible(env, m);
      const jint mo = env->CallIntMethod(m, mMods);
      bool isStatic = false;
      if (!env->ExceptionCheck())
        isStatic = env->CallStaticBooleanMethod(modCls, mIsS, mo) != 0;
      else
        env->ExceptionClear();
      const jint pc = !env->ExceptionCheck() ? env->CallIntMethod(m, mParams) : -1;
      if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(m); continue; }
      if (isStatic && pc == 2) {
        // Tipos (int, boolean): getParameterTypes()[0]=int, [1]=boolean.
        jmethodID mPT = MemberMethod(env, mCls, "getParameterTypes", "()[Ljava/lang/Class;");
        bool match = false;
        if (mPT && !env->ExceptionCheck()) {
          jobjectArray pt = (jobjectArray)env->CallObjectMethod(m, mPT);
          if (pt && !env->ExceptionCheck() && env->GetArrayLength(pt) == 2) {
            jobject p0 = env->GetObjectArrayElement(pt, 0);
            jobject p1 = env->GetObjectArrayElement(pt, 1);
            jmethodID mTN0 = p0 ? MemberMethod(env, env->GetObjectClass(p0), "getName", "()Ljava/lang/String;") : nullptr;
            jmethodID mTN1 = p1 ? MemberMethod(env, env->GetObjectClass(p1), "getName", "()Ljava/lang/String;") : nullptr;
            std::string n0, n1;
            if (mTN0 && mTN1 && !env->ExceptionCheck()) {
              jstring j0 = (jstring)env->CallObjectMethod(p0, mTN0);
              jstring j1 = (jstring)env->CallObjectMethod(p1, mTN1);
              if (j0 && !env->ExceptionCheck()) {
                const char* u = env->GetStringUTFChars(j0, nullptr);
                if (u) { n0 = u; env->ReleaseStringUTFChars(j0, u); }
              } else env->ExceptionClear();
              if (j1 && !env->ExceptionCheck()) {
                const char* u = env->GetStringUTFChars(j1, nullptr);
                if (u) { n1 = u; env->ReleaseStringUTFChars(j1, u); }
              } else env->ExceptionClear();
              if (j0) env->DeleteLocalRef(j0);
              if (j1) env->DeleteLocalRef(j1);
            } else env->ExceptionClear();
            match = (n0 == "int" && n1 == "boolean");
            if (p0) env->DeleteLocalRef(p0);
            if (p1) env->DeleteLocalRef(p1);
            env->DeleteLocalRef(pt);
          } else env->ExceptionClear();
        } else env->ExceptionClear();
        // Retorno void.
        bool retVoid = false;
        if (match) {
          jobject rt = env->CallObjectMethod(m, mRet);
          if (rt && !env->ExceptionCheck()) {
            jmethodID mTN = MemberMethod(env, env->GetObjectClass(rt), "getName", "()Ljava/lang/String;");
            if (mTN) {
              jstring js = (jstring)env->CallObjectMethod(rt, mTN);
              if (js && !env->ExceptionCheck()) {
                const char* u = env->GetStringUTFChars(js, nullptr);
                retVoid = u && std::string(u) == "void";
                if (u) env->ReleaseStringUTFChars(js, u);
              } else env->ExceptionClear();
              if (js) env->DeleteLocalRef(js);
            } else env->ExceptionClear();
            env->DeleteLocalRef(rt);
          } else env->ExceptionClear();
        }
        if (match && retVoid) {
          jmethodID mid = env->FromReflectedMethod(m);
          if (mid && !env->ExceptionCheck()) found = mid;
          else env->ExceptionClear();
        }
      }
      env->DeleteLocalRef(m);
    }
  } else {
    env->ExceptionClear();
  }
  if (parCls) env->DeleteLocalRef(parCls);
  if (modCls) env->DeleteLocalRef(modCls);
  if (mCls) env->DeleteLocalRef(mCls);
  env->DeleteLocalRef(arr);
  env->DeleteLocalRef(cCls);
  return found;
}

static bool ResolveSneakBinding(JNIEnv* env) {
  if (g_sneakBindTried) return g_sneakBind.ok;
  g_sneakBindTried = true;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  if (!mcCls) return false;

  // 1) Campo settings en Minecraft.
  jfieldID fSettings = MemberField(env, mcCls, "gameSettings", "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSettings) {
    env->ExceptionClear();
    fSettings = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");
  }
  std::string kbType;
  if (!fSettings) {
    env->ExceptionClear();
    jobjectArray arr = DeclaredFieldsOf(env, mcCls);
    if (arr && !env->ExceptionCheck()) {
      const jsize n = env->GetArrayLength(arr);
      // a) por nombre de tipo (MCP/SRG sin firma hardcodeada).
      for (jsize i = 0; i < n && !fSettings; ++i) {
        jobject f = env->GetObjectArrayElement(arr, i);
        if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (FieldTypeName(env, f).find("GameSettings") != std::string::npos) {
          MakeAccessible(env, f);
          jfieldID fid = env->FromReflectedField(f);
          if (fid && !env->ExceptionCheck()) fSettings = fid;
          else env->ExceptionClear();
        }
        env->DeleteLocalRef(f);
      }
      // b) heurística notch: clase con >=6 campos de instancia del mismo tipo
      // objeto (se omiten estáticos: GetObjectField sobre un estático es
      // indefinido y puede crashear).
      for (jsize i = 0; i < n && !fSettings; ++i) {
        jobject f = env->GetObjectArrayElement(arr, i);
        if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        const std::string tn = FieldTypeName(env, f);
        if (!tn.empty() && !IsPrimitiveType(tn) && !IsStaticField(env, f)) {
          MakeAccessible(env, f);
          jfieldID fid = env->FromReflectedField(f);
          jobject val = (fid && !env->ExceptionCheck())
                            ? env->GetObjectField(g_minecraft, fid)
                            : nullptr;
          if (env->ExceptionCheck()) { env->ExceptionClear(); val = nullptr; }
          if (val) {
            jclass vc = env->GetObjectClass(val);
            jobjectArray sub = DeclaredFieldsOf(env, vc);
            if (sub && !env->ExceptionCheck()) {
              std::map<std::string, int> freq;
              const jsize m = env->GetArrayLength(sub);
              for (jsize k = 0; k < m; ++k) {
                jobject sf = env->GetObjectArrayElement(sub, k);
                if (!sf || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
                const std::string st = FieldTypeName(env, sf);
                if (!st.empty() && !IsPrimitiveType(st)) freq[st]++;
                env->DeleteLocalRef(sf);
              }
              for (const auto& kv : freq) {
                if (kv.second >= 6) {
                  fSettings = fid;
                  kbType = kv.first;
                  break;
                }
              }
              env->DeleteLocalRef(sub);
            } else {
              env->ExceptionClear();
            }
            env->DeleteLocalRef(vc);
            env->DeleteLocalRef(val);
          }
          if (!fSettings) env->ExceptionClear();
        }
        env->DeleteLocalRef(f);
      }
      env->DeleteLocalRef(arr);
    } else {
      env->ExceptionClear();
    }
  }
  if (!fSettings) { env->DeleteLocalRef(mcCls); return false; }

  jobject gs = env->GetObjectField(g_minecraft, fSettings);
  if (env->ExceptionCheck() || !gs) { env->ExceptionClear(); env->DeleteLocalRef(mcCls); return false; }
  jclass gsCls = env->GetObjectClass(gs);

  // 2) Campo sneak en settings.
  jfieldID fSneak = MemberField(env, gsCls, "keyBindSneak", "Lnet/minecraft/client/settings/KeyBinding;");
  if (!fSneak) {
    env->ExceptionClear();
    fSneak = MemberField(env, gsCls, "field_74311_E", "Lnet/minecraft/client/settings/KeyBinding;");
  }
  if (!fSneak) {
    env->ExceptionClear();
    if (kbType.empty()) {
      // Deducir el tipo KeyBinding: el tipo objeto más repetido en settings.
      jobjectArray arr = DeclaredFieldsOf(env, gsCls);
      if (arr && !env->ExceptionCheck()) {
        std::map<std::string, int> freq;
        const jsize n = env->GetArrayLength(arr);
        for (jsize i = 0; i < n; ++i) {
          jobject f = env->GetObjectArrayElement(arr, i);
          if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
          const std::string st = FieldTypeName(env, f);
          if (!st.empty() && !IsPrimitiveType(st)) freq[st]++;
          env->DeleteLocalRef(f);
        }
        int best = 0;
        for (const auto& kv : freq)
          if (kv.second > best) { best = kv.second; kbType = kv.first; }
        if (best < 6) kbType.clear();
        env->DeleteLocalRef(arr);
      } else {
        env->ExceptionClear();
      }
    }
    // Candidatos del tipo KeyBinding: el que tenga keyCode de sneak físico.
    // LCtrl=29, LShift=42, RShift=54 (default; con sneak reasignado no hay
    // match y se conserva el comportamiento anterior).
    static const jint kSneakCodes[] = {29, 42, 54};
    if (!kbType.empty()) {
      jobjectArray arr = DeclaredFieldsOf(env, gsCls);
      if (arr && !env->ExceptionCheck()) {
        const jsize n = env->GetArrayLength(arr);
        for (jsize i = 0; i < n && !fSneak; ++i) {
          jobject f = env->GetObjectArrayElement(arr, i);
          if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
          bool isKb = FieldTypeName(env, f) == kbType && !IsStaticField(env, f);
          jfieldID fid = nullptr;
          jobject val = nullptr;
          if (isKb) {
            MakeAccessible(env, f);
            fid = env->FromReflectedField(f);
            if (env->ExceptionCheck() || !fid) { env->ExceptionClear(); fid = nullptr; }
            else {
              val = env->GetObjectField(gs, fid);
              if (env->ExceptionCheck() || !val) { env->ExceptionClear(); val = nullptr; }
            }
          }
          if (val) {
            jclass kc = env->GetObjectClass(val);
            std::vector<jobject> getters = NoArgIntMethods(env, kc);
            for (jobject g : getters) {
              MakeAccessible(env, g);
              jmethodID gm = env->FromReflectedMethod(g);
              jint code = -1;
              if (gm && !env->ExceptionCheck()) {
                code = env->CallIntMethod(val, gm);
                if (env->ExceptionCheck()) { env->ExceptionClear(); code = -1; }
              } else {
                env->ExceptionClear();
              }
              for (jint sc : kSneakCodes) {
                if (code == sc) {
                  fSneak = fid;
                  g_sneakBind.code = code;
                  g_sneakBind.kbClass = (jclass)env->NewGlobalRef(kc);
                  break;
                }
              }
              env->DeleteLocalRef(g);
              if (fSneak) break;
            }
            env->DeleteLocalRef(kc);
            env->DeleteLocalRef(val);
          }
          env->DeleteLocalRef(f);
        }
        env->DeleteLocalRef(arr);
      } else {
        env->ExceptionClear();
      }
    }
  }
  if (!fSneak) {
    env->DeleteLocalRef(gsCls);
    env->DeleteLocalRef(gs);
    env->DeleteLocalRef(mcCls);
    return false;
  }

  // 3) pressed (Z) + setKeyBindState (IZ)V + keyCode para la vía por nombres.
  jobject kb = env->GetObjectField(gs, fSneak);
  if (env->ExceptionCheck() || !kb) {
    env->ExceptionClear();
    env->DeleteLocalRef(gsCls);
    env->DeleteLocalRef(gs);
    env->DeleteLocalRef(mcCls);
    return false;
  }
  jclass kbCls = env->GetObjectClass(kb);
  jfieldID fPressed = MemberField(env, kbCls, "pressed", "Z");
  if (!fPressed) {
    env->ExceptionClear();
    fPressed = MemberField(env, kbCls, "field_74513_e", "Z");
  }
  if (!fPressed) {
    env->ExceptionClear();
    jobjectArray arr = DeclaredFieldsOf(env, kbCls);
    if (arr && !env->ExceptionCheck()) {
      const jsize n = env->GetArrayLength(arr);
      for (jsize i = 0; i < n && !fPressed; ++i) {
        jobject f = env->GetObjectArrayElement(arr, i);
        if (!f || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (FieldTypeName(env, f) == "boolean") {
          MakeAccessible(env, f);
          jfieldID fid = env->FromReflectedField(f);
          if (fid && !env->ExceptionCheck()) fPressed = fid;
          else env->ExceptionClear();
        }
        env->DeleteLocalRef(f);
      }
      env->DeleteLocalRef(arr);
    } else {
      env->ExceptionClear();
    }
  }
  jmethodID mState = StaticMethod(env, kbCls, "setKeyBindState", "(IZ)V");
  if (!mState) {
    env->ExceptionClear();
    mState = StaticMethod(env, kbCls, "func_74510_a", "(IZ)V");
  }
  if (!mState) { env->ExceptionClear(); mState = StaticIZMethod(env, kbCls); }
  if (g_sneakBind.code < 0) {
    jmethodID mCode = MemberMethod(env, kbCls, "getKeyCode", "()I");
    if (!mCode) { env->ExceptionClear(); mCode = MemberMethod(env, kbCls, "func_151463_i", "()I"); }
    if (!mCode) {
      env->ExceptionClear();
      std::vector<jobject> getters = NoArgIntMethods(env, kbCls);
      for (jobject g : getters) {
        MakeAccessible(env, g);
        jmethodID gm = env->FromReflectedMethod(g);
        if (gm && !env->ExceptionCheck()) {
          const jint v = env->CallIntMethod(kb, gm);
          if (!env->ExceptionCheck() && v >= 0 && v <= 255) { mCode = gm; break; }
          env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(g);
      }
    }
    if (mCode) {
      const jint v = env->CallIntMethod(kb, mCode);
      if (!env->ExceptionCheck()) g_sneakBind.code = v;
      else { env->ExceptionClear(); g_sneakBind.code = -1; }
    }
  }
  const bool ok = fPressed && mState && g_sneakBind.code >= 0;
  if (ok) {
    g_sneakBind.fSettings = fSettings;
    g_sneakBind.fSneak = fSneak;
    if (!g_sneakBind.kbClass) g_sneakBind.kbClass = (jclass)env->NewGlobalRef(kbCls);
    g_sneakBind.fPressed = fPressed;
    g_sneakBind.mState = mState;
    g_sneakBind.ok = true;
    g_sneakHow = "shape";
  } else {
    env->ExceptionClear();
    g_sneakHow = "fail";
    if (g_sneakBind.kbClass) { env->DeleteGlobalRef(g_sneakBind.kbClass); g_sneakBind.kbClass = nullptr; }
  }
  env->DeleteLocalRef(kbCls);
  env->DeleteLocalRef(kb);
  env->DeleteLocalRef(gsCls);
  env->DeleteLocalRef(gs);
  env->DeleteLocalRef(mcCls);
  return g_sneakBind.ok;
}

static bool PressSneakResolved(JNIEnv* env, bool down) {
  if (!ResolveSneakBinding(env)) return false;
  jobject gs = env->GetObjectField(g_minecraft, g_sneakBind.fSettings);
  if (env->ExceptionCheck() || !gs) { env->ExceptionClear(); return false; }
  jobject kb = env->GetObjectField(gs, g_sneakBind.fSneak);
  if (env->ExceptionCheck() || !kb) {
    env->ExceptionClear();
    env->DeleteLocalRef(gs);
    return false;
  }
  env->SetBooleanField(kb, g_sneakBind.fPressed, (jboolean)down);
  bool ex = env->ExceptionCheck() != 0;
  if (ex) env->ExceptionClear();
  else {
    env->CallStaticVoidMethod(g_sneakBind.kbClass, g_sneakBind.mState,
                              g_sneakBind.code, (jboolean)down);
    ex = env->ExceptionCheck() != 0;
    if (ex) env->ExceptionClear();
  }
  env->DeleteLocalRef(kb);
  env->DeleteLocalRef(gs);
  return !ex;
}

static bool ReadSneakResolved(JNIEnv* env, bool& down) {
  down = false;
  if (!ResolveSneakBinding(env)) return false;
  jobject gs = env->GetObjectField(g_minecraft, g_sneakBind.fSettings);
  if (env->ExceptionCheck() || !gs) { env->ExceptionClear(); return false; }
  jobject kb = env->GetObjectField(gs, g_sneakBind.fSneak);
  if (env->ExceptionCheck() || !kb) {
    env->ExceptionClear();
    env->DeleteLocalRef(gs);
    return false;
  }
  down = env->GetBooleanField(kb, g_sneakBind.fPressed) != 0;
  const bool ex = env->ExceptionCheck() != 0;
  if (ex) env->ExceptionClear();
  env->DeleteLocalRef(kb);
  env->DeleteLocalRef(gs);
  return !ex;
}

// Pulsa/suelta una tecla de movimiento del juego: KeyBinding.pressed +
// setKeyBindState(keyCode, down) para que el juego lo vea como input real.
static bool SetMoveKey(JNIEnv* env, const char* mcp, const char* srg, bool down) {
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID fSet = MemberField(env, mcCls, "gameSettings", "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) {
    env->ExceptionClear();
    fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");
  }
  bool ok = false;
  if (fSet) {
    jobject gs = env->GetObjectField(g_minecraft, fSet);
    if (gs && !env->ExceptionCheck()) {
      jclass gsCls = env->GetObjectClass(gs);
      jfieldID fKey = MemberField(env, gsCls, mcp, "Lnet/minecraft/client/settings/KeyBinding;");
      if (!fKey) { env->ExceptionClear(); fKey = MemberField(env, gsCls, srg, "Lnet/minecraft/client/settings/KeyBinding;"); }
      if (fKey) {
        jobject kb = env->GetObjectField(gs, fKey);
        if (kb && !env->ExceptionCheck()) {
          jclass kbCls = env->GetObjectClass(kb);
          jfieldID fPressed = MemberField(env, kbCls, "pressed", "Z");
          if (!fPressed) { env->ExceptionClear(); fPressed = MemberField(env, kbCls, "field_74513_e", "Z"); }
          jmethodID mCode = MemberMethod(env, kbCls, "getKeyCode", "()I");
          if (!mCode) { env->ExceptionClear(); mCode = MemberMethod(env, kbCls, "func_151463_i", "()I"); }
          jmethodID mState = StaticMethod(env, kbCls, "setKeyBindState", "(IZ)V");
          if (!mState) { env->ExceptionClear(); mState = StaticMethod(env, kbCls, "func_74510_a", "(IZ)V"); }
          if (fPressed && mCode && mState) {
            const jint code = env->CallIntMethod(kb, mCode);
            if (!env->ExceptionCheck()) {
              env->SetBooleanField(kb, fPressed, (jboolean)down);
              env->CallStaticVoidMethod(kbCls, mState, code, (jboolean)down);
              ok = !env->ExceptionCheck();
              if (!ok) env->ExceptionClear();
            } else {
              env->ExceptionClear();
            }
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(kbCls);
          env->DeleteLocalRef(kb);
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(gsCls);
      env->DeleteLocalRef(gs);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return ok;
}

bool SetForwardKey(bool down) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveKey(env, "keyBindForward", "field_74351_w", down);
}

bool SetBackKey(bool down) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveKey(env, "keyBindBack", "field_74368_y", down);
}

// keyBindLeft 1.8.9: MCP "keyBindLeft", SRG "field_74370_x".
bool SetLeftKey(bool down) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveKey(env, "keyBindLeft", "field_74370_x", down);
}

// keyBindRight 1.8.9: MCP "keyBindRight", SRG "field_74366_z".
bool SetRightKey(bool down) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveKey(env, "keyBindRight", "field_74366_z", down);
}

// keyBindJump 1.8.9: MCP "keyBindJump", SRG "field_74314_A".
bool SetJumpKey(bool down) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveKey(env, "keyBindJump", "field_74314_A", down);
}

// Teletransporte: posX/Y/Z + prevPosX/Y/Z (evita el barrido de interpolacion).
bool SetPlayerPosition(double x, double y, double z) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  const char* names[3][2] = { {"posX", "prevPosX"}, {"posY", "prevPosY"}, {"posZ", "prevPosZ"} };
  const char* srg[3][2] = { {"field_70165_t", "field_70169_q"}, {"field_70163_u", "field_70167_r"}, {"field_70161_v", "field_70166_s"} };
  const double v[3] = { x, y, z };
  bool ok = true;
  for (int i = 0; i < 3 && ok; ++i) {
    jfieldID f = MemberField(env, c, names[i][0], "D");
    if (!f) { env->ExceptionClear(); f = MemberField(env, c, srg[i][0], "D"); }
    jfieldID fp = MemberField(env, c, names[i][1], "D");
    if (!fp) { env->ExceptionClear(); fp = MemberField(env, c, srg[i][1], "D"); }
    if (!f || !fp) { env->ExceptionClear(); ok = false; break; }
    env->SetDoubleField(player, f, v[i]);
    env->SetDoubleField(player, fp, v[i]);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return ok;
}

// Instancia de bloque por nombre de clase (BlockStairs/BlockSlab...).
bool IsBlockInstanceAt(int x, int y, int z, const char* className) {
  if (!g_resolved || !g_minecraft || !className) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  jclass wantCls = CachedClass(env, className);
  if (!posCtor || !wantCls) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }
  jobject bp = env->NewObject(posCls, posCtor, (jint)x, (jint)y, (jint)z);
  if (!bp || env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }
  jclass wCls = env->GetObjectClass(world);
  jmethodID mState = MemberMethod(env, wCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
  if (!mState) { env->ExceptionClear(); mState = MemberMethod(env, wCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;"); }
  jclass stCls = CachedClass(env, "net/minecraft/block/state/IBlockState");
  jmethodID mBlock = stCls ? MemberMethod(env, stCls, "getBlock", "()Lnet/minecraft/block/Block;") : nullptr;
  if (!mBlock) { env->ExceptionClear(); mBlock = stCls ? MemberMethod(env, stCls, "func_177230_c", "()Lnet/minecraft/block/Block;") : nullptr; }
  bool match = false;
  if (mState && mBlock) {
    jobject state = env->CallObjectMethod(world, mState, bp);
    if (state && !env->ExceptionCheck()) {
      jobject blk = env->CallObjectMethod(state, mBlock);
      if (blk && !env->ExceptionCheck()) {
        match = env->IsInstanceOf(blk, wantCls) != 0;
        env->DeleteLocalRef(blk);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(state);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(wCls);
  env->DeleteLocalRef(bp);
  env->DeleteLocalRef(world);
  return match;
}

// keyBindSprint 1.8.9: MCP "keyBindSprint", SRG "field_151444_V".
bool SetSprintKey(bool down) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveKey(env, "keyBindSprint", "field_151444_V", down);
}

// keyBindUseItem 1.8.9: MCP "keyBindUseItem", SRG "field_74356_AQ".
bool SetUseKey(bool down) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveKey(env, "keyBindUseItem", "field_74356_AQ", down);
}

// Estado fisico de una tecla bindeada (misma via que SneakPhysicalState, pero
// parametrizada): lee el keyCode del KeyBinding y pregunta a LWJGL. Se usa para
// devolver la tecla a lo que tiene el teclado al soltar nuestro pulso.
int BoundKeyPhysicalState(const char* mcpField, const char* srgField) {
  if (!g_resolved || !g_minecraft) return -1;
  JNIEnv* env = Env();
  if (!env) return -1;
  LocalFrame frame(env, 32);
  if (!frame.ok) return -1;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID fSet = MemberField(env, mcCls, "gameSettings", "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) { env->ExceptionClear(); fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;"); }
  if (!fSet) { env->ExceptionClear(); env->DeleteLocalRef(mcCls); return -1; }
  jobject gs = env->GetObjectField(g_minecraft, fSet);
  if (env->ExceptionCheck() || !gs) { env->ExceptionClear(); env->DeleteLocalRef(mcCls); return -1; }
  jclass gsCls = env->GetObjectClass(gs);
  jfieldID fKey = MemberField(env, gsCls, mcpField, "Lnet/minecraft/client/settings/KeyBinding;");
  if (!fKey) { env->ExceptionClear(); fKey = MemberField(env, gsCls, srgField, "Lnet/minecraft/client/settings/KeyBinding;"); }
  int result = -1;
  if (fKey) {
    jobject kb = env->GetObjectField(gs, fKey);
    if (kb && !env->ExceptionCheck()) {
      jclass kbCls = env->GetObjectClass(kb);
      jmethodID mCode = MemberMethod(env, kbCls, "getKeyCode", "()I");
      if (!mCode) { env->ExceptionClear(); mCode = MemberMethod(env, kbCls, "func_151463_i", "()I"); }
      if (mCode) {
        const jint code = env->CallIntMethod(kb, mCode);
        if (!env->ExceptionCheck() && code > 0) {
          jclass kCls = FindClassCached(env, "org/lwjgl/input/Keyboard");
          jmethodID mDown = kCls ? StaticMethod(env, kCls, "isKeyDown", "(I)Z") : nullptr;
          if (mDown) {
            const jboolean d = env->CallStaticBooleanMethod(kCls, mDown, code);
            if (!env->ExceptionCheck()) result = d ? 1 : 0;
            else env->ExceptionClear();
          } else {
            env->ExceptionClear();
          }
          if (kCls) env->DeleteLocalRef(kCls);
        } else if (!env->ExceptionCheck() && code <= -98) {
          // Bindings de raton: 1.8 usa -100 + boton (LMB=-100, RMB=-99).
          const jint button = -100 - code;
          jclass mCls = FindClassCached(env, "org/lwjgl/input/Mouse");
          jmethodID mDown = mCls ? StaticMethod(env, mCls, "isButtonDown", "(I)Z") : nullptr;
          if (mDown && button >= 0 && button <= 7) {
            const jboolean d = env->CallStaticBooleanMethod(mCls, mDown, button);
            if (!env->ExceptionCheck()) result = d ? 1 : 0;
            else env->ExceptionClear();
          } else {
            env->ExceptionClear();
          }
          if (mCls) env->DeleteLocalRef(mCls);
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(kbCls);
      env->DeleteLocalRef(kb);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(gsCls);
  env->DeleteLocalRef(gs);
  env->DeleteLocalRef(mcCls);
  return result;
}

// keyBindSneak 1.8.9: MCP "keyBindSneak", SRG "field_74311_E".
bool SetSneakKey(bool down) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  if (SetMoveKey(env, "keyBindSneak", "field_74311_E", down)) {
    g_sneakHow = "names";
    return true;
  }
  // Vía por nombres falló (vanilla ofuscado / Lunar): resolución por forma.
  const bool ok = PressSneakResolved(env, down);
  if (!ok && g_sneakHow == "no") g_sneakHow = "fail";
  return ok;
}

bool IsSneakKeyDown() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID fSet = MemberField(env, mcCls, "gameSettings", "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) {
    env->ExceptionClear();
    fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");
  }
  bool down = false;
  bool read = false;
  if (fSet) {
    jobject gs = env->GetObjectField(g_minecraft, fSet);
    if (gs && !env->ExceptionCheck()) {
      jclass gsCls = env->GetObjectClass(gs);
      jfieldID fKey = MemberField(env, gsCls, "keyBindSneak", "Lnet/minecraft/client/settings/KeyBinding;");
      if (!fKey) { env->ExceptionClear(); fKey = MemberField(env, gsCls, "field_74311_E", "Lnet/minecraft/client/settings/KeyBinding;"); }
      if (fKey) {
        jobject kb = env->GetObjectField(gs, fKey);
        if (kb && !env->ExceptionCheck()) {
          jclass kbCls = env->GetObjectClass(kb);
          jfieldID fPressed = MemberField(env, kbCls, "pressed", "Z");
          if (!fPressed) { env->ExceptionClear(); fPressed = MemberField(env, kbCls, "field_74513_e", "Z"); }
          if (fPressed) { down = env->GetBooleanField(kb, fPressed) != 0; read = true; }
          else env->ExceptionClear();
          env->DeleteLocalRef(kbCls);
          env->DeleteLocalRef(kb);
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(gsCls);
      env->DeleteLocalRef(gs);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  if (!read) {
    // Vía por nombres falló (vanilla ofuscado / Lunar): resolución por forma.
    bool rdown = false;
    if (ReadSneakResolved(env, rdown)) down = rdown;
  }
  return down;
}

int SneakPhysicalState() {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env) return -1;
  LocalFrame frame(env, 16);
  if (!frame.ok) return -1;
  if (!ResolveSneakBinding(env)) return -1;
  if (g_sneakBind.code < 0) return -1;
  // org.lwjgl.input.Keyboard nunca va ofuscado: lectura segura en vanilla,
  // Forge y Lunar 1.8.9 (todos LWJGL2).
  jclass kbCls = FindClassCached(env, "org/lwjgl/input/Keyboard");
  if (!kbCls) return -1;
  jmethodID mDown = StaticMethod(env, kbCls, "isKeyDown", "(I)Z");
  if (!mDown) { env->ExceptionClear(); env->DeleteLocalRef(kbCls); return -1; }
  const jboolean d = env->CallStaticBooleanMethod(kbCls, mDown, g_sneakBind.code);
  const bool ex = env->ExceptionCheck() != 0;
  if (ex) env->ExceptionClear();
  env->DeleteLocalRef(kbCls);
  return ex ? -1 : (d ? 1 : 0);
}

bool GetSensitivity(float& sens) {
  sens = -1.0f;
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jfieldID fSet = MemberField(env, mcCls, "gameSettings", "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) {
    env->ExceptionClear();
    fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");
  }
  bool ok = false;
  if (fSet) {
    jobject gs = env->GetObjectField(g_minecraft, fSet);
    if (gs && !env->ExceptionCheck()) {
      jclass gsCls = env->GetObjectClass(gs);
      jfieldID fSens = MemberField(env, gsCls, "mouseSensitivity", "F");
      if (!fSens) { env->ExceptionClear(); fSens = MemberField(env, gsCls, "field_74341_c", "F"); }
      if (fSens) {
        sens = env->GetFloatField(gs, fSens);
        ok = !env->ExceptionCheck() && sens >= 0.0f && sens <= 1.0f;
        if (!ok) { env->ExceptionClear(); sens = -1.0f; }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(gsCls);
      env->DeleteLocalRef(gs);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return ok;
}

// Cuantiza a pasos de GCD del raton (f = sens*0.6+0.2, gcd = f^3*1.2): si el
// anticheat analiza la granularidad de la rotacion, todo parece raton real.
void SnapToGcd(float& yaw, float& pitch) {
  float sens = -1.0f;
  if (!GetSensitivity(sens)) return;
  const float f = sens * 0.6f + 0.2f;
  const float gcd = f * f * f * 1.2f;
  if (gcd <= 0.0f) return;
  yaw = roundf(yaw / gcd) * gcd;
  pitch = (std::max)(-90.0f, (std::min)(90.0f, roundf(pitch / gcd) * gcd));
}

int GetTargetSwing(float maxRange) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 128);
  if (!frame.ok) return -1;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return -1; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return -1;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return -1;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  int best = -1;
  double bestD = maxRange;
  const int size = env->CallIntMethod(list, g_listSize);
  if (!env->ExceptionCheck()) {
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - px, dz = ez - pz;
        const double d = sqrt(dx * dx + dz * dz);
        if (d <= bestD) {
          jclass c = env->GetObjectClass(e);
          jfieldID fSw = MemberField(env, c, "isSwingInProgress", "Z");
          if (!fSw) { env->ExceptionClear(); fSw = MemberField(env, c, "field_82175_bq", "Z"); }
          bool swinging = false;
          if (fSw) {
            swinging = env->GetBooleanField(e, fSw) != 0;
            if (env->ExceptionCheck()) { env->ExceptionClear(); swinging = false; }
          } else {
            env->ExceptionClear();
          }
          if (swinging) {
            jfieldID fPr = MemberField(env, c, "swingProgressInt", "I");
            if (!fPr) { env->ExceptionClear(); fPr = MemberField(env, c, "field_110158_av", "I"); }
            if (fPr) {
              best = (int)env->GetIntField(e, fPr);
              if (env->ExceptionCheck()) { env->ExceptionClear(); best = -1; }
              else bestD = d;
            } else {
              env->ExceptionClear();
            }
          }
          env->DeleteLocalRef(c);
        }
      }
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return best;
}

bool IsEntityTabListed(double x, double y, double z, float maxDist) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return true; // fail-open
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return true;
  LocalFrame frame(env, 256);
  if (!frame.ok) return true;

  jobject handler = NetHandlerObj(env);
  if (!handler) return true;
  jclass hCls = env->GetObjectClass(handler);
  jmethodID mMap = MemberMethod(env, hCls, "getPlayerInfoMap", "()Ljava/util/Collection;");
  if (!mMap) { env->ExceptionClear(); mMap = MemberMethod(env, hCls, "func_175106_d", "()Ljava/util/Collection;"); }
  // Recoger UUIDs de la tab.
  std::vector<std::string> tabUuids;
  if (mMap) {
    jobject col = env->CallObjectMethod(handler, mMap);
    if (col && !env->ExceptionCheck()) {
      jclass colCls = env->GetObjectClass(col);
      jmethodID mIt = MemberMethod(env, colCls, "iterator", "()Ljava/util/Iterator;");
      if (mIt && !env->ExceptionCheck()) {
        jobject it = env->CallObjectMethod(col, mIt);
        jclass itCls = it ? env->GetObjectClass(it) : nullptr;
        jmethodID mHas = itCls ? MemberMethod(env, itCls, "hasNext", "()Z") : nullptr;
        jmethodID mNext = itCls ? MemberMethod(env, itCls, "next", "()Ljava/lang/Object;") : nullptr;
        if (it && mHas && mNext && !env->ExceptionCheck()) {
          jclass infoCls = CachedClass(env, "net/minecraft/client/network/NetworkPlayerInfo");
          jmethodID mProf = infoCls ? MemberMethod(env, infoCls, "getGameProfile", "()Lcom/mojang/authlib/GameProfile;") : nullptr;
          if (!mProf) { env->ExceptionClear(); mProf = infoCls ? MemberMethod(env, infoCls, "func_178845_a", "()Lcom/mojang/authlib/GameProfile;") : nullptr; }
          jclass profCls = CachedClass(env, "com/mojang/authlib/GameProfile");
          jmethodID mId = profCls ? MemberMethod(env, profCls, "getId", "()Ljava/util/UUID;") : nullptr;
          jclass uuidCls = CachedClass(env, "java/util/UUID");
          jmethodID mStr = uuidCls ? MemberMethod(env, uuidCls, "toString", "()Ljava/lang/String;") : nullptr;
          for (int guard = 0; guard < 256; ++guard) {
            jboolean has = env->CallBooleanMethod(it, mHas);
            if (env->ExceptionCheck() || !has) { env->ExceptionClear(); break; }
            jobject info = env->CallObjectMethod(it, mNext);
            if (!info || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            if (mProf && mStr) {
              jobject prof = env->CallObjectMethod(info, mProf);
              if (prof && !env->ExceptionCheck()) {
                jobject uuid = env->CallObjectMethod(prof, mId);
                if (uuid && !env->ExceptionCheck()) {
                  jstring js = (jstring)env->CallObjectMethod(uuid, mStr);
                  if (js && !env->ExceptionCheck()) {
                    const char* utf = env->GetStringUTFChars(js, nullptr);
                    if (utf) {
                      tabUuids.push_back(utf);
                      env->ReleaseStringUTFChars(js, utf);
                    }
                  } else {
                    env->ExceptionClear();
                  }
                } else {
                  env->ExceptionClear();
                }
                env->DeleteLocalRef(prof);
              } else {
                env->ExceptionClear();
              }
            }
            env->DeleteLocalRef(info);
          }
        } else {
          env->ExceptionClear();
        }
        if (it) env->DeleteLocalRef(it);
        if (itCls) env->DeleteLocalRef(itCls);
        env->DeleteLocalRef(colCls);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(col);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(hCls);
  env->DeleteLocalRef(handler);
  if (tabUuids.empty()) return true; // sin datos: fail-open

  // Entidad cercana al punto: su UUID debe estar en la tab.
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return true; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return true;
  }
  bool listed = true;
  bool found = false;
  double best = maxDist;
  const int size = (g_listSize) ? env->CallIntMethod(list, g_listSize) : 0;
  if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(world); return true; }
  for (int i = 0; i < size && !found; ++i) {
    jobject e = (g_listGet) ? env->CallObjectMethod(list, g_listGet, i) : nullptr;
    if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    double ex, ey, ez;
    if (EntPos(env, e, ex, ey, ez)) {
      const double dx = ex - x, dy = ey - y, dz = ez - z;
      if (sqrt(dx * dx + dy * dy + dz * dz) <= best) {
        jclass c = env->GetObjectClass(e);
        jmethodID mUuid = MemberMethod(env, c, "getUniqueID", "()Ljava/util/UUID;");
        if (!mUuid) { env->ExceptionClear(); mUuid = MemberMethod(env, c, "func_110124_au", "()Ljava/util/UUID;"); }
        if (mUuid) {
          jobject uuid = env->CallObjectMethod(e, mUuid);
          if (uuid && !env->ExceptionCheck()) {
            jclass uCls = env->GetObjectClass(uuid);
            jmethodID mStr = MemberMethod(env, uCls, "toString", "()Ljava/lang/String;");
            if (mStr) {
              jstring js = (jstring)env->CallObjectMethod(uuid, mStr);
              if (js && !env->ExceptionCheck()) {
                const char* utf = env->GetStringUTFChars(js, nullptr);
                if (utf) {
                  const std::string id(utf);
                  env->ReleaseStringUTFChars(js, utf);
                  listed = false;
                  for (const std::string& t : tabUuids) {
                    if (t == id) { listed = true; break; }
                  }
                  found = true;
                  best = 0.0;
                }
              } else {
                env->ExceptionClear();
              }
            }
            env->DeleteLocalRef(uCls);
            env->DeleteLocalRef(uuid);
          } else {
            env->ExceptionClear();
          }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(c);
      }
    }
    env->DeleteLocalRef(e);
  }
  env->DeleteLocalRef(world);
  return found ? listed : true;
}

bool GetTargetBurning(float maxRange, bool& burning) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;

  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);

  bool found = false;
  double best = maxRange;
  const int size = env->CallIntMethod(list, g_listSize);
  if (!env->ExceptionCheck()) {
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - px, dz = ez - pz;
        if (sqrt(dx * dx + dz * dz) <= best) {
          jclass c = env->GetObjectClass(e);
          jmethodID m = MemberMethod(env, c, "isBurning", "()Z");
          if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_70027_ad", "()Z"); }
          if (m) {
            burning = env->CallBooleanMethod(e, m) != 0;
            if (!env->ExceptionCheck()) {
              best = sqrt(dx * dx + dz * dz);
              found = true;
            } else {
              env->ExceptionClear();
            }
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(c);
        }
      }
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return found;
}

int FindBurnSlot(int method) {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 64);
  if (!frame.ok) return -1;
  static const char* kLava[] = { "lava", "Lava", "LAVA" };
  static const char* kFireCls[] = {
    "net/minecraft/item/ItemFlintAndSteel", "net/minecraft/item/ItemFireCharge",
  };
  static const char* kFire[] = { "flint", "fire_charge", "FireCharge" };
  // Lava primero (metodos 0 y 2), fuego despues (metodos 1 y 2).
  if (method == 0 || method == 2) {
    const int lava = ScanHotbar(env, nullptr, 0, true, kLava, 3);
    if (lava >= 0 || method == 0) return lava;
  }
  if (method == 1 || method == 2) {
    return ScanHotbar(env, kFireCls, 2, true, kFire, 3);
  }
  return -1;
}

// ===========================================================================
//  RONDA 3: entidades objetivo, input, paquetes extra.
// ===========================================================================

// Entidad viva mas cercana al punto (jugadores, o tambien criaturas).
// Devuelve local ref o nullptr. Excluye al jugador local.
static jobject NearestEntity(JNIEnv* env, jobject world, jobject player,
                             double x, double y, double z, float maxDist,
                             bool includeMobs, double* outDist) {
  double best = maxDist;
  jobject bestE = nullptr;
  auto scan = [&](jobject list, bool playersOnly) {
    if (!list || !g_listSize || !g_listGet) return;
    const int size = env->CallIntMethod(list, g_listSize);
    if (env->ExceptionCheck()) { env->ExceptionClear(); return; }
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      if (!playersOnly) {
        if (!IsInstance(env, e, "net/minecraft/entity/EntityLivingBase") ||
            IsInstance(env, e, "net/minecraft/entity/player/EntityPlayer")) {
          env->DeleteLocalRef(e);
          continue;
        }
      }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - x, dy = ey - y, dz = ez - z;
        const double d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d <= best) {
          best = d;
          if (bestE) env->DeleteLocalRef(bestE);
          bestE = e;
          e = nullptr;
        }
      }
      if (e) env->DeleteLocalRef(e);
    }
  };
  jobject plist = env->GetObjectField(world, g_fPlayerEntities);
  if (plist && !env->ExceptionCheck()) scan(plist, true);
  else env->ExceptionClear();
  if (includeMobs) {
    jobject elist = LoadedEntities(env, world);
    if (elist) scan(elist, false);
  }
  if (outDist) *outDist = best;
  return bestE;
}

int RemoveBots(float range) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return 0;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return 0;
  LocalFrame frame(env, 256);
  if (!frame.ok) return 0;
  RefreshTabUuids(env);
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return 0; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return 0;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return 0;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  int removed = 0;
  const int size = env->CallIntMethod(list, g_listSize);
  if (!env->ExceptionCheck()) {
    jclass eCls = CachedClass(env, "net/minecraft/entity/Entity");
    jmethodID mDead = eCls ? MemberMethod(env, eCls, "setDead", "()V") : nullptr;
    if (!mDead) { env->ExceptionClear(); mDead = eCls ? MemberMethod(env, eCls, "func_70106_y", "()V") : nullptr; }
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      bool bot = false;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - px, dz = ez - pz;
        if (sqrt(dx * dx + dz * dz) <= range) {
          // Bot = fuera de tab (con datos) o invisible.
          if (!s_tabUuids.empty() && !UuidInTab(env, e)) bot = true;
          else if (EntInvisible(env, e)) bot = true;
        }
      }
      if (bot && mDead) {
        env->CallVoidMethod(e, mDead);
        if (!env->ExceptionCheck()) ++removed;
        else env->ExceptionClear();
      } else if (bot) {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return removed;
}

static bool WriteMotion(JNIEnv* env, jobject e, bool setXZ, double mx, double mz,
                        bool addY, double my) {
  jclass c = env->GetObjectClass(e);
  jfieldID fmx = FindField3(env, c, "motionX", "field_70159_w", "v", "D");
  jfieldID fmy = FindField3(env, c, "motionY", "field_70181_x", "w", "D");
  jfieldID fmz = FindField3(env, c, "motionZ", "field_70179_y", "x", "D");
  bool ok = false;
  if (fmx && fmy && fmz) {
    if (setXZ) {
      env->SetDoubleField(e, fmx, mx);
      env->SetDoubleField(e, fmz, mz);
    }
    if (addY) {
      const double cur = env->GetDoubleField(e, fmy);
      if (!env->ExceptionCheck()) env->SetDoubleField(e, fmy, cur + my);
    }
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return ok;
}

bool WriteTargetKB(double x, double y, double z, float maxDist, float strength,
                   bool vertical, float srcYaw) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  jobject e = NearestEntity(env, world, player, x, y, z, maxDist, false, nullptr);
  bool ok = false;
  if (e) {
    const float yr = srcYaw * 3.14159265f / 180.0f;
    const float s = (std::min)(strength, 1.5f);
    ok = WriteMotion(env, e, true, -sinf(yr) * s, cosf(yr) * s, vertical,
                     vertical ? (0.3 * s + 0.1) : 0.0);
    // Cabeza hacia el golpe (detalle visual vanilla).
    jclass c = env->GetObjectClass(e);
    jfieldID fHead = MemberField(env, c, "rotationYawHead", "F");
    if (!fHead) { env->ExceptionClear(); fHead = MemberField(env, c, "field_70759_as", "F"); }
    if (fHead) {
      env->SetFloatField(e, fHead, srcYaw);
      if (env->ExceptionCheck()) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(c);
    env->DeleteLocalRef(e);
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return ok;
}

bool BoostTargetY(double x, double y, double z, float maxDist, float add) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  jobject e = NearestEntity(env, world, player, x, y, z, maxDist, false, nullptr);
  bool ok = false;
  if (e) {
    ok = WriteMotion(env, e, false, 0.0, 0.0, true, add);
    env->DeleteLocalRef(e);
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return ok;
}

static bool SetMoveAxis(JNIEnv* env, const char* mcp, const char* srg, float v) {
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jfieldID fIn = MemberField(env, pCls, "movementInput", "Lnet/minecraft/util/MovementInput;");
  if (!fIn) { env->ExceptionClear(); fIn = MemberField(env, pCls, "field_71158_b", "Lnet/minecraft/util/MovementInput;"); }
  bool ok = false;
  if (fIn) {
    jobject mi = env->GetObjectField(player, fIn);
    if (mi && !env->ExceptionCheck()) {
      jclass miCls = env->GetObjectClass(mi);
      jfieldID f = MemberField(env, miCls, mcp, "F");
      if (!f) { env->ExceptionClear(); f = MemberField(env, miCls, srg, "F"); }
      if (f) {
        env->SetFloatField(mi, f, v);
        ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(miCls);
      env->DeleteLocalRef(mi);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool SetMoveForward(float v) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveAxis(env, "moveForward", "field_78900_b", v);
}

bool SetMoveStrafe(float v) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  return SetMoveAxis(env, "moveStrafe", "field_78902_a", v);
}

// Entrada CRUDA de movimiento del jugador (el JAR la usa para isMoving y para
// el SOCD de SnapTap): movementInput.moveForward / moveStrafe.
bool GetMoveInput(float& forward, float& strafe) {
  forward = 0.0f;
  strafe = 0.0f;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jfieldID fIn = MemberField(env, pCls, "movementInput", "Lnet/minecraft/util/MovementInput;");
  if (!fIn) { env->ExceptionClear(); fIn = MemberField(env, pCls, "field_71158_b", "Lnet/minecraft/util/MovementInput;"); }
  bool ok = false;
  if (fIn) {
    jobject mi = env->GetObjectField(player, fIn);
    if (mi && !env->ExceptionCheck()) {
      jclass miCls = env->GetObjectClass(mi);
      jfieldID ff = MemberField(env, miCls, "moveForward", "F");
      if (!ff) { env->ExceptionClear(); ff = MemberField(env, miCls, "field_78900_b", "F"); }
      jfieldID fs = MemberField(env, miCls, "moveStrafe", "F");
      if (!fs) { env->ExceptionClear(); fs = MemberField(env, miCls, "field_78902_a", "F"); }
      if (ff && fs) {
        forward = env->GetFloatField(mi, ff);
        strafe = env->GetFloatField(mi, fs);
        ok = !env->ExceptionCheck();
        if (!ok) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(miCls);
      env->DeleteLocalRef(mi);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

// Nivel de comida (Sprint del JAR exige > 6 para sprintar). -1 = sin lectura.
float GetFoodLevel() {
  if (!g_resolved || !g_minecraft) return -1.0f;
  JNIEnv* env = Env();
  if (!env) return -1.0f;
  LocalFrame frame(env, 32);
  if (!frame.ok) return -1.0f;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return -1.0f; }
  jclass pCls = env->GetObjectClass(player);
  jmethodID mStats = MemberMethod(env, pCls, "getFoodStats", "()Lnet/minecraft/util/FoodStats;");
  if (!mStats) { env->ExceptionClear(); mStats = MemberMethod(env, pCls, "func_71024_bL", "()Lnet/minecraft/util/FoodStats;"); }
  float food = -1.0f;
  if (mStats) {
    jobject stats = env->CallObjectMethod(player, mStats);
    if (stats && !env->ExceptionCheck()) {
      jclass sCls = env->GetObjectClass(stats);
      jmethodID mLevel = MemberMethod(env, sCls, "getFoodLevel", "()I");
      if (!mLevel) { env->ExceptionClear(); mLevel = MemberMethod(env, sCls, "func_75116_a", "()I"); }
      if (mLevel) {
        const jint v = env->CallIntMethod(stats, mLevel);
        if (!env->ExceptionCheck()) food = (float)v;
        else env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(sCls);
      env->DeleteLocalRef(stats);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return food;
}

// Altura de escalada del jugador (Entity.stepHeight; vanilla 0.6). El JAR solo
// la sube cuando el bloque de delante es cubo completo (IsNormalCubeAt).
bool GetStepHeight(float& height) {
  height = 0.6f;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jfieldID f = MemberField(env, pCls, "stepHeight", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, pCls, "field_70138_W", "F"); }
  bool ok = false;
  if (f) {
    height = env->GetFloatField(player, f);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool SetStepHeight(float height) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jfieldID f = MemberField(env, pCls, "stepHeight", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, pCls, "field_70138_W", "F"); }
  bool ok = false;
  if (f) {
    env->SetFloatField(player, f, height);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

// Block.isBlockNormalCube() de la celda (x,y,z): el Step del JAR exige cubo
// completo delante para no subir medio bloque.
bool IsNormalCubeAt(int x, int y, int z) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  if (!posCtor) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }
  jobject bp = env->NewObject(posCls, posCtor, (jint)x, (jint)y, (jint)z);
  if (!bp || env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }
  jclass wCls = env->GetObjectClass(world);
  jmethodID mState = MemberMethod(env, wCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
  if (!mState) { env->ExceptionClear(); mState = MemberMethod(env, wCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;"); }
  jclass stCls = CachedClass(env, "net/minecraft/block/state/IBlockState");
  jmethodID mBlock = stCls ? MemberMethod(env, stCls, "getBlock", "()Lnet/minecraft/block/Block;") : nullptr;
  if (!mBlock) { env->ExceptionClear(); mBlock = stCls ? MemberMethod(env, stCls, "func_177230_c", "()Lnet/minecraft/block/Block;") : nullptr; }
  bool cube = false;
  if (mState && mBlock) {
    jobject state = env->CallObjectMethod(world, mState, bp);
    if (state && !env->ExceptionCheck()) {
      jobject blk = env->CallObjectMethod(state, mBlock);
      if (blk && !env->ExceptionCheck()) {
        jclass bCls = env->GetObjectClass(blk);
        jmethodID mCube = MemberMethod(env, bCls, "isBlockNormalCube", "()Z");
        if (!mCube) { env->ExceptionClear(); mCube = MemberMethod(env, bCls, "func_149730_j", "()Z"); }
        if (mCube) {
          const jboolean r = env->CallBooleanMethod(blk, mCube);
          if (!env->ExceptionCheck()) cube = r != 0;
          else env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(bCls);
        env->DeleteLocalRef(blk);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(state);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(wCls);
  env->DeleteLocalRef(bp);
  env->DeleteLocalRef(world);
  return cube;
}

// Block.slipperiness (float) del objeto Block de un estatico de
// net.minecraft.init.Blocks. Lunar usa nombres MCP ("slipperiness"); el
// fallback SRG queda como best-effort.
static bool SetBlockSlipperiness(JNIEnv* env, const char* mcp, const char* srg, float v) {
  jclass cls = CachedClass(env, "net/minecraft/init/Blocks");
  if (!cls) return false;
  jfieldID f = StaticField(env, cls, mcp, "Lnet/minecraft/block/Block;");
  if (!f) { env->ExceptionClear(); f = StaticField(env, cls, srg, "Lnet/minecraft/block/Block;"); }
  if (!f) { env->ExceptionClear(); return false; }
  jobject blk = env->GetStaticObjectField(cls, f);
  if (!blk || env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  jclass bCls = env->GetObjectClass(blk);
  jfieldID fs = MemberField(env, bCls, "slipperiness", "F");
  if (!fs) { env->ExceptionClear(); fs = MemberField(env, bCls, "field_149765_h", "F"); }
  bool ok = false;
  if (fs) {
    env->SetFloatField(blk, fs, v);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(bCls);
  env->DeleteLocalRef(blk);
  return ok;
}

bool SetIceSlipperiness(float value, bool packedIce) {
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  const bool ice = SetBlockSlipperiness(env, "ice", "field_150432_aD", value);
  const bool packed = packedIce
                          ? SetBlockSlipperiness(env, "packed_ice", "field_150431_aC", value)
                          : false;
  return ice || packed;
}

bool ResetIceSlipperiness() {
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  // 0.98 = deslizamiento vanilla (ice y packed_ice lo comparten).
  const bool a = SetBlockSlipperiness(env, "ice", "field_150432_aD", 0.98f);
  const bool b = SetBlockSlipperiness(env, "packed_ice", "field_150431_aC", 0.98f);
  return a || b;
}

bool BurstC03(int count) {
  if (!g_resolved || count <= 0) return false;
  if (count > 100) count = 100;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jclass c03 = CachedClass(env, "net/minecraft/network/play/client/C03PacketPlayer");
  if (!c03) return false;
  jmethodID ctor = MemberMethod(env, c03, "<init>", "()V");
  if (!ctor || env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  bool any = false;
  for (int i = 0; i < count; ++i) {
    jobject pkt = env->NewObject(c03, ctor);
    if (!pkt || env->ExceptionCheck()) { env->ExceptionClear(); break; }
    // C03 vacio hereda onGround=false: marcar suelo para no caer al vacio.
    jclass pCls = env->GetObjectClass(pkt);
    jfieldID fG = MemberField(env, pCls, "onGround", "Z");
    if (!fG) { env->ExceptionClear(); fG = MemberField(env, pCls, "field_149474_g", "Z"); }
    if (fG) env->SetBooleanField(pkt, fG, (jboolean)true);
    else env->ExceptionClear();
    env->DeleteLocalRef(pCls);
    if (SendPacket(env, pkt)) any = true;
    env->DeleteLocalRef(pkt);
  }
  return any;
}

bool SendUseItem() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !player || !world) { env->ExceptionClear(); return false; }
  jobject stack = EquippedStack(env, player);
  jobject pc = PlayerControllerObj(env);
  bool ok = false;
  if (stack && pc) {
    jclass pcCls = env->GetObjectClass(pc);
    jmethodID m = MemberMethod(env, pcCls, "sendUseItem",
        "(Lnet/minecraft/entity/player/EntityPlayer;Lnet/minecraft/world/World;Lnet/minecraft/item/ItemStack;)Z");
    if (!m) {
      env->ExceptionClear();
      m = MemberMethod(env, pcCls, "func_78769_a",
          "(Lnet/minecraft/entity/player/EntityPlayer;Lnet/minecraft/world/World;Lnet/minecraft/item/ItemStack;)Z");
    }
    if (m) {
      env->CallBooleanMethod(pc, m, player, world, stack);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pcCls);
  }
  if (stack) env->DeleteLocalRef(stack);
  if (pc) env->DeleteLocalRef(pc);
  env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return ok;
}

bool InteractChest() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  double px, py, pz;
  float yaw, pitch;
  if (!GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !world || !player) { env->ExceptionClear(); return false; }

  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  jclass wCls = env->GetObjectClass(world);
  jmethodID mState = MemberMethod(env, wCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
  if (!mState) { env->ExceptionClear(); mState = MemberMethod(env, wCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;"); }
  jclass stCls = CachedClass(env, "net/minecraft/block/state/IBlockState");
  jmethodID mBlock = stCls ? MemberMethod(env, stCls, "getBlock", "()Lnet/minecraft/block/Block;") : nullptr;
  if (!mBlock) { env->ExceptionClear(); mBlock = stCls ? MemberMethod(env, stCls, "func_177230_c", "()Lnet/minecraft/block/Block;") : nullptr; }
  jclass blocksCls = CachedClass(env, "net/minecraft/init/Blocks");
  jfieldID fChest = blocksCls ? StaticField(env, blocksCls, "chest", "Lnet/minecraft/block/Block;") : nullptr;
  if (!fChest) { env->ExceptionClear(); fChest = blocksCls ? StaticField(env, blocksCls, "field_150486_ae", "Lnet/minecraft/block/Block;") : nullptr; }
  jfieldID fTrapped = blocksCls ? StaticField(env, blocksCls, "trapped_chest", "Lnet/minecraft/block/Block;") : nullptr;
  if (!fTrapped) { env->ExceptionClear(); fTrapped = blocksCls ? StaticField(env, blocksCls, "field_150447_bR", "Lnet/minecraft/block/Block;") : nullptr; }

  bool ok = false;
  if (posCtor && mState && mBlock && (fChest || fTrapped) && !env->ExceptionCheck()) {
    const float yr = yaw * 3.14159265f / 180.0f;
    const float pr = pitch * 3.14159265f / 180.0f;
    const double lx = -sin(yr) * cos(pr), ly = -sin(pr), lz = cos(yr) * cos(pr);
    const double ex = px, ey = py + 1.62, ez = pz;
    jobject chest = fChest ? env->GetStaticObjectField(blocksCls, fChest) : nullptr;
    jobject trapped = fTrapped ? env->GetStaticObjectField(blocksCls, fTrapped) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); chest = trapped = nullptr; }
    for (double d = 0.5; d <= 4.5 && !ok; d += 0.25) {
      jobject bp = env->NewObject(posCls, posCtor, (jint)floor(ex + lx * d),
                                  (jint)floor(ey + ly * d), (jint)floor(ez + lz * d));
      if (!bp || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      jobject state = env->CallObjectMethod(world, mState, bp);
      if (state && !env->ExceptionCheck()) {
        jobject blk = env->CallObjectMethod(state, mBlock);
        if (blk && !env->ExceptionCheck()) {
          const bool isChest = (chest && env->IsSameObject(blk, chest)) ||
                               (trapped && env->IsSameObject(blk, trapped));
          if (isChest) {
            // playerController.onPlayerRightClick(player, world, stack, pos, UP, hitVec)
            jobject pc = PlayerControllerObj(env);
            jobject stack = EquippedStack(env, player);
            if (pc) {
              jclass pcCls = env->GetObjectClass(pc);
              jmethodID mUse = MemberMethod(env, pcCls, "onPlayerRightClick",
                  "(Lnet/minecraft/entity/player/EntityPlayer;Lnet/minecraft/world/World;Lnet/minecraft/item/ItemStack;Lnet/minecraft/util/BlockPos;Lnet/minecraft/util/EnumFacing;Lnet/minecraft/util/Vec3;)Z");
              if (!mUse) {
                env->ExceptionClear();
                mUse = MemberMethod(env, pcCls, "func_178890_a",
                    "(Lnet/minecraft/entity/player/EntityPlayer;Lnet/minecraft/world/World;Lnet/minecraft/item/ItemStack;Lnet/minecraft/util/BlockPos;Lnet/minecraft/util/EnumFacing;Lnet/minecraft/util/Vec3;)Z");
              }
              jclass faceCls = CachedClass(env, "net/minecraft/util/EnumFacing");
              jfieldID fUp = faceCls ? StaticField(env, faceCls, "UP", "Lnet/minecraft/util/EnumFacing;") : nullptr;
              jclass vecCls = CachedClass(env, "net/minecraft/util/Vec3");
              jmethodID vecCtor = vecCls ? MemberMethod(env, vecCls, "<init>", "(DDD)V") : nullptr;
              if (mUse && fUp && vecCtor && !env->ExceptionCheck()) {
                jobject up = env->GetStaticObjectField(faceCls, fUp);
                jobject hit = env->NewObject(vecCls, vecCtor, ex + lx * d, ey + ly * d, ez + lz * d);
                if (up && hit && !env->ExceptionCheck()) {
                  env->CallBooleanMethod(pc, mUse, player, world, stack, bp, up, hit);
                  ok = !env->ExceptionCheck();
                  if (!ok) env->ExceptionClear();
                } else {
                  env->ExceptionClear();
                }
                if (up) env->DeleteLocalRef(up);
                if (hit) env->DeleteLocalRef(hit);
              } else {
                env->ExceptionClear();
              }
              env->DeleteLocalRef(pcCls);
              env->DeleteLocalRef(pc);
            }
            if (stack) env->DeleteLocalRef(stack);
          }
          env->DeleteLocalRef(blk);
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(state);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(bp);
    }
    if (chest) env->DeleteLocalRef(chest);
    if (trapped) env->DeleteLocalRef(trapped);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(wCls);
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return ok;
}

bool SendSprintAction(bool start) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c0b = CachedClass(env, "net/minecraft/network/play/client/C0BPacketEntityAction");
  jclass actCls = CachedClass(env, "net/minecraft/network/play/client/C0BPacketEntityAction$Action");
  bool ok = false;
  if (c0b && actCls) {
    jfieldID fAct = StaticField(env, actCls, start ? "START_SPRINTING" : "STOP_SPRINTING",
        "Lnet/minecraft/network/play/client/C0BPacketEntityAction$Action;");
    jmethodID ctor = MemberMethod(env, c0b, "<init>",
        "(Lnet/minecraft/entity/Entity;Lnet/minecraft/network/play/client/C0BPacketEntityAction$Action;)V");
    if (fAct && ctor && !env->ExceptionCheck()) {
      jobject act = env->GetStaticObjectField(actCls, fAct);
      if (act && !env->ExceptionCheck()) {
        jobject pkt = env->NewObject(c0b, ctor, player, act);
        if (pkt && !env->ExceptionCheck()) {
          ok = SendPacket(env, pkt);
          env->DeleteLocalRef(pkt);
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(act);
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool IsUsingItem() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jmethodID m = MemberMethod(env, pCls, "getItemInUseCount", "()I");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, pCls, "func_71057_bx", "()I"); }
  bool using_ = false;
  if (m) {
    using_ = ((int)env->CallIntMethod(player, m)) > 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); using_ = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return using_;
}

bool ClearSwing() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  jfieldID fPr = MemberField(env, c, "swingProgressInt", "I");
  if (!fPr) { env->ExceptionClear(); fPr = MemberField(env, c, "field_110158_av", "I"); }
  jfieldID fSw = MemberField(env, c, "isSwingInProgress", "Z");
  if (!fSw) { env->ExceptionClear(); fSw = MemberField(env, c, "field_82175_bq", "Z"); }
  bool ok = false;
  if (fPr && fSw) {
    env->SetIntField(player, fPr, (jint)0);
    env->SetBooleanField(player, fSw, (jboolean)false);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return ok;
}

bool GetTargetInfo(float maxRange, bool& blocking, float& yaw, bool& usingItem) {
  blocking = false;
  yaw = 0.0f;
  usingItem = false;
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 160);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  bool found = false;
  double best = maxRange;
  const int size = env->CallIntMethod(list, g_listSize);
  if (!env->ExceptionCheck()) {
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - px, dz = ez - pz;
        const double d = sqrt(dx * dx + dz * dz);
        if (d <= best) {
          jclass c = env->GetObjectClass(e);
          // Bloqueando con espada: isActiveItemStackBlocking (SRG func_70632_bi).
          jmethodID mBlk = MemberMethod(env, c, "isActiveItemStackBlocking", "()Z");
          if (!mBlk) { env->ExceptionClear(); mBlk = MemberMethod(env, c, "func_70632_bi", "()Z"); }
          if (mBlk) {
            blocking = env->CallBooleanMethod(e, mBlk) != 0;
            if (env->ExceptionCheck()) { env->ExceptionClear(); blocking = false; }
          } else {
            env->ExceptionClear();
          }
          // Usando item (comida/pocion/arco): isUsingItem (SRG func_71039_bw).
          jmethodID mUse = MemberMethod(env, c, "isUsingItem", "()Z");
          if (!mUse) { env->ExceptionClear(); mUse = MemberMethod(env, c, "func_71039_bw", "()Z"); }
          if (mUse) {
            usingItem = env->CallBooleanMethod(e, mUse) != 0;
            if (env->ExceptionCheck()) { env->ExceptionClear(); usingItem = false; }
          } else {
            env->ExceptionClear();
          }
          // Yaw del cuerpo (rotationYaw / SRG field_70177_z).
          jfieldID fYaw = MemberField(env, c, "rotationYaw", "F");
          if (!fYaw) { env->ExceptionClear(); fYaw = MemberField(env, c, "field_70177_z", "F"); }
          if (fYaw) {
            yaw = env->GetFloatField(e, fYaw);
            if (env->ExceptionCheck()) { env->ExceptionClear(); yaw = 0.0f; }
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(c);
          best = d;
          found = true;
        }
      }
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return found;
}

bool GetTargetCombat(float maxRange, int& hurt, int& resistant) {
  hurt = 0;
  resistant = 0;
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  bool found = false;
  double best = maxRange;
  const int size = env->CallIntMethod(list, g_listSize);
  if (!env->ExceptionCheck()) {
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double dx = ex - px, dz = ez - pz;
        if (sqrt(dx * dx + dz * dz) <= best) {
          int h = 0, r = 0;
          jclass c = env->GetObjectClass(e);
          jfieldID fH = MemberField(env, c, "hurtTime", "I");
          if (!fH) { env->ExceptionClear(); fH = MemberField(env, c, "au", "I"); }
          if (!fH) { env->ExceptionClear(); fH = MemberField(env, c, "av", "I"); }
          jfieldID fR = MemberField(env, c, "hurtResistantTime", "I");
          if (!fR) { env->ExceptionClear(); fR = MemberField(env, c, "field_70172_ad", "I"); }
          if (fH && fR) {
            h = (int)env->GetIntField(e, fH);
            r = (int)env->GetIntField(e, fR);
            if (!env->ExceptionCheck()) {
              hurt = h;
              resistant = r;
              best = sqrt(dx * dx + dz * dz);
              found = true;
            } else {
              env->ExceptionClear();
            }
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(c);
        }
      }
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return found;
}

// Progreso de swing del enemigo mas cercano en rango y angulo. Vape 4.21 lo usa
// en BlockHit > Mode "Predict": si el rival YA ha empezado el golpe, bloquear en
// ese instante adelanta la defensa en un tick respecto a reaccionar al dano (que
// para entonces ya ha llegado). Best-effort: swingProgressInt (0..6) o
// isSwingInProgress; sin reflexion se devuelve progress = 0 (no se inventa).
bool GetTargetSwing(float maxRange, float maxAngle, int& progress) {
  progress = 0;
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  bool found = false;
  double best = (double)maxRange;
  const int size = env->CallIntMethod(list, g_listSize);
  if (!env->ExceptionCheck()) {
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      if (EntPos(env, e, ex, ey, ez)) {
        const double ddx = ex - px, ddy = ey - py, ddz = ez - pz;
        const double d3 = sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
        if (d3 <= best) {
          const float fovTo = (float)(-atan2(ddx, ddz) * 180.0 / 3.141592653589793);
          float f = pyaw - fovTo;
          while (f > 180.0f) f -= 360.0f;
          while (f < -180.0f) f += 360.0f;
          if (fabsf(f) <= maxAngle) {
            int prog = 0;
            jclass c = env->GetObjectClass(e);
            if (c) {
              jfieldID fSpi = MemberField(env, c, "swingProgressInt", "I");
              if (!fSpi) { env->ExceptionClear(); fSpi = MemberField(env, c, "field_110158_av", "I"); }
              if (fSpi) {
                const int sp = env->GetIntField(e, fSpi);
                if (!env->ExceptionCheck() && sp >= 1 && sp <= 6) prog = sp;
                if (env->ExceptionCheck()) env->ExceptionClear();
              } else {
                env->ExceptionClear();
              }
              if (prog == 0) {
                jfieldID fSw = MemberField(env, c, "isSwingInProgress", "Z");
                if (!fSw) { env->ExceptionClear(); fSw = MemberField(env, c, "field_82175_bq", "Z"); }
                if (fSw) {
                  if (env->GetBooleanField(e, fSw)) prog = 1;
                  if (env->ExceptionCheck()) env->ExceptionClear();
                } else {
                  env->ExceptionClear();
                }
              }
              env->DeleteLocalRef(c);
            } else {
              env->ExceptionClear();
            }
            best = d3;
            progress = prog;
            found = true;
          }
        }
      }
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return found;
}

bool SelectTarget(int mode, float range, float fov, bool onlyPlayers,
                  bool ignoreInvis, double& x, double& y, double& z) {
  if (!g_resolved || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(world);
    return false;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);

  bool found = false;
  double bestScore = 1e18;
  auto consider = [&](jobject e) {
    if (player && env->IsSameObject(e, player)) return;
    double ex, ey, ez;
    if (!EntPos(env, e, ex, ey, ez)) return;
    const double dx = ex - px, dy = ey - py, dz = ez - pz;
    const double dist = sqrt(dx * dx + dy * dy + dz * dz);
    if (dist > range || dist < 0.4) return;
    if (ignoreInvis && EntInvisible(env, e)) return;
    const float tYaw = (float)(atan2(dz, dx) * 180.0 / 3.14159265 - 90.0);
    float dYaw = tYaw - pyaw;
    while (dYaw > 180.f) dYaw -= 360.f;
    while (dYaw < -180.f) dYaw += 360.f;
    if (fabs(dYaw) > fov) return;
    double score = dist;
    if (mode == 1) score = fabs(dYaw);
    else if (mode == 2) score = EntHealth(env, e);
    if (score < bestScore) {
      bestScore = score;
      x = ex;
      y = ey;
      z = ez;
      found = true;
    }
  };

  jobject plist = (g_fPlayerEntities) ? env->GetObjectField(world, g_fPlayerEntities) : nullptr;
  if (plist && !env->ExceptionCheck()) {
    const int size = env->CallIntMethod(plist, g_listSize);
    if (!env->ExceptionCheck()) {
      for (int i = 0; i < size; ++i) {
        jobject e = env->CallObjectMethod(plist, g_listGet, i);
        if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        consider(e);
        env->DeleteLocalRef(e);
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  if (!onlyPlayers) {
    jobject elist = LoadedEntities(env, world);
    if (elist) {
      const int size = env->CallIntMethod(elist, g_listSize);
      if (!env->ExceptionCheck()) {
        for (int i = 0; i < size; ++i) {
          jobject e = env->CallObjectMethod(elist, g_listGet, i);
          if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
          if (!IsInstance(env, e, "net/minecraft/entity/EntityLivingBase") ||
              IsInstance(env, e, "net/minecraft/entity/player/EntityPlayer")) {
            env->DeleteLocalRef(e);
            continue;
          }
          consider(e);
          env->DeleteLocalRef(e);
        }
      } else {
        env->ExceptionClear();
      }
    }
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return found;
}

// Nombre simple de la clase (para puntuar items por material).
static std::string ClassSimpleName(JNIEnv* env, jobject obj) {
  jclass c = env->GetObjectClass(obj);
  jclass clsCls = env->GetObjectClass(c);
  jmethodID m = MemberMethod(env, clsCls, "getSimpleName", "()Ljava/lang/String;");
  std::string out;
  if (m && !env->ExceptionCheck()) {
    jstring js = (jstring)env->CallObjectMethod(c, m);
    if (js && !env->ExceptionCheck()) {
      const char* utf = env->GetStringUTFChars(js, nullptr);
      if (utf) {
        out = utf;
        env->ReleaseStringUTFChars(js, utf);
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(clsCls);
  env->DeleteLocalRef(c);
  return out;
}

bool WindowClick(int slot, int button, int mode) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jfieldID fCont = MemberField(env, pCls, "openContainer", "Lnet/minecraft/inventory/Container;");
  if (!fCont) { env->ExceptionClear(); fCont = MemberField(env, pCls, "field_71070_bA", "Lnet/minecraft/inventory/Container;"); }
  bool ok = false;
  if (fCont) {
    jobject cont = env->GetObjectField(player, fCont);
    if (cont && !env->ExceptionCheck()) {
      jclass cCls = env->GetObjectClass(cont);
      jfieldID fWin = MemberField(env, cCls, "windowId", "I");
      if (!fWin) { env->ExceptionClear(); fWin = MemberField(env, cCls, "field_75152_c", "I"); }
      jobject pc = PlayerControllerObj(env);
      if (fWin && pc) {
        jclass pcCls = env->GetObjectClass(pc);
        jmethodID mClick = MemberMethod(env, pcCls, "windowClick", "(IIIILnet/minecraft/entity/player/EntityPlayer;)V");
        if (!mClick) {
          env->ExceptionClear();
          mClick = MemberMethod(env, pcCls, "func_78753_a", "(IIIILnet/minecraft/entity/player/EntityPlayer;)V");
        }
        if (mClick) {
          const int win = (int)env->GetIntField(cont, fWin);
          if (!env->ExceptionCheck()) {
            env->CallVoidMethod(pc, mClick, (jint)win, (jint)slot, (jint)button, (jint)mode, player);
            ok = !env->ExceptionCheck();
            if (!ok) env->ExceptionClear();
          } else {
            env->ExceptionClear();
          }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(pcCls);
        env->DeleteLocalRef(pc);
      } else {
        if (!fWin) env->ExceptionClear();
        if (pc) env->DeleteLocalRef(pc);
      }
      env->DeleteLocalRef(cCls);
      env->DeleteLocalRef(cont);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

// Puntuacion de armadura: reduccion + proteccion*1.5 (estilo JAR).
static float ArmorValue(JNIEnv* env, jobject stack, int type) {
  jobject item = StackItem(env, stack);
  if (!item) return -1.0f;
  bool armor = IsInstance(env, item, "net/minecraft/item/ItemArmor");
  float value = -1.0f;
  if (armor) {
    jclass iCls = env->GetObjectClass(item);
    jfieldID fType = MemberField(env, iCls, "armorType", "I");
    if (!fType) { env->ExceptionClear(); fType = MemberField(env, iCls, "field_77881_a", "I"); }
    jfieldID fRed = MemberField(env, iCls, "damageReduceAmount", "I");
    if (!fRed) { env->ExceptionClear(); fRed = MemberField(env, iCls, "field_77879_b", "I"); }
    if (fType && fRed && env->GetIntField(item, fType) == type) {
      value = (float)env->GetIntField(item, fRed);
      if (env->ExceptionCheck()) { env->ExceptionClear(); value = -1.0f; }
      else {
        // Proteccion: NBTTag ench id 0 suma nivel*1.5.
        std::vector<std::pair<int, int>> enchs;
        StackEnchants(env, stack, enchs);
        for (const auto& e : enchs) {
          if (e.first == 0) value += (float)e.second * 1.5f;
        }
      }
    } else {
      if (!fType || !fRed) env->ExceptionClear();
    }
    env->DeleteLocalRef(iCls);
  }
  env->DeleteLocalRef(item);
  return value;
}

bool AutoEquipArmor(int delayMs, bool onlyBetter) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;
  static ULONGLONG s_last = 0;
  const ULONGLONG now = GetTickCount64();
  if (now - s_last < (ULONGLONG)(std::max)(0, delayMs)) return false;

  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jfieldID fInv = MemberField(env, pCls, "inventory", "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (!fInv) { env->ExceptionClear(); fInv = MemberField(env, pCls, "bi", "Lwm;"); }
  bool moved = false;
  if (fInv) {
    jobject inv = env->GetObjectField(player, fInv);
    if (inv && !env->ExceptionCheck()) {
      jclass invCls = env->GetObjectClass(inv);
      jfieldID fMain = MemberField(env, invCls, "mainInventory", "[Lnet/minecraft/item/ItemStack;");
      if (!fMain) { env->ExceptionClear(); fMain = MemberField(env, invCls, "field_70462_a", "[Lnet/minecraft/item/ItemStack;"); }
      jfieldID fArmor = MemberField(env, invCls, "armorInventory", "[Lnet/minecraft/item/ItemStack;");
      if (!fArmor) { env->ExceptionClear(); fArmor = MemberField(env, invCls, "field_70460_b", "[Lnet/minecraft/item/ItemStack;"); }
      if (fMain && fArmor) {
        jobjectArray main = (jobjectArray)env->GetObjectField(inv, fMain);
        jobjectArray armor = (jobjectArray)env->GetObjectField(inv, fArmor);
        if (main && armor && !env->ExceptionCheck()) {
          // Por pieza (0=botas..3=casco, type=3-i): mejor del inventario.
          for (int i = 0; i < 4 && !moved; ++i) {
            const int type = 3 - i;
            jobject cur = env->GetObjectArrayElement(armor, i);
            float curVal = 0.0f;
            if (cur && !env->ExceptionCheck()) {
              curVal = ArmorValue(env, cur, type);
              if (curVal < 0.0f) curVal = 0.0f;
              env->DeleteLocalRef(cur);
            } else {
              env->ExceptionClear();
            }
            int best = -1;
            float bestVal = curVal;
            for (int sIdx = 9; sIdx < 36; ++sIdx) {
              jobject st = env->GetObjectArrayElement(main, sIdx);
              if (!st || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
              const float v = ArmorValue(env, st, type);
              env->DeleteLocalRef(st);
              if (v > bestVal) {
                bestVal = v;
                best = sIdx;
              }
            }
            if (best >= 0 && (!onlyBetter || bestVal > curVal)) {
              // Shift-click: el inventario mueve la pieza a su slot.
              if (WindowClick(best, 0, 1)) moved = true;
            }
          }
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(invCls);
      env->DeleteLocalRef(inv);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  if (moved) s_last = now;
  return moved;
}

int FindGapSlot() {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 64);
  if (!frame.ok) return -1;
  static const char* kGap[] = { "net/minecraft/item/ItemAppleGold" };
  return ScanHotbar(env, kGap, 1, false, nullptr, 0);
}

int FindRodSlot() {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 64);
  if (!frame.ok) return -1;
  static const char* kRod[] = { "net/minecraft/item/ItemFishingRod" };
  return ScanHotbar(env, kRod, 1, false, nullptr, 0);
}

int FindThrowableSlot() {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 64);
  if (!frame.ok) return -1;
  static const char* kThrow[] = {
    "net/minecraft/item/ItemSnowball", "net/minecraft/item/ItemEgg",
  };
  return ScanHotbar(env, kThrow, 2, false, nullptr, 0);
}

int FindBestWeaponSlot() {
  if (!g_resolved) return -1;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1;
  LocalFrame frame(env, 128);
  if (!frame.ok) return -1;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return -1; }
  jclass pCls = env->GetObjectClass(player);
  jfieldID fInv = MemberField(env, pCls, "inventory", "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (!fInv) { env->ExceptionClear(); fInv = MemberField(env, pCls, "bi", "Lwm;"); }
  int best = -1;
  float bestScore = -1.0f;
  if (fInv) {
    jobject inv = env->GetObjectField(player, fInv);
    if (inv && !env->ExceptionCheck()) {
      jclass invCls = env->GetObjectClass(inv);
      jfieldID fMain = MemberField(env, invCls, "mainInventory", "[Lnet/minecraft/item/ItemStack;");
      if (!fMain) { env->ExceptionClear(); fMain = MemberField(env, invCls, "field_70462_a", "[Lnet/minecraft/item/ItemStack;"); }
      if (fMain) {
        jobjectArray arr = (jobjectArray)env->GetObjectField(inv, fMain);
        if (arr && !env->ExceptionCheck()) {
          const jsize n = env->GetArrayLength(arr);
          std::vector<std::pair<int, int>> enchs;
          for (jsize i = 0; i < n && i < 9; ++i) {
            jobject stack = env->GetObjectArrayElement(arr, i);
            if (!stack || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
            jobject item = StackItem(env, stack);
            float score = -1.0f;
            if (item) {
              const bool sword = IsInstance(env, item, "net/minecraft/item/ItemSword");
              const bool axe = !sword && IsInstance(env, item, "net/minecraft/item/ItemAxe");
              if (sword || axe) {
                const std::string nm = ClassSimpleName(env, item);
                float base = 4.0f;
                if (nm.find("Diamond") != std::string::npos) base = 7.0f;
                else if (nm.find("Iron") != std::string::npos) base = 6.0f;
                else if (nm.find("Stone") != std::string::npos) base = 5.0f;
                else if (nm.find("Gold") != std::string::npos) base = 4.0f;
                else if (nm.find("Wood") != std::string::npos) base = 4.0f;
                if (axe) base -= 1.0f;
                StackEnchants(env, stack, enchs);
                float sharp = 0.0f;
                for (const auto& e : enchs) {
                  if (e.first == 16 && e.second > sharp) sharp = (float)e.second;
                }
                score = base + sharp * 1.25f + (sword ? 0.5f : 0.0f);
              }
              env->DeleteLocalRef(item);
            }
            env->DeleteLocalRef(stack);
            if (score > bestScore) {
              bestScore = score;
              best = (int)i;
            }
          }
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(invCls);
      env->DeleteLocalRef(inv);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return best;
}

bool GetLocalHealth(float& hp, float& maxHp) {
  hp = 20.0f;
  maxHp = 20.0f;
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass c = env->GetObjectClass(player);
  jmethodID mHp = MemberMethod(env, c, "getHealth", "()F");
  if (!mHp) { env->ExceptionClear(); mHp = MemberMethod(env, c, "func_110143_aJ", "()F"); }
  jmethodID mMax = MemberMethod(env, c, "getMaxHealth", "()F");
  if (!mMax) { env->ExceptionClear(); mMax = MemberMethod(env, c, "func_110138_aP", "()F"); }
  bool ok = false;
  if (mHp && mMax) {
    hp = env->CallFloatMethod(player, mHp);
    maxHp = env->CallFloatMethod(player, mMax);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  env->DeleteLocalRef(player);
  return ok;
}

bool IsTeammateNear(double x, double y, double z, float maxDist) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  jobject e = NearestEntity(env, world, player, x, y, z, maxDist, false, nullptr);
  bool team = false;
  if (e) {
    team = SameTeam(env, world, player, e);
    env->DeleteLocalRef(e);
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return team;
}

bool IsBestTargetTeammate(float range) {
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(world);
    return false;
  }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  bool team = false;
  if (list && !env->ExceptionCheck()) {
    double best = range;
    jobject bestE = nullptr;
    const int size = env->CallIntMethod(list, g_listSize);
    if (!env->ExceptionCheck()) {
      for (int i = 0; i < size; ++i) {
        jobject e = env->CallObjectMethod(list, g_listGet, i);
        if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (player && env->IsSameObject(e, player)) { env->DeleteLocalRef(e); continue; }
        double ex, ey, ez;
        if (EntPos(env, e, ex, ey, ez)) {
          const double dx = ex - px, dz = ez - pz;
          const double d = sqrt(dx * dx + dz * dz);
          if (d <= best) {
            best = d;
            if (bestE) env->DeleteLocalRef(bestE);
            bestE = e;
            e = nullptr;
          }
        }
        if (e) env->DeleteLocalRef(e);
      }
    } else {
      env->ExceptionClear();
    }
    if (bestE) {
      team = SameTeam(env, world, player, bestE);
      env->DeleteLocalRef(bestE);
    }
  } else {
    env->ExceptionClear();
  }
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return team;
}

// ---------------------------------------------------------------------------
//  Chams 3D: re-render del modelo real del jugador con el renderer del JUEGO
// ---------------------------------------------------------------------------
// (2026-09-23) El JAR (visual.Chams) engancha RenderPlayerEvent$Pre/Post y
// activa GL_POLYGON_OFFSET_FILL con glPolygonOffset(1.0f, -1000000.0f): el modelo
// -con SU textura y SU iluminacion- se dibuja por delante del depth del mundo, o
// sea visible a traves de cualquier bloque. No es una caja ni un quad.
//
// Aqui no se re-implementa el modelo: se vuelve a llamar a
// RenderManager.renderEntityStatic, el mismo que usa el juego en el frame. El
// estado GL (polygon offset / blend / depth) lo pone el llamante (pase 3D de
// Hooks.cpp) para que el coste por entidad sea minimo.
// `includeInvisible` = opcion "Show invis" del modulo.

// RenderManager cacheado + su renderEntityStatic.
//
// OJO (2026-09-23, fallo corregido antes de que llegara a produccion): en 1.8 el
// campo obfuscado `field_71460_t` de Minecraft NO es el RenderManager, es el
// EntityRenderer (la propia referencia lo confirma: NameTags hace
// `ReflectionHelper.findMethod(EntityRenderer.class, mc.field_71460_t, ...)`).
// Buscarlo como `RenderManager` fallaba SIEMPRE y el Chams no dibujaba nada. La
// via correcta es el accesor `getRenderManager` / `func_175598_ae`.
static jobject s_rmGlobal = nullptr;
static bool s_rmLookedUp = false;
static jmethodID s_mRenderStatic = nullptr;

static jobject RenderManagerObj(JNIEnv* env) {
  if (s_rmGlobal) return s_rmGlobal;
  if (s_rmLookedUp) return nullptr;
  if (!env || !g_minecraft) return nullptr;
  s_rmLookedUp = true;
  jobject rm = nullptr;
  jclass clsMc = env->GetObjectClass(g_minecraft);
  if (clsMc) {
    jmethodID m = MemberMethod(env, clsMc, "func_175598_ae",
                                   "()Lnet/minecraft/client/renderer/entity/RenderManager;");
    if (!m) {
      env->ExceptionClear();
      m = MemberMethod(env, clsMc, "getRenderManager",
                           "()Lnet/minecraft/client/renderer/entity/RenderManager;");
    }
    if (m) {
      rm = env->CallObjectMethod(g_minecraft, m);
      if (env->ExceptionCheck()) { env->ExceptionClear(); rm = nullptr; }
    } else {
      env->ExceptionClear();
      jfieldID f = MemberField(env, clsMc, "renderManager",
                                   "Lnet/minecraft/client/renderer/entity/RenderManager;");
      if (f) {
        rm = env->GetObjectField(g_minecraft, f);
        if (env->ExceptionCheck()) { env->ExceptionClear(); rm = nullptr; }
      } else {
        env->ExceptionClear();
      }
    }
    env->DeleteLocalRef(clsMc);
  }
  if (!rm) return nullptr;
  jclass clsRm = env->GetObjectClass(rm);
  if (clsRm) {
    if (!s_mRenderStatic) s_mRenderStatic = MemberMethod(env, clsRm, "func_147940_a", "(Lnet/minecraft/entity/Entity;FZ)Z");
    if (!s_mRenderStatic) { env->ExceptionClear(); s_mRenderStatic = MemberMethod(env, clsRm, "renderEntityStatic", "(Lnet/minecraft/entity/Entity;FZ)Z"); }
    if (!s_mRenderStatic) { env->ExceptionClear(); s_mRenderStatic = MemberMethod(env, clsRm, "func_147940_a", "(Lnet/minecraft/entity/Entity;FZ)V"); }
    if (!s_mRenderStatic) { env->ExceptionClear(); s_mRenderStatic = MemberMethod(env, clsRm, "renderEntityStatic", "(Lnet/minecraft/entity/Entity;FZ)V"); }
    env->DeleteLocalRef(clsRm);
  } else {
    env->ExceptionClear();
  }
  if (!s_mRenderStatic) { env->DeleteLocalRef(rm); return nullptr; }
  s_rmGlobal = env->NewGlobalRef(rm);
  env->DeleteLocalRef(rm);
  return s_rmGlobal;
}
// NameTags: apaga el nombre vanilla de los jugadores del mundo. En 1.8 el metodo
// es `Entity.setCustomNameVisible(boolean)` (srg: func_174805_g). El JAR lo llama
// cada frame en su render3d de Mode2, asi que aqui se hace bajo demanda desde
// DrawNameTags (barato: solo cuando el ajuste esta activo).
bool SetVanillaNameTagsHidden(bool hidden) {
  if (!g_resolved || !g_minecraft || !g_fPlayerEntities) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) { env->ExceptionClear(); return false; }
  const int size = (g_listSize) ? env->CallIntMethod(list, g_listSize) : 0;
  if (env->ExceptionCheck() || size <= 0) { env->ExceptionClear(); return false; }
  jclass clsPlayer = CachedClass(env, "net/minecraft/entity/player/EntityPlayer");
  int touched = 0;
  for (int i = 0; i < size; ++i) {
    jobject e = env->CallObjectMethod(list, g_listGet, i);
    if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if (!clsPlayer || !env->IsInstanceOf(e, clsPlayer)) { env->DeleteLocalRef(e); continue; }
    jclass c = env->GetObjectClass(e);
    jmethodID m = c ? MemberMethod(env, c, "setCustomNameVisible", "(Z)V") : nullptr;
    if (!m) { env->ExceptionClear(); m = c ? MemberMethod(env, c, "func_174805_g", "(Z)V") : nullptr; }
    if (m) {
      // hidden=true -> setCustomNameVisible(FALSE) = oculta la etiqueta.
      env->CallVoidMethod(e, m, hidden ? JNI_FALSE : JNI_TRUE);
      if (env->ExceptionCheck()) env->ExceptionClear(); else ++touched;
    } else {
      env->ExceptionClear();
    }
    if (c) env->DeleteLocalRef(c);
    env->DeleteLocalRef(e);
  }
  return touched > 0;
}



// Posicion interpolada de una entidad (lastTickPos + delta * partialTicks), que
// es la que el juego usa para renderizar en el frame.
static bool EntPosInterp(JNIEnv* env, jobject e, float partialTicks, double& x, double& y, double& z) {
  if (!e) return false;
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return false; }
  jfieldID fpx = FindField3(env, c, "posX", "field_70165_t", "s", "D");
  jfieldID fpy = FindField3(env, c, "posY", "field_70163_u", "t", "D");
  jfieldID fpz = FindField3(env, c, "posZ", "field_70161_v", "u", "D");
  jfieldID flx = FindField3(env, c, "lastTickPosX", "field_70142_S", nullptr, "D");
  jfieldID fly = FindField3(env, c, "lastTickPosY", "field_70137_T", nullptr, "D");
  jfieldID flz = FindField3(env, c, "lastTickPosZ", "field_70136_U", nullptr, "D");
  bool ok = false;
  if (fpx && fpy && fpz && flx && fly && flz) {
    const double cx = env->GetDoubleField(e, fpx);
    const double cy = env->GetDoubleField(e, fpy);
    const double cz = env->GetDoubleField(e, fpz);
    const double lx = env->GetDoubleField(e, flx);
    const double ly = env->GetDoubleField(e, fly);
    const double lz = env->GetDoubleField(e, flz);
    if (env->ExceptionCheck()) { env->ExceptionClear(); }
    else {
      x = lx + (cx - lx) * (double)partialTicks;
      y = ly + (cy - ly) * (double)partialTicks;
      z = lz + (cz - lz) * (double)partialTicks;
      ok = true;
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return ok;
}
bool RenderPlayerModels(float maxRange, bool includeInvisible) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 96);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = g_fPlayerEntities ? env->GetObjectField(world, g_fPlayerEntities) : nullptr;
  if (env->ExceptionCheck() || !list) { env->ExceptionClear(); return false; }
  double px = 0.0, py = 0.0, pz = 0.0;
  float pyaw = 0.0f, ppitch = 0.0f;
  GetLocalPlayer(px, py, pz, pyaw, ppitch);

  jobject rm = RenderManagerObj(env);
  if (!rm) {
    env->ExceptionClear();
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;   // jar sin renderEntityStatic: el llamante cae al cubo
  }

  // partialTicks: el JAR renderiza con la interpolacion del frame actual.
  float pt = 1.0f;
  GetRenderPartialTicks(pt);

  const int size = env->CallIntMethod(list, g_listSize);
  if (env->ExceptionCheck()) {
    env->ExceptionClear();
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jclass clsPlayer = CachedClass(env, "net/minecraft/entity/player/EntityPlayer");
  int drawn = 0;
  for (int i = 0; i < size && drawn < 64; ++i) {
    jobject e = env->CallObjectMethod(list, g_listGet, i);
    if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if (!clsPlayer || !env->IsInstanceOf(e, clsPlayer)) { env->DeleteLocalRef(e); continue; }
    double ex, ey, ez;
    if (!EntPos(env, e, ex, ey, ez)) { env->DeleteLocalRef(e); continue; }
    const double dx = ex - px, dy = ey - py, dz = ez - pz;
    if (sqrt(dx * dx + dy * dy + dz * dz) > (double)maxRange) { env->DeleteLocalRef(e); continue; }
    if (!includeInvisible) {
      jclass c = env->GetObjectClass(e);
      if (c) {
        jmethodID mInv = MemberMethod(env, c, "isInvisible", "()Z");
        if (!mInv) { env->ExceptionClear(); mInv = MemberMethod(env, c, "func_82150_aj", "()Z"); }
        if (mInv) {
          const bool inv = env->CallBooleanMethod(e, mInv) == JNI_TRUE;
          if (env->ExceptionCheck()) env->ExceptionClear();
          env->DeleteLocalRef(c);
          if (inv) { env->DeleteLocalRef(e); continue; }
        } else {
          env->ExceptionClear();
          env->DeleteLocalRef(c);
        }
      } else {
        env->ExceptionClear();
      }
    }
    // El renderer del juego usa float en su firma: con varargs C el float se
    // promociona a double y el frame puede desalinearse, asi que se pasan los
    // argumentos como `jvalue` (version ...A). El metodo devuelve boolean en srg
    // y void en algunas builds: se prueban ambas variantes.
    jvalue args[2];
    args[0].f = pt;
    args[1].z = JNI_TRUE;
    env->CallBooleanMethodA(rm, s_mRenderStatic, args);
    if (env->ExceptionCheck()) {
      env->ExceptionClear();
      env->CallVoidMethodA(rm, s_mRenderStatic, args);
      if (env->ExceptionCheck()) env->ExceptionClear();
    }
    env->DeleteLocalRef(e);
    ++drawn;
  }
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return drawn > 0;
}

// Timer.renderPartialTicks (1.8 srg: field_71428_T -> Minecraft.timer).
bool GetRenderPartialTicks(float& partialTicks) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jclass clsMc = env->GetObjectClass(g_minecraft);
  if (!clsMc) { env->ExceptionClear(); return false; }
  jfieldID fT = MemberField(env, clsMc, "timer", "Lnet/minecraft/util/Timer;");
  if (!fT) { env->ExceptionClear(); fT = MemberField(env, clsMc, "field_71428_T", "Lnet/minecraft/util/Timer;"); }
  env->DeleteLocalRef(clsMc);
  if (!fT) { env->ExceptionClear(); return false; }
  jobject timer = env->GetObjectField(g_minecraft, fT);
  if (!timer || env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  jclass clsT = env->GetObjectClass(timer);
  bool ok = false;
  if (clsT) {
    jfieldID fP = MemberField(env, clsT, "renderPartialTicks", "F");
    if (!fP) { env->ExceptionClear(); fP = MemberField(env, clsT, "field_74281_c", "F"); }
    if (fP) {
      partialTicks = env->GetFloatField(timer, fP);
      if (env->ExceptionCheck()) { env->ExceptionClear(); } else { ok = true; }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(clsT);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(timer);
  return ok;
}


// ---------------------------------------------------------------------------
//  Pase 3D del cliente: matrices de camara del JUEGO
// ---------------------------------------------------------------------------
// (2026-09-23) Para dibujar en coordenadas de MUNDO desde el hook de swap hay que
// reproducir el estado de matrices que el juego deja en su frame. Se hace por la
// via exacta y sin adivinar: se llama al propio `setupCameraTransform` del
// EntityRenderer (lo mismo que hace NameTags del JAR con ReflectionHelper), que
// deja proyeccion + modelview del mundo (incluido el bob de camara). Ademas se
// refresca `RenderManager.viewerPos*` con la posicion interpolada del render view
// entity: `renderEntityStatic` resta ESE valor a la posicion de la entidad, asi
// que sin actualizarlo el modelo saldria desplazado un frame.
bool SetupCameraTransform(float partialTicks) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject rm = RenderManagerObj(env);
  if (!rm) return false;

  // 1) RenderManager.viewerPos* = render view entity interpolado.
  jobject view = nullptr;
  jclass clsMc = env->GetObjectClass(g_minecraft);
  if (clsMc) {
    jmethodID m = MemberMethod(env, clsMc, "func_175606_aa", "()Lnet/minecraft/entity/Entity;");
    if (!m) { env->ExceptionClear(); m = MemberMethod(env, clsMc, "getRenderViewEntity", "()Lnet/minecraft/entity/Entity;"); }
    if (m) {
      view = env->CallObjectMethod(g_minecraft, m);
      if (env->ExceptionCheck()) { env->ExceptionClear(); view = nullptr; }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(clsMc);
  }
  if (view) {
    double vx = 0.0, vy = 0.0, vz = 0.0;
    if (EntPosInterp(env, view, partialTicks, vx, vy, vz)) {
      jclass clsRm = env->GetObjectClass(rm);
      if (clsRm) {
        // 1.8 srg: viewerPosX/Y/Z = field_78730_l / field_78731_m / field_78728_n.
        jfieldID fx = MemberField(env, clsRm, "viewerPosX", "D");
        if (!fx) { env->ExceptionClear(); fx = MemberField(env, clsRm, "field_78730_l", "D"); }
        jfieldID fy = MemberField(env, clsRm, "viewerPosY", "D");
        if (!fy) { env->ExceptionClear(); fy = MemberField(env, clsRm, "field_78731_m", "D"); }
        jfieldID fz = MemberField(env, clsRm, "viewerPosZ", "D");
        if (!fz) { env->ExceptionClear(); fz = MemberField(env, clsRm, "field_78728_n", "D"); }
        if (fx && fy && fz) {
          env->SetDoubleField(rm, fx, vx);
          env->SetDoubleField(rm, fy, vy);
          env->SetDoubleField(rm, fz, vz);
          if (env->ExceptionCheck()) env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(clsRm);
      } else {
        env->ExceptionClear();
      }
    }
    env->DeleteLocalRef(view);
  }

  // 2) EntityRenderer.setupCameraTransform(partialTicks, pass = 0).
  jobject er = nullptr;
  jclass clsMc2 = env->GetObjectClass(g_minecraft);
  if (clsMc2) {
    jfieldID f = MemberField(env, clsMc2, "entityRenderer",
                                 "Lnet/minecraft/client/renderer/EntityRenderer;");
    if (!f) {
      env->ExceptionClear();
      f = MemberField(env, clsMc2, "field_71460_t", "Lnet/minecraft/client/renderer/EntityRenderer;");
    }
    if (f) {
      er = env->GetObjectField(g_minecraft, f);
      if (env->ExceptionCheck()) { env->ExceptionClear(); er = nullptr; }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(clsMc2);
  }
  if (!er) return false;
  jclass clsEr = env->GetObjectClass(er);
  jmethodID mSetup = nullptr;
  if (clsEr) {
    mSetup = MemberMethod(env, clsEr, "func_78479_a", "(FI)V");
    if (!mSetup) { env->ExceptionClear(); mSetup = MemberMethod(env, clsEr, "setupCameraTransform", "(FI)V"); }
    env->DeleteLocalRef(clsEr);
  } else {
    env->ExceptionClear();
  }
  if (!mSetup) {
    env->ExceptionClear();
    env->DeleteLocalRef(er);
    return false;
  }
  jvalue args[2];
  args[0].f = partialTicks;
  args[1].i = 0;
  env->CallVoidMethodA(er, mSetup, args);
  const bool ok = !env->ExceptionCheck();
  if (!ok) env->ExceptionClear();
  env->DeleteLocalRef(er);
  return ok;
}

// ===========================================================================
//  Camara REAL del frame (posicion/rotacion interpoladas + FOV del juego)
// ===========================================================================
// Hasta 2026-09-29 la proyeccion propia del HUD/Chams usaba la posicion DEL TICK
// (`posX`), el yaw/pitch DEL TICK y el FOV del SLIDER (`fovSetting`). Ninguna de
// las tres es lo que el juego usa al dibujar el frame, y de ahi los dos sintomas
// reportados en juego:
//   * "la capa roja no queda pegada al jugador / se queda atras": el modelo se
//     dibuja en `lastTickPos + (pos - lastTickPos) * partialTicks`; con la
//     posicion del tick la silueta va hasta un tick por detras (0,3 bloques
//     esprintando, ~0,05 al andar) -> se ve como una capa estatica mientras el
//     jugador se mueve;
//   * "al hacer zoom el Chams se sale de los jugadores": el zoom de
//     OptiFine/Lunar NO escribe `fovSetting`; el FOV de la proyeccion sale de
//     EntityRenderer.getFovModifier(partialTicks, true).
bool GetViewCamera(ViewCamera& cam) {
  cam = ViewCamera();
  if (!g_resolved || !g_minecraft || !g_fThePlayer) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;

  // partialTicks del frame. Si no resuelve queda 1: sin interpolacion, que es el
  // comportamiento anterior (fail-open).
  float pt = 1.0f;
  GetRenderPartialTicks(pt);
  if (!(pt >= 0.0f) || pt > 1.5f) pt = 1.0f;
  cam.partialTicks = pt;

  // 1) Entidad de vista = la camara (getRenderViewEntity / func_175606_aa). Si no
  //    resuelve se usa el jugador local (mismo ojo en primera persona).
  jobject view = nullptr;
  {
    jclass clsMc = env->GetObjectClass(g_minecraft);
    if (clsMc) {
      jmethodID m = MemberMethod(env, clsMc, "func_175606_aa", "()Lnet/minecraft/entity/Entity;");
      if (!m) {
        env->ExceptionClear();
        m = MemberMethod(env, clsMc, "getRenderViewEntity", "()Lnet/minecraft/entity/Entity;");
      }
      if (m) {
        view = env->CallObjectMethod(g_minecraft, m);
        if (env->ExceptionCheck()) { env->ExceptionClear(); view = nullptr; }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(clsMc);
    } else {
      env->ExceptionClear();
    }
  }
  if (!view) {
    view = env->GetObjectField(g_minecraft, g_fThePlayer);
    if (env->ExceptionCheck()) { env->ExceptionClear(); view = nullptr; }
  }
  if (!view) return false;

  // 2) Ojo: posicion INTERPOLADA del frame + altura de ojos (getEyeHeight).
  double ex = 0.0, ey = 0.0, ez = 0.0;
  if (!EntPosInterp(env, view, pt, ex, ey, ez)) {
    env->DeleteLocalRef(view);
    return false;
  }
  float eyeH = 1.62f;
  {
    jclass c = env->GetObjectClass(view);
    if (c) {
      jmethodID m = MemberMethod(env, c, "getEyeHeight", "()F");
      if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_70047_e", "()F"); }
      if (m) {
        const jfloat r = env->CallFloatMethod(view, m);
        if (!env->ExceptionCheck() && r > 0.05f && r < 3.0f) eyeH = (float)r;
        else env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(c);
    } else {
      env->ExceptionClear();
    }
  }
  // 3) Yaw/pitch de la camara + ajustes del GameSettings (thirdPersonView y, como
  //    respaldo, fovSetting). Todo se valida antes de usarse: si un mapping
  //    resolviera a otro miembro de la misma firma, el valor se descarta.
  float yaw = 0.0f, pitch = 0.0f;
  {
    jclass c = env->GetObjectClass(view);
    if (c) {
      jfieldID f = MemberField(env, c, "rotationYaw", "F");
      if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70177_z", "F"); }
      if (f) {
        yaw = env->GetFloatField(view, f);
        if (env->ExceptionCheck() || !(yaw > -100000.0f) || !(yaw < 100000.0f)) {
          env->ExceptionClear();
          yaw = 0.0f;
        }
      } else {
        env->ExceptionClear();
      }
      f = MemberField(env, c, "rotationPitch", "F");
      if (!f) { env->ExceptionClear(); f = MemberField(env, c, "field_70125_A", "F"); }
      if (f) {
        pitch = env->GetFloatField(view, f);
        if (env->ExceptionCheck() || !(pitch > -200.0f) || !(pitch < 200.0f)) {
          env->ExceptionClear();
          pitch = 0.0f;
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(c);
    } else {
      env->ExceptionClear();
    }
  }
  float fovSetting = 70.0f;
  int tp = 0;
  {
    jclass clsMc = env->GetObjectClass(g_minecraft);
    jfieldID fSet = nullptr;
    if (clsMc) {
      fSet = MemberField(env, clsMc, "gameSettings",
                              "Lnet/minecraft/client/settings/GameSettings;");
      if (!fSet) {
        env->ExceptionClear();
        fSet = MemberField(env, clsMc, "field_71474_y",
                                "Lnet/minecraft/client/settings/GameSettings;");
      }
      env->DeleteLocalRef(clsMc);
    } else {
      env->ExceptionClear();
    }
    jobject gs = fSet ? env->GetObjectField(g_minecraft, fSet) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); gs = nullptr; }
    if (gs) {
      jclass gsCls = env->GetObjectClass(gs);
      if (gsCls) {
        jfieldID fTp = MemberField(env, gsCls, "thirdPersonView", "I");
        if (!fTp) { env->ExceptionClear(); fTp = MemberField(env, gsCls, "field_74320_O", "I"); }
        if (fTp) {
          const jint v = env->GetIntField(gs, fTp);
          if (!env->ExceptionCheck() && v >= 0 && v <= 2) tp = (int)v;
          else env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        jfieldID fFov = MemberField(env, gsCls, "fovSetting", "F");
        if (!fFov) { env->ExceptionClear(); fFov = MemberField(env, gsCls, "field_74334_X", "F"); }
        if (fFov) {
          const jfloat v = env->GetFloatField(gs, fFov);
          if (!env->ExceptionCheck() && v >= 20.0f && v <= 120.0f) fovSetting = (float)v;
          else env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(gsCls);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(gs);
    }
  }
  // 4) Tercera persona: la camara retrocede 4 bloques desde el ojo en la direccion
  //    de la vista. El juego ademas hace un raycast contra bloques para no meterse
  //    en la pared; esa parte no se replica: la via EXACTA es la captura de las
  //    matrices GL del frame (Render/Hooks.h), que ya trae el desplazamiento final.
  if (tp != 0) {
    const float yr = yaw * 3.14159265f / 180.0f;
    const float pr = pitch * 3.14159265f / 180.0f;
    const float cp = cosf(pr);
    ex -= (double)(-sinf(yr) * cp) * 4.0;
    ey -= (double)(-sinf(pr)) * 4.0;
    ez -= (double)(cosf(yr) * cp) * 4.0;
  }
  cam.x = ex;
  cam.y = ey + (double)eyeH;
  cam.z = ez;
  cam.yaw = yaw;
  cam.pitch = pitch;
  cam.thirdPersonView = tp;
  cam.fov = fovSetting;
  cam.fovFromGame = false;

  // 5) FOV REAL de la proyeccion: EntityRenderer.getFovModifier(partialTicks,
  //    true) — privado en 1.8.9 (func_78481_a) y JNI lo llama igual. Incluye el
  //    efecto de esprint/arco/camara suave y el ZOOM de OptiFine/Lunar, que no
  //    tocan fovSetting.
  {
    jclass clsMc = env->GetObjectClass(g_minecraft);
    jfieldID fEr = nullptr;
    if (clsMc) {
      fEr = MemberField(env, clsMc, "entityRenderer",
                             "Lnet/minecraft/client/renderer/EntityRenderer;");
      if (!fEr) {
        env->ExceptionClear();
        fEr = MemberField(env, clsMc, "field_71460_t",
                               "Lnet/minecraft/client/renderer/EntityRenderer;");
      }
      env->DeleteLocalRef(clsMc);
    } else {
      env->ExceptionClear();
    }
    jobject er = fEr ? env->GetObjectField(g_minecraft, fEr) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); er = nullptr; }
    if (er) {
      jmethodID m = nullptr;
      jclass cEr = env->GetObjectClass(er);
      if (cEr) {
        m = MemberMethod(env, cEr, "getFovModifier", "(FZ)F");
        if (!m) { env->ExceptionClear(); m = MemberMethod(env, cEr, "func_78481_a", "(FZ)F"); }
        env->DeleteLocalRef(cEr);
      } else {
        env->ExceptionClear();
      }
      if (m) {
        jvalue args[2];
        args[0].f = pt;
        args[1].z = JNI_TRUE;
        const jfloat f = env->CallFloatMethodA(er, m, args);
        if (!env->ExceptionCheck() && f > 5.0f && f < 175.0f) {
          cam.fov = (float)f;
          cam.fovFromGame = true;
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(er);
    }
  }
  env->DeleteLocalRef(view);
  return true;
}

// ===========================================================================
//  Visual (spec JAR): FOV y balanceo de camara
// ===========================================================================

bool GetFov(float& fov) {
  fov = 70.0f;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  if (!mcCls) { env->ExceptionClear(); return false; }
  jfieldID fSet = MemberField(env, mcCls, "gameSettings",
                                  "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) {
    env->ExceptionClear();
    fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");
  }
  env->DeleteLocalRef(mcCls);
  if (!fSet) { env->ExceptionClear(); return false; }
  jobject gs = env->GetObjectField(g_minecraft, fSet);
  if (env->ExceptionCheck() || !gs) { env->ExceptionClear(); return false; }
  jclass gsCls = env->GetObjectClass(gs);
  if (!gsCls) { env->ExceptionClear(); env->DeleteLocalRef(gs); return false; }
  jfieldID fFov = MemberField(env, gsCls, "fovSetting", "F");
  if (!fFov) { env->ExceptionClear(); fFov = MemberField(env, gsCls, "field_74334_X", "F"); }
  bool ok = false;
  if (fFov) {
    fov = env->GetFloatField(gs, fFov);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(gsCls);
  env->DeleteLocalRef(gs);
  return ok;
}

bool SetFov(float fov) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  if (!mcCls) { env->ExceptionClear(); return false; }
  jfieldID fSet = MemberField(env, mcCls, "gameSettings",
                                  "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) {
    env->ExceptionClear();
    fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");
  }
  env->DeleteLocalRef(mcCls);
  if (!fSet) { env->ExceptionClear(); return false; }
  jobject gs = env->GetObjectField(g_minecraft, fSet);
  if (env->ExceptionCheck() || !gs) { env->ExceptionClear(); return false; }
  jclass gsCls = env->GetObjectClass(gs);
  if (!gsCls) { env->ExceptionClear(); env->DeleteLocalRef(gs); return false; }
  jfieldID fFov = MemberField(env, gsCls, "fovSetting", "F");
  if (!fFov) { env->ExceptionClear(); fFov = MemberField(env, gsCls, "field_74334_X", "F"); }
  bool ok = false;
  if (fFov) {
    env->SetFloatField(gs, fFov, (jfloat)fov);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(gsCls);
  env->DeleteLocalRef(gs);
  return ok;
}

bool ZeroCameraBob() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  if (!pCls) { env->ExceptionClear(); env->DeleteLocalRef(player); return false; }
  bool ok = false;
  const char* names[2] = { "cameraYaw", "prevCameraYaw" };
  const char* srg[2] = { "field_70140_Q", "field_70141_P" };
  for (int i = 0; i < 2; ++i) {
    jfieldID f = MemberField(env, pCls, names[i], "F");
    if (!f) { env->ExceptionClear(); f = MemberField(env, pCls, srg[i], "F"); }
    if (f) {
      env->SetFloatField(player, f, 0.0f);
      ok = !env->ExceptionCheck();
      if (!ok) { env->ExceptionClear(); break; }
    } else {
      env->ExceptionClear();
    }
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

// --- Helpers del Lote 2 de VISUAL -----------------------------------------

// GameSettings del proceso (para gamma). El llamante libera.
static jobject GameSettingsObj(JNIEnv* env) {
  if (!g_minecraft) return nullptr;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  if (!mcCls) { env->ExceptionClear(); return nullptr; }
  jfieldID fSet = MemberField(env, mcCls, "gameSettings",
                                  "Lnet/minecraft/client/settings/GameSettings;");
  if (!fSet) {
    env->ExceptionClear();
    fSet = MemberField(env, mcCls, "field_71474_y", "Lnet/minecraft/client/settings/GameSettings;");
  }
  env->DeleteLocalRef(mcCls);
  if (!fSet) { env->ExceptionClear(); return nullptr; }
  jobject gs = env->GetObjectField(g_minecraft, fSet);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return nullptr; }
  return gs;
}

bool ZeroHurtTimes(bool noDeathCam) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  if (!pCls) { env->ExceptionClear(); env->DeleteLocalRef(player); return false; }
  jfieldID fHurt = MemberField(env, pCls, "hurtTime", "I");
  if (!fHurt) { env->ExceptionClear(); fHurt = MemberField(env, pCls, "field_70737_aN", "I"); }
  bool ok = false;
  if (fHurt) {
    env->SetIntField(player, fHurt, 0);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  if (noDeathCam) {
    jfieldID fDeath = MemberField(env, pCls, "deathTime", "I");
    if (!fDeath) { env->ExceptionClear(); fDeath = MemberField(env, pCls, "field_70725_aQ", "I"); }
    if (fDeath) {
      const jint dt = env->GetIntField(player, fDeath);
      if (!env->ExceptionCheck()) {
        if (dt > 0) {
          env->SetIntField(player, fDeath, 0);
          if (env->ExceptionCheck()) env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool SetWorldTime(long long timeTicks) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jclass wCls = env->GetObjectClass(world);
  jmethodID mGet = wCls ? MemberMethod(env, wCls, "getWorldTime", "()J") : nullptr;
  if (!mGet) { env->ExceptionClear(); mGet = wCls ? MemberMethod(env, wCls, "func_72820_D", "()J") : nullptr; }
  jmethodID mSet = wCls ? MemberMethod(env, wCls, "setWorldTime", "(J)V") : nullptr;
  if (!mSet) { env->ExceptionClear(); mSet = wCls ? MemberMethod(env, wCls, "func_72877_b", "(J)V") : nullptr; }
  bool ok = false;
  if (mGet && mSet) {
    const jlong cur = env->CallLongMethod(world, mGet);
    if (env->ExceptionCheck()) {
      env->ExceptionClear();
    } else if (cur != (jlong)timeTicks) {
      env->CallVoidMethod(world, mSet, (jlong)timeTicks);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      ok = true;
    }
  } else {
    env->ExceptionClear();
  }
  if (wCls) env->DeleteLocalRef(wCls);
  env->DeleteLocalRef(world);
  return ok;
}

bool SetWeather(bool rain, bool thunder) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 48);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jclass wCls = env->GetObjectClass(world);
  jmethodID mInfo = wCls ? MemberMethod(env, wCls, "getWorldInfo",
                      "()Lnet/minecraft/world/storage/WorldInfo;") : nullptr;
  if (!mInfo) {
    env->ExceptionClear();
    mInfo = wCls ? MemberMethod(env, wCls, "func_72912_H",
                "()Lnet/minecraft/world/storage/WorldInfo;") : nullptr;
  }
  jobject info = mInfo ? env->CallObjectMethod(world, mInfo) : nullptr;
  if (env->ExceptionCheck()) { env->ExceptionClear(); info = nullptr; }
  bool ok = false;
  if (info) {
    jclass iCls = env->GetObjectClass(info);
    if (iCls) {
      jmethodID mGetRain = MemberMethod(env, iCls, "isRaining", "()Z");
      if (!mGetRain) { env->ExceptionClear(); mGetRain = MemberMethod(env, iCls, "func_76059_o", "()Z"); }
      env->ExceptionClear();
      jmethodID mSetRain = MemberMethod(env, iCls, "setRaining", "(Z)V");
      if (!mSetRain) { env->ExceptionClear(); mSetRain = MemberMethod(env, iCls, "func_76084_b", "(Z)V"); }
      env->ExceptionClear();
      jmethodID mSetRainTime = MemberMethod(env, iCls, "setRainTime", "(I)V");
      if (!mSetRainTime) { env->ExceptionClear(); mSetRainTime = MemberMethod(env, iCls, "func_176142_i", "(I)V"); }
      env->ExceptionClear();
      jmethodID mGetThunder = MemberMethod(env, iCls, "isThundering", "()Z");
      if (!mGetThunder) { env->ExceptionClear(); mGetThunder = MemberMethod(env, iCls, "func_76061_m", "()Z"); }
      env->ExceptionClear();
      jmethodID mSetThunder = MemberMethod(env, iCls, "setThundering", "(Z)V");
      if (!mSetThunder) { env->ExceptionClear(); mSetThunder = MemberMethod(env, iCls, "func_76069_a", "(Z)V"); }
      env->ExceptionClear();
      jmethodID mSetThunderTime = MemberMethod(env, iCls, "setThunderTime", "(I)V");
      if (!mSetThunderTime) { env->ExceptionClear(); mSetThunderTime = MemberMethod(env, iCls, "func_76090_f", "(I)V"); }
      if (!mSetThunderTime) { env->ExceptionClear(); mSetThunderTime = MemberMethod(env, iCls, "func_76080_g", "(I)V"); }
      env->ExceptionClear();
      bool any = false;
      if (mGetRain && mSetRain) {
        const bool cur = (env->CallBooleanMethod(info, mGetRain) == JNI_TRUE);
        if (env->ExceptionCheck()) {
          env->ExceptionClear();
        } else if (cur != rain) {
          if (mSetRainTime && rain) {
            env->CallVoidMethod(info, mSetRainTime, (jint)0);
            if (env->ExceptionCheck()) env->ExceptionClear();
          }
          if (mSetThunderTime && rain) {
            env->CallVoidMethod(info, mSetThunderTime, (jint)2147483647);
            if (env->ExceptionCheck()) env->ExceptionClear();
          }
          env->CallVoidMethod(info, mSetRain, (jboolean)rain);
          if (env->ExceptionCheck()) env->ExceptionClear();
          else any = true;
        } else {
          any = true;
        }
      } else {
        env->ExceptionClear();
      }
      if (mGetThunder && mSetThunder) {
        const bool cur = (env->CallBooleanMethod(info, mGetThunder) == JNI_TRUE);
        if (env->ExceptionCheck()) {
          env->ExceptionClear();
        } else if (cur != thunder) {
          if (mSetThunderTime) {
            env->CallVoidMethod(info, mSetThunderTime, (jint)(thunder ? 2147483647 : 0));
            if (env->ExceptionCheck()) env->ExceptionClear();
          }
          env->CallVoidMethod(info, mSetThunder, (jboolean)thunder);
          if (env->ExceptionCheck()) env->ExceptionClear();
          else any = true;
        } else {
          any = true;
        }
      } else {
        env->ExceptionClear();
      }
      ok = any;
      env->DeleteLocalRef(iCls);
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(info);
  } else {
    env->ExceptionClear();
  }
  if (wCls) env->DeleteLocalRef(wCls);
  env->DeleteLocalRef(world);
  return ok;
}

bool GetGamma(float& gamma) {
  gamma = 0.0f;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject gs = GameSettingsObj(env);
  if (!gs) return false;
  jclass gsCls = env->GetObjectClass(gs);
  if (!gsCls) { env->ExceptionClear(); env->DeleteLocalRef(gs); return false; }
  jfieldID f = MemberField(env, gsCls, "gammaSetting", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, gsCls, "field_74333_Y", "F"); }
  bool ok = false;
  if (f) {
    gamma = env->GetFloatField(gs, f);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(gsCls);
  env->DeleteLocalRef(gs);
  return ok;
}

bool SetGamma(float gamma) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject gs = GameSettingsObj(env);
  if (!gs) return false;
  jclass gsCls = env->GetObjectClass(gs);
  if (!gsCls) { env->ExceptionClear(); env->DeleteLocalRef(gs); return false; }
  jfieldID f = MemberField(env, gsCls, "gammaSetting", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, gsCls, "field_74333_Y", "F"); }
  bool ok = false;
  if (f) {
    env->SetFloatField(gs, f, (jfloat)gamma);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(gsCls);
  env->DeleteLocalRef(gs);
  return ok;
}

// Vision nocturna (PotionEffect id 16). visible = "Potion Visible".
bool AddNightVision(bool visible) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass peCls = CachedClass(env, "net/minecraft/potion/PotionEffect");
  jclass pCls = env->GetObjectClass(player);
  jmethodID mAdd = pCls ? MemberMethod(env, pCls, "addPotionEffect",
      "(Lnet/minecraft/potion/PotionEffect;)V") : nullptr;
  if (!mAdd) {
    env->ExceptionClear();
    mAdd = pCls ? MemberMethod(env, pCls, "func_70690_d",
        "(Lnet/minecraft/potion/PotionEffect;)V") : nullptr;
  }
  env->ExceptionClear();
  bool ok = false;
  if (peCls && mAdd) {
    jmethodID ctor5 = MemberMethod(env, peCls, "<init>", "(IIIZZ)V");
    if (!ctor5) env->ExceptionClear();
    jobject eff = nullptr;
    if (ctor5) {
      eff = env->NewObject(peCls, ctor5, (jint)16, (jint)999999, (jint)0,
                           (jboolean)false, (jboolean)visible);
    } else {
      jmethodID ctor4 = MemberMethod(env, peCls, "<init>", "(IIIZ)V");
      if (!ctor4) env->ExceptionClear();
      if (ctor4) {
        eff = env->NewObject(peCls, ctor4, (jint)16, (jint)999999, (jint)0,
                             (jboolean)visible);
      }
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); eff = nullptr; }
    if (eff) {
      env->CallVoidMethod(player, mAdd, eff);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
      env->DeleteLocalRef(eff);
    }
  } else {
    env->ExceptionClear();
  }
  if (pCls) env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool RemoveNightVision() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jmethodID m = pCls ? MemberMethod(env, pCls, "removePotionEffect", "(I)V") : nullptr;
  if (!m) { env->ExceptionClear(); m = pCls ? MemberMethod(env, pCls, "func_82170_o", "(I)V") : nullptr; }
  bool ok = false;
  if (m) {
    env->CallVoidMethod(player, m, (jint)16);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  if (pCls) env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool GetFps(int& fps) {
  fps = 0;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  if (!mcCls) { env->ExceptionClear(); return false; }
  jfieldID f = MemberField(env, mcCls, "debugFPS", "I");
  if (!f) { env->ExceptionClear(); f = MemberField(env, mcCls, "field_71470_ab", "I"); }
  bool ok = false;
  if (f) {
    fps = env->GetIntField(g_minecraft, f);
    ok = !env->ExceptionCheck();
    if (!ok) { env->ExceptionClear(); fps = 0; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return ok;
}

bool GetBiomeName(std::string& name) {
  name.clear();
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 48);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  double px, py, pz;
  float yaw, pitch;
  if (!GetLocalPlayer(px, py, pz, yaw, pitch)) { env->DeleteLocalRef(world); return false; }
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  jclass wCls = env->GetObjectClass(world);
  jmethodID mBiome = wCls ? MemberMethod(env, wCls, "getBiomeGenForCoords",
      "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/world/biome/BiomeGenBase;") : nullptr;
  if (!mBiome) {
    env->ExceptionClear();
    mBiome = wCls ? MemberMethod(env, wCls, "func_180494_b",
        "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/world/biome/BiomeGenBase;") : nullptr;
  }
  bool ok = false;
  if (posCtor && mBiome) {
    jobject bp = env->NewObject(posCls, posCtor, (jint)floor(px), (jint)floor(py), (jint)floor(pz));
    if (bp && !env->ExceptionCheck()) {
      jobject biome = env->CallObjectMethod(world, mBiome, bp);
      if (env->ExceptionCheck()) { env->ExceptionClear(); biome = nullptr; }
      if (biome) {
        jclass bCls = env->GetObjectClass(biome);
        jmethodID mName = bCls ? MemberMethod(env, bCls, "getBiomeName", "()Ljava/lang/String;") : nullptr;
        if (!mName) {
          env->ExceptionClear();
          mName = bCls ? MemberMethod(env, bCls, "field_76791_y", "Ljava/lang/String;") : nullptr;
        }
        if (mName) {
          jobject nm = env->CallObjectMethod(biome, mName);
          if (!env->ExceptionCheck() && nm) {
            const char* utf = env->GetStringUTFChars((jstring)nm, nullptr);
            if (utf) {
              name = utf;
              ok = !name.empty();
              env->ReleaseStringUTFChars((jstring)nm, utf);
            }
            env->DeleteLocalRef(nm);
          } else {
            env->ExceptionClear();
          }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(bCls);
        env->DeleteLocalRef(biome);
      }
      env->DeleteLocalRef(bp);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  if (wCls) env->DeleteLocalRef(wCls);
  env->DeleteLocalRef(world);
  return ok;
}

bool ConsumeMouseWheel(int& dwheel) {
  dwheel = 0;
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jclass cls = FindClassCached(env, "org/lwjgl/input/Mouse");
  if (!cls) { env->ExceptionClear(); return false; }
  jmethodID m = StaticMethod(env, cls, "getDWheel", "()I");
  bool ok = false;
  if (m) {
    dwheel = env->CallStaticIntMethod(cls, m);
    ok = !env->ExceptionCheck();
    if (!ok) { env->ExceptionClear(); dwheel = 0; }
  } else {
    env->ExceptionClear();
  }
  return ok;
}

// ===========================================================================
//  JumpReset (spec JAR): atacante real (getAITarget) y su estado
// ===========================================================================

// Datos del atacante que usa el JAR: ticksExisted/hurtTime/getEntityId del
// jugador, getLastAttackerTime (func_142013_aG) y getAITarget (func_110144_aD).
bool GetAttackInfo(int& ticksExisted, int& selfId, int& hurtTime, int& lastAttackerTime,
                   bool& hasAttacker, bool& attackerIsPlayer, double& dist3,
                   bool& attackerSwinging, bool& attackerHurtRecent,
                   bool& attackerWeapon, bool& attackerSprinting, bool& attackerBlocking) {
  ticksExisted = 0; selfId = 0; hurtTime = 0; lastAttackerTime = 0;
  hasAttacker = attackerIsPlayer = false; dist3 = 0.0;
  attackerSwinging = attackerHurtRecent = attackerWeapon = false;
  attackerSprinting = false; attackerBlocking = false;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 160);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  if (!pCls) { env->ExceptionClear(); env->DeleteLocalRef(player); return false; }
  bool ok = false;
  jfieldID fTicks = MemberField(env, pCls, "ticksExisted", "I");
  if (!fTicks) { env->ExceptionClear(); fTicks = MemberField(env, pCls, "field_70173_aa", "I"); }
  if (fTicks) {
    ticksExisted = env->GetIntField(player, fTicks);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  jfieldID fHurt = MemberField(env, pCls, "hurtTime", "I");
  if (!fHurt) { env->ExceptionClear(); fHurt = MemberField(env, pCls, "field_70737_aN", "I"); }
  if (fHurt) {
    hurtTime = env->GetIntField(player, fHurt);
    if (env->ExceptionCheck()) { env->ExceptionClear(); hurtTime = 0; }
  } else {
    env->ExceptionClear();
  }
  jmethodID mId = MemberMethod(env, pCls, "getEntityId", "()I");
  if (!mId) { env->ExceptionClear(); mId = MemberMethod(env, pCls, "func_145782_y", "()I"); }
  if (mId) {
    selfId = env->CallIntMethod(player, mId);
    if (env->ExceptionCheck()) { env->ExceptionClear(); selfId = 0; }
  } else {
    env->ExceptionClear();
  }
  jmethodID mLast = MemberMethod(env, pCls, "getLastAttackerTime", "()I");
  if (!mLast) { env->ExceptionClear(); mLast = MemberMethod(env, pCls, "func_142013_aG", "()I"); }
  if (mLast) {
    lastAttackerTime = env->CallIntMethod(player, mLast);
    if (env->ExceptionCheck()) { env->ExceptionClear(); lastAttackerTime = ticksExisted; }
  } else {
    env->ExceptionClear();
    lastAttackerTime = ticksExisted;  // fail-open: la puerta de 10 ticks pasa
  }
  jmethodID mTarget = MemberMethod(env, pCls, "getAITarget", "()Lnet/minecraft/entity/EntityLivingBase;");
  if (!mTarget) {
    env->ExceptionClear();
    mTarget = MemberMethod(env, pCls, "func_110144_aD", "()Lnet/minecraft/entity/EntityLivingBase;");
  }
  jobject att = nullptr;
  if (mTarget) {
    att = env->CallObjectMethod(player, mTarget);
    if (env->ExceptionCheck()) { env->ExceptionClear(); att = nullptr; }
  } else {
    env->ExceptionClear();
  }
  if (att) {
    double ax, ay, az, px, py, pz;
    if (EntPos(env, att, ax, ay, az) && EntPos(env, player, px, py, pz)) {
      const double dx = ax - px, dy = ay - py, dz = az - pz;
      dist3 = sqrt(dx * dx + dy * dy + dz * dz);
      hasAttacker = true;
    }
    jclass eCls = CachedClass(env, "net/minecraft/entity/player/EntityPlayer");
    attackerIsPlayer = (eCls && env->IsInstanceOf(att, eCls)) ? true : false;
    jclass aCls = env->GetObjectClass(att);
    if (aCls) {
      // "golpeando": el JAR lee field_110158_av en 0..6 (swing); se acepta
      // tambien isSwingInProgress (mismo significado, fail-open).
      jfieldID fSw = MemberField(env, aCls, "isSwingInProgress", "Z");
      if (!fSw) { env->ExceptionClear(); fSw = MemberField(env, aCls, "field_82175_bq", "Z"); }
      if (fSw) {
        if (env->GetBooleanField(att, fSw)) attackerSwinging = true;
        if (env->ExceptionCheck()) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      jfieldID fSpi = MemberField(env, aCls, "swingProgressInt", "I");
      if (!fSpi) { env->ExceptionClear(); fSpi = MemberField(env, aCls, "field_110158_av", "I"); }
      if (fSpi) {
        const int sp = env->GetIntField(att, fSpi);
        if (!env->ExceptionCheck() && sp >= 0 && sp <= 6) attackerSwinging = true;
        if (env->ExceptionCheck()) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      jfieldID fAh = MemberField(env, aCls, "hurtTime", "I");
      if (!fAh) { env->ExceptionClear(); fAh = MemberField(env, aCls, "field_70737_aN", "I"); }
      if (fAh) {
        const int at = env->GetIntField(att, fAh);
        if (!env->ExceptionCheck() && at >= 0 && at <= 6) attackerHurtRecent = true;
        if (env->ExceptionCheck()) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      jmethodID mSpr = MemberMethod(env, aCls, "isSprinting", "()Z");
      if (!mSpr) { env->ExceptionClear(); mSpr = MemberMethod(env, aCls, "func_70051_ag", "()Z"); }
      if (mSpr) {
        attackerSprinting = (env->CallBooleanMethod(att, mSpr) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); attackerSprinting = true; }
      } else {
        env->ExceptionClear();
        attackerSprinting = true;  // fail-open
      }
      jmethodID mHeld = MemberMethod(env, aCls, "getHeldItem", "()Lnet/minecraft/item/ItemStack;");
      if (!mHeld) { env->ExceptionClear(); mHeld = MemberMethod(env, aCls, "func_70694_bm", "()Lnet/minecraft/item/ItemStack;"); }
      jobject stack = mHeld ? env->CallObjectMethod(att, mHeld) : nullptr;
      if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
      if (stack) {
        jclass sCls = env->GetObjectClass(stack);
        jmethodID mItem = sCls ? MemberMethod(env, sCls, "getItem", "()Lnet/minecraft/item/Item;") : nullptr;
        if (!mItem) {
          env->ExceptionClear();
          mItem = sCls ? MemberMethod(env, sCls, "func_77973_b", "()Lnet/minecraft/item/Item;") : nullptr;
        }
        jobject item = mItem ? env->CallObjectMethod(stack, mItem) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
        if (item) {
          jclass sword = CachedClass(env, "net/minecraft/item/ItemSword");
          jclass axe = CachedClass(env, "net/minecraft/item/ItemAxe");
          attackerWeapon = ((sword && env->IsInstanceOf(item, sword)) ||
                            (axe && env->IsInstanceOf(item, axe))) ? true : false;
          env->DeleteLocalRef(item);
        }
        if (sCls) env->DeleteLocalRef(sCls);
        env->DeleteLocalRef(stack);
      }
      // Bloqueando: solo EntityPlayer (isBlocking / func_71039_bw).
      jmethodID mBlk = MemberMethod(env, aCls, "isBlocking", "()Z");
      if (!mBlk) { env->ExceptionClear(); mBlk = MemberMethod(env, aCls, "func_71039_bw", "()Z"); }
      if (mBlk) {
        attackerBlocking = (env->CallBooleanMethod(att, mBlk) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); attackerBlocking = false; }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(aCls);
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(att);
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return ok;
}

// --- Lote 4 (ESP): jugadores con todos los datos que dibujan los ESP --------
static bool ReadBoundingBox(JNIEnv* env, jobject entity,
                            double& minX, double& minY, double& minZ,
                            double& maxX, double& maxY, double& maxZ);
static bool CanSeeEntity(JNIEnv* env, jobject self, jobject other);
static void ReadEntityItemMeta(JNIEnv* env, jobject e, int& count, int& itemId);

bool GetEspEntities(EspEntityInfo* out, int maxOut, float maxRange, bool includeInvisible,
                    bool withVisibility, bool withItemMeta) {
  if (!out || maxOut <= 0) return false;
  if (!g_resolved || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 512);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jclass wCls = env->GetObjectClass(world);
  jfieldID fList = wCls ? MemberField(env, wCls, "loadedEntityList", "Ljava/util/List;") : nullptr;
  if (!fList) {
    env->ExceptionClear();
    fList = wCls ? MemberField(env, wCls, "field_72996_f", "Ljava/util/List;") : nullptr;
  }
  if (wCls) env->DeleteLocalRef(wCls);
  if (!fList) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }
  jobject list = env->GetObjectField(world, fList);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject self = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
  jclass clsPlayer = CachedClass(env, "net/minecraft/entity/player/EntityPlayer");
  jclass clsItem = CachedClass(env, "net/minecraft/entity/item/EntityItem");
  jclass clsMob = CachedClass(env, "net/minecraft/entity/monster/EntityMob");
  jclass clsIMob = CachedClass(env, "net/minecraft/entity/IMob");
  jclass clsAnimal = CachedClass(env, "net/minecraft/entity/passive/EntityAnimal");
  jclass clsCreature = CachedClass(env, "net/minecraft/entity/EntityCreature");
  jclass clsTnt = CachedClass(env, "net/minecraft/entity/item/EntityTNTPrimed");
  // Chams: soportes de armadura, proyectiles (flechas, bolas de nieve, huevos,
  // perlas de ender, ...) y bolas de fuego. En un jar ofuscado sin mappings
  // estos FindClass fallan y la entidad queda sin clasificar (fail-open).
  jclass clsArmorStand = CachedClass(env, "net/minecraft/entity/item/EntityArmorStand");
  jclass clsArrow = CachedClass(env, "net/minecraft/entity/projectile/EntityArrow");
  jclass clsThrowable = CachedClass(env, "net/minecraft/entity/projectile/EntityThrowable");
  jclass clsFireball = CachedClass(env, "net/minecraft/entity/projectile/EntityFireball");
  const int size = env->CallIntMethod(list, g_listSize);
  int count = 0;
  if (!env->ExceptionCheck() && size > 0) {
    for (int i = 0; i < size && count < maxOut; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (self && env->IsSameObject(e, self)) { env->DeleteLocalRef(e); continue; }
      double ex, ey, ez;
      if (!EntPos(env, e, ex, ey, ez)) { env->DeleteLocalRef(e); continue; }
      // Interpolacion del frame (misma formula que GetEspPlayers/EntLastPos): el
      // juego dibuja el modelo en `lastTickPos + (pos - lastTickPos) * pt`, asi que
      // sin esto la silueta del Chams va un tick por detras del jugador que se
      // mueve (0,3 bloques esprintando) y se ve como una capa estatica.
      double ix = ex, iy = ey, iz = ez;
      {
        float ptEsp = 1.0f;
        GetRenderPartialTicks(ptEsp);
        double lx = 0.0, ly = 0.0, lz = 0.0;
        if (ptEsp < 0.999f && EntLastPos(env, e, lx, ly, lz)) {
          ix = lx + (ex - lx) * (double)ptEsp;
          iy = ly + (ey - ly) * (double)ptEsp;
          iz = lz + (ez - lz) * (double)ptEsp;
        }
      }
      const double dx = ix - px, dy = iy - py, dz = iz - pz;
      const double dist = sqrt(dx * dx + dy * dy + dz * dz);
      if (dist > (double)maxRange) { env->DeleteLocalRef(e); continue; }
      int kind = -1;
      if (clsItem && env->IsInstanceOf(e, clsItem)) kind = 3;
      else if (clsPlayer && env->IsInstanceOf(e, clsPlayer)) kind = 0;
      else if ((clsMob && env->IsInstanceOf(e, clsMob)) ||
               (clsIMob && env->IsInstanceOf(e, clsIMob))) kind = 1;
      else if ((clsAnimal && env->IsInstanceOf(e, clsAnimal)) ||
               (clsCreature && env->IsInstanceOf(e, clsCreature))) kind = 2;
      else if (clsTnt && env->IsInstanceOf(e, clsTnt)) kind = 5;
      // Chams: el orden importa poco (las bolas de fuego NO son arrojadizos,
      // pero si se comprobara despues bastaria: EntityFireball no hereda de
      // EntityThrowable). El soporte de armadura no es mob/animal: sin rama
      // propia se quedaria fuera de la lista.
      else if (clsArmorStand && env->IsInstanceOf(e, clsArmorStand)) kind = 6;
      else if (clsFireball && env->IsInstanceOf(e, clsFireball)) kind = 8;
      else if ((clsArrow && env->IsInstanceOf(e, clsArrow)) ||
               (clsThrowable && env->IsInstanceOf(e, clsThrowable))) kind = 7;
      if (kind < 0) { env->DeleteLocalRef(e); continue; }
      int itemCount = 0, itemId = 0;
      if (kind == 3 && withItemMeta) ReadEntityItemMeta(env, e, itemCount, itemId);
      bool invisible = false;
      jclass c = env->GetObjectClass(e);
      if (c) {
        jmethodID mInv = MemberMethod(env, c, "isInvisible", "()Z");
        if (!mInv) { env->ExceptionClear(); mInv = MemberMethod(env, c, "func_82150_aj", "()Z"); }
        if (mInv) {
          if (env->CallBooleanMethod(e, mInv) == JNI_TRUE) invisible = true;
          if (env->ExceptionCheck()) { env->ExceptionClear(); invisible = false; }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(c);
      } else {
        env->ExceptionClear();
      }
      if (invisible && !includeInvisible) { env->DeleteLocalRef(e); continue; }
      int fuse = 0;
      if (kind == 5) {
        jclass cT = env->GetObjectClass(e);
        jfieldID fFuse = cT ? MemberField(env, cT, "fuse", "I") : nullptr;
        if (!fFuse) { env->ExceptionClear(); fFuse = cT ? MemberField(env, cT, "field_70516_a", "I") : nullptr; }
        if (fFuse) {
          fuse = env->GetIntField(e, fFuse);
          if (env->ExceptionCheck()) { env->ExceptionClear(); fuse = 80; }
        } else {
          env->ExceptionClear();
          fuse = 80;   // el JAR usa 80 por defecto si no puede leer el campo
        }
        if (cT) env->DeleteLocalRef(cT);
      }
      // Luz del mundo en la entidad: Entity.getBrightness(float). Si el mapping
      // no resuelve queda 1.0 (brillo maximo), que es el comportamiento
      // fail-open que documenta la opcion "Desactivar iluminacion" del Chams.
      float brightness = 1.0f;
      {
        jclass cB = env->GetObjectClass(e);
        if (cB) {
          jmethodID mB = MemberMethod(env, cB, "func_70013_c", "(F)F");
          if (!mB) { env->ExceptionClear(); mB = MemberMethod(env, cB, "getBrightness", "(F)F"); }
          if (mB) {
            jvalue arg[1];
            arg[0].f = 0.0f;   // 1.8 no usa partialTicks en getBrightness
            const jfloat r = env->CallFloatMethodA(e, mB, arg);
            if (!env->ExceptionCheck()) {
              brightness = (float)r;
              if (!(brightness >= 0.0f) || brightness > 1.0f) brightness = 1.0f;
            } else {
              env->ExceptionClear();
              brightness = 1.0f;
            }
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(cB);
        } else {
          env->ExceptionClear();
        }
      }
      // Orientacion (la silueta del Chams gira el cuerpo del jugador con
      // renderYawOffset, la misma fuente que usa el Nametags del cliente).
      float entYaw = 0.0f, entBodyYaw = 0.0f;
      {
        jclass cY = env->GetObjectClass(e);
        if (cY) {
          jfieldID fYaw = MemberField(env, cY, "rotationYaw", "F");
          if (!fYaw) { env->ExceptionClear(); fYaw = MemberField(env, cY, "field_70177_z", "F"); }
          if (fYaw) {
            entYaw = env->GetFloatField(e, fYaw);
            if (env->ExceptionCheck()) { env->ExceptionClear(); entYaw = 0.0f; }
          } else {
            env->ExceptionClear();
          }
          jfieldID fBody = MemberField(env, cY, "renderYawOffset", "F");
          if (!fBody) { env->ExceptionClear(); fBody = MemberField(env, cY, "field_70761_aq", "F"); }
          if (!fBody) { env->ExceptionClear(); fBody = MemberField(env, cY, "rotationYawHead", "F"); }
          if (fBody) {
            entBodyYaw = env->GetFloatField(e, fBody);
            if (env->ExceptionCheck()) { env->ExceptionClear(); entBodyYaw = entYaw; }
          } else {
            env->ExceptionClear();
            entBodyYaw = entYaw;
          }
          env->DeleteLocalRef(cY);
        } else {
          env->ExceptionClear();
        }
      }
      // Linea de vision real (raycast del juego). Solo cuando el llamante la
      // pide: es la lectura mas cara de esta funcion.
      const bool entVisible = withVisibility ? CanSeeEntity(env, self, e) : false;
      double bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ;
      if (!ReadBoundingBox(env, e, bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ)) {
        bMinX = ix - 0.3; bMinY = iy; bMinZ = iz - 0.3;
        bMaxX = ix + 0.3; bMaxY = iy + 1.0; bMaxZ = iz + 0.3;
      } else {
        // La caja viene de la posicion del TICK: se desplaza con el MISMO delta de
        // la interpolacion para que quede donde el juego dibuja el modelo.
        bMinX += (ix - ex); bMaxX += (ix - ex);
        bMinY += (iy - ey); bMaxY += (iy - ey);
        bMinZ += (iz - ez); bMaxZ += (iz - ez);
      }
      EspEntityInfo& o = out[count++];
      o.x = ix; o.y = iy; o.z = iz; o.dist = dist;
      o.minX = (float)bMinX; o.minY = (float)bMinY; o.minZ = (float)bMinZ;
      o.maxX = (float)bMaxX; o.maxY = (float)bMaxY; o.maxZ = (float)bMaxZ;
      o.kind = kind; o.invisible = invisible;
      o.itemCount = itemCount; o.itemId = itemId;
      o.fuse = fuse;
      o.brightness = brightness;
      o.yaw = entYaw;
      o.bodyYaw = entBodyYaw;
      o.visible = entVisible;
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (self) env->DeleteLocalRef(self);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return count > 0;
}

// Nivel de encantamiento en un ItemStack via EnchantmentHelper (fail-open 0).
// 1.8: Protection=0, Sharpness=16. MCP getEnchantmentLevel / SRG func_77506_a.
static int EnchantLevelOnStack(JNIEnv* env, jobject stack, int enchId) {
  if (!env || !stack) return 0;
  jclass hCls = env->FindClass("net/minecraft/enchantment/EnchantmentHelper");
  if (!hCls || env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
  jmethodID m = env->GetStaticMethodID(hCls, "getEnchantmentLevel",
                                       "(ILnet/minecraft/item/ItemStack;)I");
  if (!m || env->ExceptionCheck()) {
    env->ExceptionClear();
    m = env->GetStaticMethodID(hCls, "func_77506_a", "(ILnet/minecraft/item/ItemStack;)I");
  }
  int lvl = 0;
  if (m && !env->ExceptionCheck()) {
    lvl = env->CallStaticIntMethod(hCls, m, (jint)enchId, stack);
    if (env->ExceptionCheck()) { env->ExceptionClear(); lvl = 0; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(hCls);
  if (lvl < 0) lvl = 0;
  if (lvl > 10) lvl = 10;
  return lvl;
}

// Unlocalized corto en minusculas sin prefijo ("item.diamondSword" -> "diamondsword").
static void StackUnlocShort(JNIEnv* env, jobject stack, jobject item, char* out, int cap) {
  if (!out || cap <= 1) return;
  out[0] = '\0';
  if (!env || !stack) return;
  jclass sCls = env->GetObjectClass(stack);
  jclass iCls = item ? env->GetObjectClass(item) : nullptr;
  jstring js = nullptr;
  if (sCls) {
    jmethodID m = MemberMethod(env, sCls, "getUnlocalizedName", "()Ljava/lang/String;");
    if (!m) { env->ExceptionClear(); m = MemberMethod(env, sCls, "func_77973_b", "()Ljava/lang/String;"); }
    // El unlocalized vive en el Item, no en el stack: se prueba en el item.
    if (iCls && !js) {
      jmethodID mi = MemberMethod(env, iCls, "getUnlocalizedName", "()Ljava/lang/String;");
      if (!mi) { env->ExceptionClear(); mi = MemberMethod(env, iCls, "func_77658_a", "()Ljava/lang/String;"); }
      if (mi) {
        // Algunos items piden el stack como arg (getUnlocalizedName(ItemStack)).
        // Se prueba primero sin args; si falla se ignora (fail-open).
        js = (jstring)env->CallObjectMethod(item, mi);
        if (env->ExceptionCheck()) { env->ExceptionClear(); js = nullptr; }
      } else {
        env->ExceptionClear();
      }
    }
    env->DeleteLocalRef(sCls);
  }
  if (iCls) env->DeleteLocalRef(iCls);
  if (!js) return;
  const char* utf = env->GetStringUTFChars(js, nullptr);
  if (utf) {
    const char* p = utf;
    if (strncmp(p, "item.", 5) == 0) p += 5;
    else if (strncmp(p, "tile.", 5) == 0) p += 5;
    int w = 0;
    for (int r = 0; p[r] != '\0' && w < cap - 1; ++r) {
      char c = p[r];
      if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_') out[w++] = c;
      else if (c == '.' || c == ' ' || c == '-') out[w++] = '_';
    }
    out[w] = '\0';
    env->ReleaseStringUTFChars(js, utf);
  }
  env->DeleteLocalRef(js);
}

// Inventario de armadura (NameTags): out[0]=casco ... out[3]=botas; -1 si no hay
// pieza. En InventoryPlayer el array `armorInventory` va al reves (0=botas).
static void ReadPlayerArmor(JNIEnv* env, jobject player, float out[4]) {
  for (int i = 0; i < 4; ++i) out[i] = -1.0f;
  jclass pCls = env->GetObjectClass(player);
  if (!pCls) { env->ExceptionClear(); return; }
  jfieldID fInv = MemberField(env, pCls, "inventory",
                                  "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (!fInv) {
    env->ExceptionClear();
    fInv = MemberField(env, pCls, "field_71071_by",
                           "Lnet/minecraft/entity/player/InventoryPlayer;");
  }
  if (!fInv) { env->ExceptionClear(); env->DeleteLocalRef(pCls); return; }
  jobject inv = env->GetObjectField(player, fInv);
  if (env->ExceptionCheck() || !inv) {
    env->ExceptionClear();
    env->DeleteLocalRef(pCls);
    return;
  }
  jclass iCls = env->GetObjectClass(inv);
  jfieldID fArm = iCls ? MemberField(env, iCls, "armorInventory",
                                         "[Lnet/minecraft/item/ItemStack;") : nullptr;
  if (!fArm) {
    env->ExceptionClear();
    fArm = iCls ? MemberField(env, iCls, "field_70460_b",
                                  "[Lnet/minecraft/item/ItemStack;") : nullptr;
  }
  if (iCls) env->DeleteLocalRef(iCls);
  if (!fArm) { env->ExceptionClear(); env->DeleteLocalRef(inv); env->DeleteLocalRef(pCls); return; }
  jobjectArray arr = (jobjectArray)env->GetObjectField(inv, fArm);
  if (env->ExceptionCheck() || !arr) {
    env->ExceptionClear();
    env->DeleteLocalRef(inv);
    env->DeleteLocalRef(pCls);
    return;
  }
  const jsize n = env->GetArrayLength(arr);
  for (int i = 0; i < n && i < 4; ++i) {
    jobject st = env->GetObjectArrayElement(arr, i);
    if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if (!st) continue;
    jclass sCls = env->GetObjectClass(st);
    if (!sCls) { env->ExceptionClear(); env->DeleteLocalRef(st); continue; }
    jmethodID mDmg = MemberMethod(env, sCls, "getItemDamage", "()I");
    if (!mDmg) { env->ExceptionClear(); mDmg = MemberMethod(env, sCls, "func_77952_i", "()I"); }
    jmethodID mMax = MemberMethod(env, sCls, "getMaxDamage", "()I");
    if (!mMax) { env->ExceptionClear(); mMax = MemberMethod(env, sCls, "func_77958_k", "()I"); }
    int dmg = 0, maxD = 0;
    if (mDmg) {
      dmg = env->CallIntMethod(st, mDmg);
      if (env->ExceptionCheck()) { env->ExceptionClear(); dmg = 0; }
    } else {
      env->ExceptionClear();
    }
    if (mMax) {
      maxD = env->CallIntMethod(st, mMax);
      if (env->ExceptionCheck()) { env->ExceptionClear(); maxD = 0; }
    } else {
      env->ExceptionClear();
    }
    float ratio = 1.0f;
    if (maxD > 0) {
      ratio = 1.0f - (float)dmg / (float)maxD;
      if (ratio < 0.0f) ratio = 0.0f;
      if (ratio > 1.0f) ratio = 1.0f;
    }
    out[3 - i] = ratio;   // 0=botas del array -> slot 3 (botas)
    env->DeleteLocalRef(sCls);
    env->DeleteLocalRef(st);
  }
  env->DeleteLocalRef(arr);
  env->DeleteLocalRef(inv);
  env->DeleteLocalRef(pCls);
}

// Tinte de cuero de un ItemStack (ItemArmor.hasColor/getColor). RGB o -1 si no
// esta teñido. Fail-open: sin mappings o sin tinte devuelve -1.
static int LeatherColorOnStack(JNIEnv* env, jobject stack, jobject item) {
  if (!env || !stack || !item) return -1;
  jclass iCls = env->GetObjectClass(item);
  if (!iCls) { env->ExceptionClear(); return -1; }
  jmethodID mHas = MemberMethod(env, iCls, "hasColor", "(Lnet/minecraft/item/ItemStack;)Z");
  if (!mHas) { env->ExceptionClear(); mHas = MemberMethod(env, iCls, "func_82816_b", "(Lnet/minecraft/item/ItemStack;)Z"); }
  bool dyed = false;
  if (mHas) {
    dyed = (env->CallBooleanMethod(item, mHas, stack) == JNI_TRUE);
    if (env->ExceptionCheck()) { env->ExceptionClear(); dyed = false; }
  } else {
    env->ExceptionClear();
  }
  int rgb = -1;
  if (dyed) {
    jmethodID mGet = MemberMethod(env, iCls, "getColor", "(Lnet/minecraft/item/ItemStack;)I");
    if (!mGet) { env->ExceptionClear(); mGet = MemberMethod(env, iCls, "func_82814_b", "(Lnet/minecraft/item/ItemStack;)I"); }
    if (mGet) {
      rgb = env->CallIntMethod(item, mGet, stack);
      if (env->ExceptionCheck()) { env->ExceptionClear(); rgb = -1; }
    } else {
      env->ExceptionClear();
    }
  }
  env->DeleteLocalRef(iCls);
  return rgb;
}

// Tamano del stack (MCP stackSize / SRG field_77994_a): x64 bloques, x6
// manzanas... 1 si no resuelve (fail-open: sin contador).
static int StackCount(JNIEnv* env, jobject stack) {
  if (!env || !stack) return 1;
  jclass sCls = env->GetObjectClass(stack);
  jfieldID f = sCls ? MemberField(env, sCls, "stackSize", "I") : nullptr;
  if (!f) { env->ExceptionClear(); f = sCls ? MemberField(env, sCls, "field_77994_a", "I") : nullptr; }
  int n = 1;
  if (f) {
    n = env->GetIntField(stack, f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); n = 1; }
  } else {
    env->ExceptionClear();
  }
  if (sCls) env->DeleteLocalRef(sCls);
  if (n < 1) n = 1;
  if (n > 64) n = 64;
  return n;
}

// Armadura extendida para Nametags Cloud Client: kinds (unlocalized corto), 
// Protection 0..4, tinte de cuero (RGB o -1) y cantidad del stack por pieza.
// Orden salida 0=casco..3=botas. Fail-open: vacio/0/-1/1.
static void ReadArmorExtra(JNIEnv* env, jobject player, char kinds[4][24], int prot[4], int dye[4], int cnt[4]) {
  for (int i = 0; i < 4; ++i) { kinds[i][0] = '\0'; prot[i] = 0; dye[i] = -1; cnt[i] = 1; }
  if (!env || !player) return;
  jclass pCls = env->GetObjectClass(player);
  if (!pCls) { env->ExceptionClear(); return; }
  jfieldID fInv = MemberField(env, pCls, "inventory",
                                  "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (!fInv) {
    env->ExceptionClear();
    fInv = MemberField(env, pCls, "field_71071_by",
                           "Lnet/minecraft/entity/player/InventoryPlayer;");
  }
  if (!fInv) { env->ExceptionClear(); env->DeleteLocalRef(pCls); return; }
  jobject inv = env->GetObjectField(player, fInv);
  if (env->ExceptionCheck() || !inv) {
    env->ExceptionClear();
    env->DeleteLocalRef(pCls);
    return;
  }
  jclass iCls = env->GetObjectClass(inv);
  jfieldID fArm = iCls ? MemberField(env, iCls, "armorInventory",
                                         "[Lnet/minecraft/item/ItemStack;") : nullptr;
  if (!fArm) {
    env->ExceptionClear();
    fArm = iCls ? MemberField(env, iCls, "field_70460_b",
                                  "[Lnet/minecraft/item/ItemStack;") : nullptr;
  }
  if (iCls) env->DeleteLocalRef(iCls);
  if (!fArm) { env->ExceptionClear(); env->DeleteLocalRef(inv); env->DeleteLocalRef(pCls); return; }
  jobjectArray arr = (jobjectArray)env->GetObjectField(inv, fArm);
  if (env->ExceptionCheck() || !arr) {
    env->ExceptionClear();
    env->DeleteLocalRef(inv);
    env->DeleteLocalRef(pCls);
    return;
  }
  const jsize n = env->GetArrayLength(arr);
  for (int i = 0; i < n && i < 4; ++i) {
    jobject st = env->GetObjectArrayElement(arr, i);
    if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if (!st) continue;
    const int slot = 3 - i;  // 0=casco salida
    jobject item = StackItem(env, st);
    StackUnlocShort(env, st, item, kinds[slot], 24);
    int lvl = EnchantLevelOnStack(env, st, 0);  // Protection
    if (lvl < 0) lvl = 0;
    if (lvl > 4) lvl = 4;
    prot[slot] = lvl;
    dye[slot] = LeatherColorOnStack(env, st, item);
    cnt[slot] = StackCount(env, st);
    if (item) env->DeleteLocalRef(item);
    env->DeleteLocalRef(st);
  }
  env->DeleteLocalRef(arr);
  env->DeleteLocalRef(inv);
  env->DeleteLocalRef(pCls);
}

// Nombre de la entidad sin codigos de color/formato (getDisplayName puede traer
// prefijos de scoreboard). Se limita a cap-1 caracteres.
static void ReadEntityName(JNIEnv* env, jobject entity, jclass cls, char* out, int cap) {
  if (!out || cap <= 1) return;
  out[0] = '\0';
  jmethodID mName = cls ? MemberMethod(env, cls, "getName", "()Ljava/lang/String;") : nullptr;
  if (!mName) { env->ExceptionClear(); mName = cls ? MemberMethod(env, cls, "func_70005_c_", "()Ljava/lang/String;") : nullptr; }
  if (!mName) {
    env->ExceptionClear();
    mName = cls ? MemberMethod(env, cls, "getDisplayName", "()Ljava/lang/String;") : nullptr;
  }
  if (!mName) { env->ExceptionClear(); return; }
  jstring js = (jstring)env->CallObjectMethod(entity, mName);
  if (env->ExceptionCheck() || !js) { env->ExceptionClear(); return; }
  const char* utf = env->GetStringUTFChars(js, nullptr);
  if (utf) {
    int w = 0;
    for (int r = 0; utf[r] != '\0' && w < cap - 1; ++r) {
      if ((unsigned char)utf[r] == 0xC2 && (unsigned char)utf[r + 1] == 0xA7) {   // "\u00A7"
        r += 2;   // salta el codigo de formato y su caracter
        continue;
      }
      out[w++] = utf[r];
    }
    out[w] = '\0';
    env->ReleaseStringUTFChars(js, utf);
  }
  env->DeleteLocalRef(js);
}

// EntityItem -> stackSize + id del item (Item.getIdFromItem). Solo lo pide el
// Item ESP cuando "Show count" esta activo; fail-open deja 0/0.
static void ReadEntityItemMeta(JNIEnv* env, jobject e, int& count, int& itemId) {
  count = 0;
  itemId = 0;
  if (!env || !e) return;
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return; }
  jmethodID mStack = MemberMethod(env, c, "getEntityItem", "()Lnet/minecraft/item/ItemStack;");
  if (!mStack) {
    env->ExceptionClear();
    mStack = MemberMethod(env, c, "func_92059_d", "()Lnet/minecraft/item/ItemStack;");
  }
  env->DeleteLocalRef(c);
  if (!mStack) { env->ExceptionClear(); return; }
  jobject stack = env->CallObjectMethod(e, mStack);
  if (env->ExceptionCheck() || !stack) { env->ExceptionClear(); return; }
  jclass sCls = env->GetObjectClass(stack);
  if (sCls) {
    jfieldID fCnt = MemberField(env, sCls, "stackSize", "I");
    if (!fCnt) { env->ExceptionClear(); fCnt = MemberField(env, sCls, "field_77994_a", "I"); }
    if (fCnt) {
      count = env->GetIntField(stack, fCnt);
      if (env->ExceptionCheck()) { env->ExceptionClear(); count = 0; }
    } else {
      env->ExceptionClear();
    }
    jmethodID mItem = MemberMethod(env, sCls, "getItem", "()Lnet/minecraft/item/Item;");
    if (!mItem) { env->ExceptionClear(); mItem = MemberMethod(env, sCls, "func_77973_b", "()Lnet/minecraft/item/Item;"); }
    if (mItem) {
      jobject item = env->CallObjectMethod(stack, mItem);
      if (env->ExceptionCheck()) { env->ExceptionClear(); }
      else if (item) {
        jclass iCls = env->GetObjectClass(item);
        jmethodID mId = iCls ? StaticMethod(env, iCls, "getIdFromItem",
                                           "(Lnet/minecraft/item/Item;)I") : nullptr;
        if (!mId) {
          env->ExceptionClear();
          mId = iCls ? StaticMethod(env, iCls, "func_150891_b",
                                    "(Lnet/minecraft/item/Item;)I") : nullptr;
        }
        if (mId) {
          itemId = env->CallStaticIntMethod(iCls, mId, item);
          if (env->ExceptionCheck()) { env->ExceptionClear(); itemId = 0; }
        } else {
          env->ExceptionClear();
        }
        if (iCls) env->DeleteLocalRef(iCls);
        env->DeleteLocalRef(item);
      }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(sCls);
  }
  env->DeleteLocalRef(stack);
}

// Nombre "de display" formateado (getDisplayName -> getFormattedText) sin
// codigos de color. Lo usa Name Tags con use_display_name (prefijos de equipo).
static void ReadEntityDisplayName(JNIEnv* env, jobject entity, jclass cls,
                                  char* out, int cap) {
  if (!out || cap <= 1 || !env || !entity || !cls) return;
  out[0] = '\0';
  jmethodID mDisplay = MemberMethod(env, cls, "getDisplayName",
                                    "()Lnet/minecraft/util/IChatComponent;");
  if (!mDisplay) {
    env->ExceptionClear();
    mDisplay = MemberMethod(env, cls, "func_145748_c_",
                            "()Lnet/minecraft/util/IChatComponent;");
  }
  if (!mDisplay) { env->ExceptionClear(); return; }
  jobject comp = env->CallObjectMethod(entity, mDisplay);
  if (env->ExceptionCheck() || !comp) { env->ExceptionClear(); return; }
  jclass cCls = env->GetObjectClass(comp);
  jmethodID mFmt = cCls ? MemberMethod(env, cCls, "getFormattedText", "()Ljava/lang/String;") : nullptr;
  if (!mFmt) {
    env->ExceptionClear();
    mFmt = cCls ? MemberMethod(env, cCls, "func_150260_c", "()Ljava/lang/String;") : nullptr;
  }
  if (cCls) env->DeleteLocalRef(cCls);
  if (!mFmt) { env->ExceptionClear(); env->DeleteLocalRef(comp); return; }
  jstring js = (jstring)env->CallObjectMethod(comp, mFmt);
  env->DeleteLocalRef(comp);
  if (env->ExceptionCheck() || !js) { env->ExceptionClear(); return; }
  const char* utf = env->GetStringUTFChars(js, nullptr);
  if (utf) {
    int w = 0;
    for (int r = 0; utf[r] != '\0' && w < cap - 1; ++r) {
      if ((unsigned char)utf[r] == 0xC2 && (unsigned char)utf[r + 1] == 0xA7) {
        r += 2;   // "\u00A7" + codigo de formato
        continue;
      }
      out[w++] = utf[r];
    }
    out[w] = '\0';
    env->ReleaseStringUTFChars(js, utf);
  }
  env->DeleteLocalRef(js);
}

bool GetEspPlayers(EspPlayerInfo* out, int maxOut, float maxRange, bool includeInvisible,
                   bool withArmor, bool includeSelf) {
  if (!out || maxOut <= 0) return false;
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 512);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject self = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
  // Snapshot de la tab-list (cacheada 2 s) para el flag `bot` (Vape Hide Bots).
  // Fail-open: sin datos de tab nadie es bot.
  RefreshTabUuids(env);
  const int size = env->CallIntMethod(list, g_listSize);
  int count = 0;
  if (env->ExceptionCheck() || size <= 0) {
    env->ExceptionClear();
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    if (self) env->DeleteLocalRef(self);
    return false;
  }
  for (int i = 0; i < size && count < maxOut; ++i) {
    jobject e = env->CallObjectMethod(list, g_listGet, i);
    if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if (!includeSelf && self && env->IsSameObject(e, self)) { env->DeleteLocalRef(e); continue; }
    double ex, ey, ez;
    if (!EntPos(env, e, ex, ey, ez)) { env->DeleteLocalRef(e); continue; }
    // Interpolacion del frame (ver EntLastPos): sin esto la caja/etiqueta va un
    // tick por detras del modelo y se ve a saltos.
    double ix = ex, iy = ey, iz = ez;
    {
      float ptEsp = 1.0f;
      GetRenderPartialTicks(ptEsp);
      double lx = 0.0, ly = 0.0, lz = 0.0;
      if (ptEsp < 0.999f && EntLastPos(env, e, lx, ly, lz)) {
        ix = lx + (ex - lx) * (double)ptEsp;
        iy = ly + (ey - ly) * (double)ptEsp;
        iz = lz + (ez - lz) * (double)ptEsp;
      }
    }
    const double dx = ix - px, dy = iy - py, dz = iz - pz;
    const double dist = sqrt(dx * dx + dy * dy + dz * dz);
    if (dist > (double)maxRange) { env->DeleteLocalRef(e); continue; }
    jclass c = env->GetObjectClass(e);
    if (!c) { env->ExceptionClear(); env->DeleteLocalRef(e); continue; }
    bool invisible = false;
    jmethodID mInv = MemberMethod(env, c, "isInvisible", "()Z");
    if (!mInv) { env->ExceptionClear(); mInv = MemberMethod(env, c, "func_82150_aj", "()Z"); }
    if (mInv) {
      if (env->CallBooleanMethod(e, mInv) == JNI_TRUE) invisible = true;
      if (env->ExceptionCheck()) { env->ExceptionClear(); invisible = false; }
    } else {
      env->ExceptionClear();
    }
    env->ExceptionClear();
    if (invisible && !includeInvisible) {
      env->DeleteLocalRef(c);
      env->DeleteLocalRef(e);
      continue;
    }
    float hp = 20.0f, maxHp = 20.0f, absorb = 0.0f;
    jmethodID mHp = MemberMethod(env, c, "getHealth", "()F");
    if (!mHp) { env->ExceptionClear(); mHp = MemberMethod(env, c, "func_110143_aJ", "()F"); }
    if (mHp) {
      hp = env->CallFloatMethod(e, mHp);
      if (env->ExceptionCheck()) { env->ExceptionClear(); hp = 20.0f; }
    } else {
      env->ExceptionClear();
    }
    jmethodID mMax = MemberMethod(env, c, "getMaxHealth", "()F");
    if (!mMax) { env->ExceptionClear(); mMax = MemberMethod(env, c, "func_110138_aP", "()F"); }
    if (mMax) {
      maxHp = env->CallFloatMethod(e, mMax);
      if (env->ExceptionCheck()) { env->ExceptionClear(); maxHp = 20.0f; }
    } else {
      env->ExceptionClear();
    }
    jmethodID mAbs = MemberMethod(env, c, "getAbsorptionAmount", "()F");
    if (!mAbs) { env->ExceptionClear(); mAbs = MemberMethod(env, c, "func_110139_bj", "()F"); }
    if (mAbs) {
      absorb = env->CallFloatMethod(e, mAbs);
      if (env->ExceptionCheck()) { env->ExceptionClear(); absorb = 0.0f; }
    } else {
      env->ExceptionClear();
    }
    jfieldID fHurt = MemberField(env, c, "hurtTime", "I");
    if (!fHurt) { env->ExceptionClear(); fHurt = MemberField(env, c, "field_70737_aN", "I"); }
    int hurtTime = 0;
    if (fHurt) {
      hurtTime = env->GetIntField(e, fHurt);
      if (env->ExceptionCheck()) { env->ExceptionClear(); hurtTime = 0; }
    } else {
      env->ExceptionClear();
    }
    jfieldID fDeath = MemberField(env, c, "deathTime", "I");
    if (!fDeath) { env->ExceptionClear(); fDeath = MemberField(env, c, "field_70725_aQ", "I"); }
    bool dead = false;
    if (fDeath) {
      if (env->GetIntField(e, fDeath) > 0) dead = true;
      if (env->ExceptionCheck()) { env->ExceptionClear(); dead = false; }
    } else {
      env->ExceptionClear();
    }
    double bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ;
    if (!ReadBoundingBox(env, e, bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ)) {
      bMinX = ex - 0.3; bMinY = ey; bMinZ = ez - 0.3;
      bMaxX = ex + 0.3; bMaxY = ey + 1.8; bMaxZ = ez + 0.3;
    }
    // La caja viene de la posicion del tick; se desplaza con el MISMO delta de la
    // interpolacion para que quede exactamente donde el juego dibuja el modelo.
    bMinX += (ix - ex); bMaxX += (ix - ex);
    bMinY += (iy - ey); bMaxY += (iy - ey);
    bMinZ += (iz - ez); bMaxZ += (iz - ez);
    const bool visible = CanSeeEntity(env, self, e);
    // Amigo = mismo equipo de scoreboard (best-effort; sin equipo = enemigo).
    // Lo usan Player ESP (hide_friendlies / color_friendlies) y Chams.
    const bool friendly = SameTeam(env, world, self, e) || IsFriendFlagged(env, e);
    // Bot de anticheat (Watchdog & co): jugador fuera de la tab-list. Solo por
    // tab (sin el chequeo de invisibilidad de RemoveBots): los invisibles
    // legitimos no son bots y Vape los renderiza igual.
    // Bot de anticheat: marca de Anti Bot o jugador fuera de la tab-list.
    bool bot = IsBotEntity(env, e);
    float armorDur[4] = { -1.0f, -1.0f, -1.0f, -1.0f };
    char armorKind[4][24] = { {0}, {0}, {0}, {0} };
    int armorProt[4] = { 0, 0, 0, 0 };
    int armorDye[4] = { -1, -1, -1, -1 };
    int armorCnt[4] = { 1, 1, 1, 1 };
    char heldKind[24] = { 0 };
    int heldSharp = 0;
    int heldMeta = -1;
    bool heldBlock = false;
    int heldDye = -1;
    int heldCnt = 1;
    bool hasStrength = false;
    bool hasSpeed = false;
    bool hasRegen = false;
    char heldName[32] = { 0 };
    if (withArmor) {
      ReadPlayerArmor(env, e, armorDur);
      ReadArmorExtra(env, e, armorKind, armorProt, armorDye, armorCnt);
      jmethodID mPot = MemberMethod(env, c, "isPotionActive", "(I)Z");
      if (!mPot) { env->ExceptionClear(); mPot = MemberMethod(env, c, "func_82165_m", "(I)Z"); }
      if (mPot) {
        hasStrength = (env->CallBooleanMethod(e, mPot, (jint)5) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); hasStrength = false; }
        hasSpeed = (env->CallBooleanMethod(e, mPot, (jint)1) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); hasSpeed = false; }
        hasRegen = (env->CallBooleanMethod(e, mPot, (jint)10) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); hasRegen = false; }
      } else {
        env->ExceptionClear();
      }
      jobject stack = EquippedStack(env, e);
      if (stack) {
        jobject item = StackItem(env, stack);
        if (item) {
          jclass iCls = env->GetObjectClass(item);
          jmethodID mName = MemberMethod(env, iCls, "getItemStackDisplayName", "(Lnet/minecraft/item/ItemStack;)Ljava/lang/String;");
          if (!mName) { env->ExceptionClear(); mName = MemberMethod(env, iCls, "func_77653_i", "(Lnet/minecraft/item/ItemStack;)Ljava/lang/String;"); }
          if (!mName) { env->ExceptionClear(); mName = MemberMethod(env, iCls, "getUnlocalizedName", "()Ljava/lang/String;"); }
          if (mName) {
            jstring jsName = (jstring)env->CallObjectMethod(item, mName, stack);
            if (env->ExceptionCheck()) { env->ExceptionClear(); jsName = nullptr; }
            if (jsName) {
              const char* utf = env->GetStringUTFChars(jsName, nullptr);
              if (utf) {
                const char* display = utf;
                if (strncmp(display, "item.", 5) == 0) display += 5;
                else if (strncmp(display, "tile.", 5) == 0) display += 5;
                strncpy(heldName, display, sizeof(heldName) - 1);
                heldName[sizeof(heldName) - 1] = '\0';
                env->ReleaseStringUTFChars(jsName, utf);
              }
              env->DeleteLocalRef(jsName);
            }
          }
          // Kind corto + Filo + meta/bloque/tinte para Nametags (fail-open).
          StackUnlocShort(env, stack, item, heldKind, (int)sizeof(heldKind));
          heldSharp = EnchantLevelOnStack(env, stack, 16);  // Sharpness
          if (heldSharp < 0) heldSharp = 0;
          if (heldSharp > 5) heldSharp = 5;
          heldBlock = IsInstance(env, item, "net/minecraft/item/ItemBlock");
          env->ExceptionClear();
          {
            jclass sCls = env->GetObjectClass(stack);
            jmethodID mDmg = sCls ? MemberMethod(env, sCls, "getItemDamage", "()I") : nullptr;
            if (!mDmg) { env->ExceptionClear(); mDmg = sCls ? MemberMethod(env, sCls, "func_77952_i", "()I") : nullptr; }
            if (mDmg) {
              heldMeta = env->CallIntMethod(stack, mDmg);
              if (env->ExceptionCheck() || heldMeta < 0 || heldMeta > 15) { env->ExceptionClear(); heldMeta = -1; }
            } else {
              env->ExceptionClear();
            }
            if (sCls) env->DeleteLocalRef(sCls);
          }
          heldDye = LeatherColorOnStack(env, stack, item);
          heldCnt = StackCount(env, stack);
          env->DeleteLocalRef(iCls);
          env->DeleteLocalRef(item);
        }
        env->DeleteLocalRef(stack);
      }
    }
    char entName[32];
    ReadEntityName(env, e, c, entName, (int)sizeof(entName));
    char entDisplay[64];
    ReadEntityDisplayName(env, e, c, entDisplay, (int)sizeof(entDisplay));
    // Direccion del cuerpo y de la cabeza: la silueta del Chams y cualquier
    // feature con orientacion (flechas, cajas giradas) la necesitan.
    float entYaw = 0.0f, entBodyYaw = 0.0f;
    {
      jfieldID fRotYaw = MemberField(env, c, "rotationYaw", "F");
      if (!fRotYaw) { env->ExceptionClear(); fRotYaw = MemberField(env, c, "field_70177_z", "F"); }
      if (fRotYaw) {
        entYaw = env->GetFloatField(e, fRotYaw);
        if (env->ExceptionCheck()) { env->ExceptionClear(); entYaw = 0.0f; }
      } else {
        env->ExceptionClear();
      }
      jfieldID fBodyYaw = MemberField(env, c, "renderYawOffset", "F");
      if (!fBodyYaw) { env->ExceptionClear(); fBodyYaw = MemberField(env, c, "field_70761_aq", "F"); }
      if (!fBodyYaw) { env->ExceptionClear(); fBodyYaw = MemberField(env, c, "rotationYawHead", "F"); }
      if (fBodyYaw) {
        entBodyYaw = env->GetFloatField(e, fBodyYaw);
        if (env->ExceptionCheck()) { env->ExceptionClear(); entBodyYaw = entYaw; }
      } else {
        env->ExceptionClear();
        entBodyYaw = entYaw;
      }
    }
    EspPlayerInfo& o = out[count++];
    o.x = ix; o.y = iy; o.z = iz;
    o.dist = dist;
    o.minX = (float)bMinX; o.minY = (float)bMinY; o.minZ = (float)bMinZ;
    o.maxX = (float)bMaxX; o.maxY = (float)bMaxY; o.maxZ = (float)bMaxZ;
    o.hp = hp; o.maxHp = (maxHp > 0.1f) ? maxHp : 20.0f; o.absorb = absorb;
    o.hurtTime = hurtTime;
    o.yaw = entYaw;
    o.bodyYaw = entBodyYaw;
    o.skinTex = PlayerSkinTexture(env, e);   // textura de skin (0 si no resuelve)
    o.invisible = invisible;
    o.visible = visible;
    o.dead = dead;
    o.bot = bot;
    o.friendly = friendly;
    o.hasStrength = hasStrength;
    o.hasSpeed = hasSpeed;
    o.hasRegen = hasRegen;
    strncpy(o.heldItem, heldName, sizeof(o.heldItem) - 1);
    o.heldItem[sizeof(o.heldItem) - 1] = '\0';
    for (int k = 0; k < 4; ++k) o.armorDur[k] = armorDur[k];
    for (int k = 0; k < 4; ++k) {
      strncpy(o.armorKind[k], armorKind[k], sizeof(o.armorKind[k]) - 1);
      o.armorKind[k][sizeof(o.armorKind[k]) - 1] = '\0';
      o.armorProt[k] = armorProt[k];
      o.armorColor[k] = armorDye[k];
      o.armorCount[k] = armorCnt[k];
    }
    strncpy(o.heldKind, heldKind, sizeof(o.heldKind) - 1);
    o.heldKind[sizeof(o.heldKind) - 1] = '\0';
    o.heldSharp = heldSharp;
    o.heldMeta = heldMeta;
    o.heldIsBlock = heldBlock;
    o.heldColor = heldDye;
    o.heldCount = heldCnt;
    for (int k = 0; k < 32; ++k) { o.name[k] = entName[k]; if (entName[k] == '\0') break; }
    o.name[31] = '\0';
    for (int k = 0; k < 64; ++k) { o.displayName[k] = entDisplay[k]; if (entDisplay[k] == '\0') break; }
    o.displayName[63] = '\0';
    env->DeleteLocalRef(c);
    env->DeleteLocalRef(e);
  }
  if (self) env->DeleteLocalRef(self);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return count > 0;
}

// BlockPos -> x/y/z (MCP getX/getY/getZ con fallback SRG).
static bool ReadBlockPos(JNIEnv* env, jobject pos, int& x, int& y, int& z) {
  if (!pos) return false;
  jclass c = env->GetObjectClass(pos);
  if (!c) { env->ExceptionClear(); return false; }
  jmethodID mx = MemberMethod(env, c, "getX", "()I");
  if (!mx) { env->ExceptionClear(); mx = MemberMethod(env, c, "func_177958_n", "()I"); }
  jmethodID my = MemberMethod(env, c, "getY", "()I");
  if (!my) { env->ExceptionClear(); my = MemberMethod(env, c, "func_177956_o", "()I"); }
  jmethodID mz = MemberMethod(env, c, "getZ", "()I");
  if (!mz) { env->ExceptionClear(); mz = MemberMethod(env, c, "func_177952_p", "()I"); }
  const bool ok = (mx && my && mz);
  if (ok) {
    x = env->CallIntMethod(pos, mx);
    y = env->CallIntMethod(pos, my);
    z = env->CallIntMethod(pos, mz);
    if (env->ExceptionCheck()) { env->ExceptionClear(); env->DeleteLocalRef(c); return false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return ok;
}

// Texto de un cartel: `signText` es un IChatComponent[4]; se guarda sin formato.
static void ReadSignText(JNIEnv* env, jobject sign, char lines[4][24]) {
  for (int i = 0; i < 4; ++i) lines[i][0] = '\0';
  jclass c = env->GetObjectClass(sign);
  if (!c) { env->ExceptionClear(); return; }
  jfieldID f = MemberField(env, c, "signText", "[Lnet/minecraft/util/IChatComponent;");
  if (!f) {
    env->ExceptionClear();
    f = MemberField(env, c, "field_145915_a", "[Lnet/minecraft/util/IChatComponent;");
  }
  if (!f) { env->ExceptionClear(); env->DeleteLocalRef(c); return; }
  jobjectArray arr = (jobjectArray)env->GetObjectField(sign, f);
  if (env->ExceptionCheck() || !arr) {
    env->ExceptionClear();
    env->DeleteLocalRef(c);
    return;
  }
  const jsize n = env->GetArrayLength(arr);
  for (int i = 0; i < n && i < 4; ++i) {
    jobject comp = env->GetObjectArrayElement(arr, i);
    if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if (!comp) continue;
    jclass cc = env->GetObjectClass(comp);
    jmethodID m = cc ? MemberMethod(env, cc, "getUnformattedText", "()Ljava/lang/String;") : nullptr;
    if (!m) {
      env->ExceptionClear();
      m = cc ? MemberMethod(env, cc, "func_150260_c", "()Ljava/lang/String;") : nullptr;
    }
    if (m) {
      jstring js = (jstring)env->CallObjectMethod(comp, m);
      if (!env->ExceptionCheck() && js) {
        const char* utf = env->GetStringUTFChars(js, nullptr);
        if (utf) {
          int w = 0;
          for (int r = 0; utf[r] != '\0' && w < 23; ++r) {
            if ((unsigned char)utf[r] == 0xC2 && (unsigned char)utf[r + 1] == 0xA7) { r += 2; continue; }
            lines[i][w++] = utf[r];
          }
          lines[i][w] = '\0';
          env->ReleaseStringUTFChars(js, utf);
        }
        env->DeleteLocalRef(js);
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
    if (cc) env->DeleteLocalRef(cc);
    env->DeleteLocalRef(comp);
  }
  env->DeleteLocalRef(arr);
  env->DeleteLocalRef(c);
}

// Tile entities (ChestESP/SignESP): loadedTileEntityList -> pos -> caja de 1 bloque.
bool GetEspTileEntities(EspTileInfo* out, int maxOut, float maxRange) {
  if (!out || maxOut <= 0) return false;
  if (!g_resolved || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 512);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jclass wCls = env->GetObjectClass(world);
  jfieldID fList = wCls ? MemberField(env, wCls, "loadedTileEntityList", "Ljava/util/List;") : nullptr;
  if (!fList) {
    env->ExceptionClear();
    fList = wCls ? MemberField(env, wCls, "field_147482_g", "Ljava/util/List;") : nullptr;
  }
  if (wCls) env->DeleteLocalRef(wCls);
  if (!fList) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }
  jobject list = env->GetObjectField(world, fList);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jclass clsChest = CachedClass(env, "net/minecraft/tileentity/TileEntityChest");
  jclass clsHopper = CachedClass(env, "net/minecraft/tileentity/TileEntityHopper");
  jclass clsDisp = CachedClass(env, "net/minecraft/tileentity/TileEntityDispenser");
  jclass clsDrop = CachedClass(env, "net/minecraft/tileentity/TileEntityDropper");
  jclass clsSign = CachedClass(env, "net/minecraft/tileentity/TileEntitySign");
  // ChestESP de Slinky reconoce cofre normal, cofre trampa, cofre de ender y
  // beacon. En 1.8 el cofre trampa usa TileEntityChest (igual que el normal),
  // asi que se distingue leyendo el bloque de su posicion.
  jclass clsEnderChest = CachedClass(env, "net/minecraft/tileentity/TileEntityEnderChest");
  jclass clsBeacon = CachedClass(env, "net/minecraft/tileentity/TileEntityBeacon");
  jclass clsTrapped = CachedClass(env, "net/minecraft/block/BlockTrappedChest");
  jclass wClsBlock = env->GetObjectClass(world);
  jmethodID mGetBlock = wClsBlock ? MemberMethod(env, wClsBlock, "getBlock",
                                            "(III)Lnet/minecraft/block/Block;") : nullptr;
  if (!mGetBlock) {
    env->ExceptionClear();
    mGetBlock = wClsBlock ? MemberMethod(env, wClsBlock, "func_147439_a",
                                    "(III)Lnet/minecraft/block/Block;") : nullptr;
  }
  if (wClsBlock) env->DeleteLocalRef(wClsBlock);
  if (!mGetBlock) env->ExceptionClear();
  const int size = env->CallIntMethod(list, g_listSize);
  int count = 0;
  if (!env->ExceptionCheck() && size > 0) {
    for (int i = 0; i < size && count < maxOut; ++i) {
      jobject t = env->CallObjectMethod(list, g_listGet, i);
      if (!t || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      int kind = -1;
      if (clsChest && env->IsInstanceOf(t, clsChest)) kind = 1;
      else if (clsHopper && env->IsInstanceOf(t, clsHopper)) kind = 2;
      else if (clsDisp && env->IsInstanceOf(t, clsDisp)) kind = 3;
      else if (clsDrop && env->IsInstanceOf(t, clsDrop)) kind = 3;
      else if (clsSign && env->IsInstanceOf(t, clsSign)) kind = 4;
      else if (clsEnderChest && env->IsInstanceOf(t, clsEnderChest)) kind = 5;
      else if (clsBeacon && env->IsInstanceOf(t, clsBeacon)) kind = 7;
      if (kind < 0) { env->DeleteLocalRef(t); continue; }
      jclass tCls = env->GetObjectClass(t);
      jmethodID mPos = tCls ? MemberMethod(env, tCls, "getPos", "()Lnet/minecraft/util/BlockPos;") : nullptr;
      if (!mPos) {
        env->ExceptionClear();
        mPos = tCls ? MemberMethod(env, tCls, "func_174877_v", "()Lnet/minecraft/util/BlockPos;") : nullptr;
      }
      if (tCls) env->DeleteLocalRef(tCls);
      if (!mPos) { env->ExceptionClear(); env->DeleteLocalRef(t); continue; }
      jobject pos = env->CallObjectMethod(t, mPos);
      if (env->ExceptionCheck() || !pos) { env->ExceptionClear(); env->DeleteLocalRef(t); continue; }
      char signLines[4][24];
      for (int k = 0; k < 4; ++k) signLines[k][0] = '\0';
      if (kind == 4) ReadSignText(env, t, signLines);
      int bx = 0, by = 0, bz = 0;
      const bool okPos = ReadBlockPos(env, pos, bx, by, bz);
      env->DeleteLocalRef(pos);
      env->DeleteLocalRef(t);
      if (!okPos) continue;
      // Cofre trampa: mismo TileEntityChest que el cofre normal; el bloque de la
      // posicion decide el tipo (6) y por tanto su color.
      if (kind == 1 && clsTrapped && mGetBlock) {
        jobject blk = env->CallObjectMethod(world, mGetBlock, bx, by, bz);
        if (env->ExceptionCheck()) {
          env->ExceptionClear();
        } else if (blk) {
          if (env->IsInstanceOf(blk, clsTrapped)) kind = 6;
          if (env->ExceptionCheck()) env->ExceptionClear();
          env->DeleteLocalRef(blk);
        }
      }
      const double dx = (double)bx + 0.5 - px;
      const double dy = (double)by + 0.5 - py;
      const double dz = (double)bz + 0.5 - pz;
      const double dist = sqrt(dx * dx + dy * dy + dz * dz);
      if (dist > (double)maxRange) continue;
      EspTileInfo& o = out[count++];
      o.x = (double)bx; o.y = (double)by; o.z = (double)bz; o.dist = dist;
      o.minX = (float)bx;        o.minY = (float)by;        o.minZ = (float)bz;
      o.maxX = (float)bx + 1.0f; o.maxY = (float)by + 1.0f; o.maxZ = (float)bz + 1.0f;
      o.kind = kind;
      for (int k = 0; k < 4; ++k) {
        for (int w = 0; w < 24; ++w) { o.lines[k][w] = signLines[k][w]; if (signLines[k][w] == '\0') break; }
        o.lines[k][23] = '\0';
      }
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return count > 0;
}

// Camas: en 1.8 `BlockBed` es un bloque normal (sin tile entity), asi que hay que
// escanear el cubo alrededor del jugador. Se lee `world.getBlock(x,y,z)` (MCP) con
// fallback SRG `func_147439_a` y se comprueba `instanceof BlockBed`.
bool FindBedBlocks(float range, int maxOut, EspBlockInfo* out) {
  if (!out || maxOut <= 0 || range < 1.0f) return false;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(world);
    return false;
  }
  jclass wCls = env->GetObjectClass(world);
  jmethodID mGet = wCls ? MemberMethod(env, wCls, "getBlock",
                                           "(III)Lnet/minecraft/block/Block;") : nullptr;
  if (!mGet) {
    env->ExceptionClear();
    mGet = wCls ? MemberMethod(env, wCls, "func_147439_a",
                                   "(III)Lnet/minecraft/block/Block;") : nullptr;
  }
  if (wCls) env->DeleteLocalRef(wCls);
  jclass clsBed = CachedClass(env, "net/minecraft/block/BlockBed");
  if (!mGet || !clsBed) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  const int r = (int)range;
  const int cx = (int)floor(px), cy = (int)floor(py), cz = (int)floor(pz);
  int count = 0;
  for (int y = cy - 5; y <= cy + 5 && count < maxOut; ++y) {
    for (int z = cz - r; z <= cz + r && count < maxOut; ++z) {
      for (int x = cx - r; x <= cx + r && count < maxOut; ++x) {
        jobject blk = env->CallObjectMethod(world, mGet, x, y, z);
        if (env->ExceptionCheck()) { env->ExceptionClear(); continue; }
        if (!blk) continue;
        const bool isBed = env->IsInstanceOf(blk, clsBed) == JNI_TRUE;
        env->DeleteLocalRef(blk);
        if (!isBed) continue;
        const double dx = (double)x + 0.5 - px;
        const double dy = (double)y - py;
        const double dz = (double)z + 0.5 - pz;
        EspBlockInfo& o = out[count++];
        o.x = x; o.y = y; o.z = z;
        o.dist = sqrt(dx * dx + dy * dy + dz * dz);
      }
    }
  }
  env->DeleteLocalRef(world);
  return count > 0;
}

// Block ESP: minerales (BlockOre) y obsidiana en el cubo de rango, con ventana
// vertical yDown/yUp. Una sola comprobacion de clase por bloque (barato) y
// lectura del nombre solo para los pocos minerales encontrados.
int FindOreBlocks(float range, int maxOut, OreBlockInfo* out, int yDown, int yUp) {
  if (!out || maxOut <= 0 || range < 1.0f) return 0;
  if (!g_resolved || !g_minecraft) return 0;
  JNIEnv* env = Env();
  if (!env) return 0;
  LocalFrame frame(env, 512);
  if (!frame.ok) return 0;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return 0; }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(world);
    return 0;
  }
  jclass wCls = env->GetObjectClass(world);
  jmethodID mGet = wCls ? MemberMethod(env, wCls, "getBlock",
                                           "(III)Lnet/minecraft/block/Block;") : nullptr;
  if (!mGet) {
    env->ExceptionClear();
    mGet = wCls ? MemberMethod(env, wCls, "func_147439_a",
                                   "(III)Lnet/minecraft/block/Block;") : nullptr;
  }
  if (wCls) env->DeleteLocalRef(wCls);
  jclass clsOre = CachedClass(env, "net/minecraft/block/BlockOre");
  jclass clsObs = CachedClass(env, "net/minecraft/block/BlockObsidian");
  if (!mGet || (!clsOre && !clsObs)) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return 0;
  }
  int r = (int)range;
  if (r > 48) r = 48;
  const int cx = (int)floor(px), cy = (int)floor(py), cz = (int)floor(pz);
  int y0 = cy - yDown;
  if (y0 < 0) y0 = 0;
  int y1 = cy + yUp;
  if (y1 > 255) y1 = 255;
  int count = 0;
  for (int y = y0; y <= y1 && count < maxOut; ++y) {
    for (int z = cz - r; z <= cz + r && count < maxOut; ++z) {
      for (int x = cx - r; x <= cx + r && count < maxOut; ++x) {
        jobject blk = env->CallObjectMethod(world, mGet, x, y, z);
        if (env->ExceptionCheck() || !blk) {
          env->ExceptionClear();
          continue;
        }
        const bool ore = clsOre && env->IsInstanceOf(blk, clsOre) == JNI_TRUE;
        const bool obs = !ore && clsObs && env->IsInstanceOf(blk, clsObs) == JNI_TRUE;
        if (!ore && !obs) {
          env->DeleteLocalRef(blk);
          continue;
        }
        int kind = 9;
        if (ore) {
          jclass bCls = env->GetObjectClass(blk);
          jmethodID mName = bCls ? MemberMethod(env, bCls, "getUnlocalizedName",
                                                "()Ljava/lang/String;") : nullptr;
          if (!mName) {
            env->ExceptionClear();
            mName = bCls ? MemberMethod(env, bCls, "func_149732_f",
                                        "()Ljava/lang/String;") : nullptr;
          }
          std::string name;
          if (mName) {
            jstring js = (jstring)env->CallObjectMethod(blk, mName);
            if (js && !env->ExceptionCheck()) name = LowerStr(JStr(env, js));
            else env->ExceptionClear();
            if (js) env->DeleteLocalRef(js);
          } else {
            env->ExceptionClear();
          }
          if (bCls) env->DeleteLocalRef(bCls);
          if (name.find("diamond") != std::string::npos) kind = 1;
          else if (name.find("gold") != std::string::npos) kind = 2;
          else if (name.find("iron") != std::string::npos) kind = 3;
          else if (name.find("coal") != std::string::npos) kind = 4;
          else if (name.find("emerald") != std::string::npos) kind = 5;
          else if (name.find("redstone") != std::string::npos) kind = 6;
          else if (name.find("lapis") != std::string::npos) kind = 7;
          else if (name.find("quartz") != std::string::npos) kind = 8;
          else kind = 0;
        }
        env->DeleteLocalRef(blk);
        const double dx = (double)x + 0.5 - px;
        const double dy = (double)y - py;
        const double dz = (double)z + 0.5 - pz;
        OreBlockInfo& o = out[count++];
        o.x = x; o.y = y; o.z = z; o.kind = kind;
        o.dist = sqrt(dx * dx + dy * dy + dz * dz);
      }
    }
  }
  env->DeleteLocalRef(world);
  return count;
}

// --- Lote 4g: KillEffect (spec JAR visual.KillEffect) ------------------------
// Entity.getEntityId (MCP) / func_145782_y (SRG).
static jmethodID CachedEntityId(JNIEnv* env, jclass cls) {
  if (!cls) return nullptr;
  jmethodID m = MemberMethod(env, cls, "getEntityId", "()I");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, cls, "func_145782_y", "()I"); }
  if (!m) env->ExceptionClear();
  return m;
}

// Sonido en el jugador local: EntityPlayer.playSound (func_85030_a).
static void PlayLocalSound(JNIEnv* env, jobject player, const char* name, float vol, float pitch) {
  if (!player) return;
  jclass c = env->GetObjectClass(player);
  if (!c) { env->ExceptionClear(); return; }
  jmethodID m = MemberMethod(env, c, "playSound", "(Ljava/lang/String;FF)V");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_85030_a", "(Ljava/lang/String;FF)V"); }
  if (m) {
    jstring js = env->NewStringUTF(name);
    if (js) {
      env->CallVoidMethod(player, m, js, vol, pitch);
      if (env->ExceptionCheck()) env->ExceptionClear();
      env->DeleteLocalRef(js);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
}

// mc.objectMouseOver.entityHit instanceof EntityLivingBase -> getEntityId()
int GetCrosshairLivingId() {
  if (!g_resolved || !g_minecraft || !g_fObjectMouseOver || !g_fEntityHit) return 0;
  JNIEnv* env = Env();
  if (!env) return 0;
  LocalFrame frame(env, 64);
  if (!frame.ok) return 0;
  jobject mo = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mo) { env->ExceptionClear(); return 0; }
  jobject ent = env->GetObjectField(mo, g_fEntityHit);
  env->DeleteLocalRef(mo);
  if (env->ExceptionCheck() || !ent) { env->ExceptionClear(); return 0; }
  jclass clsLiving = CachedClass(env, "net/minecraft/entity/EntityLivingBase");
  int id = 0;
  if (clsLiving && env->IsInstanceOf(ent, clsLiving) == JNI_TRUE) {
    jclass eCls = env->GetObjectClass(ent);
    jmethodID mId = CachedEntityId(env, eCls);
    if (mId) {
      id = env->CallIntMethod(ent, mId);
      if (env->ExceptionCheck()) { env->ExceptionClear(); id = 0; }
    }
    if (eCls) env->DeleteLocalRef(eCls);
  }
  env->DeleteLocalRef(ent);
  return id;
}

bool GetLivingById(int id, float& hp, bool& isDead, double& x, double& y, double& z) {
  hp = 0.0f;
  isDead = false;
  x = y = z = 0.0;
  if (id == 0 || !g_resolved || !g_minecraft || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = LoadedEntities(env, world);
  if (env->ExceptionCheck() || !list) { env->ExceptionClear(); env->DeleteLocalRef(world); return false; }
  jobject found = nullptr;
  const int size = env->CallIntMethod(list, g_listSize);
  if (!env->ExceptionCheck() && size > 0) {
    for (int i = 0; i < size && !found; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      jclass c = env->GetObjectClass(e);
      jmethodID mId = CachedEntityId(env, c);
      int eid = 0;
      if (mId) {
        eid = env->CallIntMethod(e, mId);
        if (env->ExceptionCheck()) { env->ExceptionClear(); eid = 0; }
      }
      if (c) env->DeleteLocalRef(c);
      if (eid == id) found = e;
      else env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  bool ok = false;
  if (found) {
    jclass c = env->GetObjectClass(found);
    if (c) {
      jmethodID mHp = MemberMethod(env, c, "getHealth", "()F");
      if (!mHp) { env->ExceptionClear(); mHp = MemberMethod(env, c, "func_110143_aJ", "()F"); }
      if (mHp) {
        hp = env->CallFloatMethod(found, mHp);
        if (env->ExceptionCheck()) { env->ExceptionClear(); hp = 0.0f; }
      } else {
        env->ExceptionClear();
      }
      // El JAR usa `field_70128_L` (isDead): true = ya no cuenta como vivo.
      jmethodID mDead = MemberMethod(env, c, "isDead", "()Z");
      if (!mDead) { env->ExceptionClear(); mDead = MemberMethod(env, c, "func_70089_S", "()Z"); }
      if (mDead) {
        const bool alive = (env->CallBooleanMethod(found, mDead) == JNI_TRUE);
        if (env->ExceptionCheck()) { env->ExceptionClear(); isDead = false; }
        else isDead = !alive;
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(c);
    }
    ok = EntPos(env, found, x, y, z);
    env->DeleteLocalRef(found);
  }
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return ok;
}

// Campo estatico de una clase (p. ej. EnumParticleTypes.FLAME).
static jobject GetStaticFieldObj(JNIEnv* env, const char* clsName, const char* field,
                                 const char* srg, const char* sig) {
  jclass c = CachedClass(env, clsName);
  if (!c) return nullptr;
  jfieldID f = StaticField(env, c, field, sig);
  if (!f) { env->ExceptionClear(); f = StaticField(env, c, srg, sig); }
  if (!f) { env->ExceptionClear(); return nullptr; }
  jobject o = env->GetStaticObjectField(c, f);
  if (env->ExceptionCheck()) { env->ExceptionClear(); o = nullptr; }
  return o;
}

// triggerEffect() del JAR (visual.KillEffect): rayo + explosion (FLAME x15) +
// sangre (BLOCK_CRACK de redstone x50) + almas (PORTAL + ENCHANT + CLOUD), cada uno con su sonido.
bool SpawnKillEffect(double x, double y, double z, bool lightning, bool blood, bool explosion,
                     bool soul, int soulMode, bool soulSound) {
  if (!g_resolved || !g_minecraft || !g_fTheWorld || !g_fThePlayer) return false;
  if (!lightning && !blood && !explosion && !soul) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 512);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck()) { env->ExceptionClear(); player = nullptr; }
  jclass wCls = env->GetObjectClass(world);
  if (!wCls) {
    env->ExceptionClear();
    if (player) env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
    return false;
  }
  bool any = false;

  // --- Rayo: new EntityLightningBolt(world, x, y, z) + addWeatherEffect ----
  if (lightning) {
    jclass clsBolt = CachedClass(env, "net/minecraft/entity/effect/EntityLightningBolt");
    jmethodID mCtor = clsBolt
        ? MemberMethod(env, clsBolt, "<init>", "(Lnet/minecraft/world/World;DDD)V") : nullptr;
    if (!mCtor) env->ExceptionClear();
    if (mCtor) {
      jobject bolt = env->NewObject(clsBolt, mCtor, world, x, y, z);
      if (env->ExceptionCheck()) { env->ExceptionClear(); bolt = nullptr; }
      if (bolt) {
        jmethodID mAdd = MemberMethod(env, wCls, "addWeatherEffect",
                                          "(ILnet/minecraft/entity/Entity;)V");
        if (!mAdd) {
          env->ExceptionClear();
          mAdd = MemberMethod(env, wCls, "func_73027_a", "(ILnet/minecraft/entity/Entity;)V");
        }
        if (!mAdd) env->ExceptionClear();
        if (mAdd) {
          // El JAR: (int)(-Math.random() * 100000.0)
          const int eid = (int)(-(((double)rand() / (double)RAND_MAX) * 100000.0));
          env->CallVoidMethod(world, mAdd, eid, bolt);
          if (env->ExceptionCheck()) env->ExceptionClear();
          else any = true;
        }
        env->DeleteLocalRef(bolt);
      }
    }
    PlayLocalSound(env, player, "ambient.weather.thunder", 1.0f, 1.0f);
  }
  // --- Particulas: spawnParticle(EnumParticleTypes, x, y, z, vx, vy, vz, int[])
  jmethodID mSpawn = MemberMethod(env, wCls, "spawnParticle",
      "(Lnet/minecraft/util/EnumParticleTypes;DDDDDD[I)V");
  if (!mSpawn) {
    env->ExceptionClear();
    mSpawn = MemberMethod(env, wCls, "func_175688_a",
        "(Lnet/minecraft/util/EnumParticleTypes;DDDDDD[I)V");
  }
  if (!mSpawn) env->ExceptionClear();
  if (mSpawn) {
    if (explosion) {
      jobject flame = GetStaticFieldObj(env, "net/minecraft/util/EnumParticleTypes",
                                        "FLAME", "FLAME",
                                        "Lnet/minecraft/util/EnumParticleTypes;");
      if (flame) {
        jintArray empty = env->NewIntArray(0);
        if (empty) {
          for (int i = 0; i < 15; ++i) {
            const double vx = (((double)rand() / (double)RAND_MAX) - 0.5) * 0.5;
            const double vy = ((double)rand() / (double)RAND_MAX) * 0.5;
            const double vz = (((double)rand() / (double)RAND_MAX) - 0.5) * 0.5;
            env->CallVoidMethod(world, mSpawn, flame, x, y + 1.0, z, vx, vy, vz, empty);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            any = true;
          }
          env->DeleteLocalRef(empty);
        }
        env->DeleteLocalRef(flame);
      }
      PlayLocalSound(env, player, "random.explode", 0.8f, 1.2f);
    }
    if (blood) {
      // stateId = Block.getStateId(Blocks.redstone_block.getDefaultState())
      int stateId = 0;
      jobject redstone = GetStaticFieldObj(env, "net/minecraft/init/Blocks",
                                           "redstone_block", "field_150451_bX",
                                           "Lnet/minecraft/block/Block;");
      if (redstone) {
        jclass bCls = env->GetObjectClass(redstone);
        if (bCls) {
          jmethodID mDef = MemberMethod(env, bCls, "getDefaultState",
              "()Lnet/minecraft/block/state/IBlockState;");
          if (!mDef) {
            env->ExceptionClear();
            mDef = MemberMethod(env, bCls, "func_176223_P",
                "()Lnet/minecraft/block/state/IBlockState;");
          }
          if (!mDef) env->ExceptionClear();
          jmethodID mStateId = StaticMethod(env, bCls, "getStateId",
              "(Lnet/minecraft/block/state/IBlockState;)I");
          if (!mStateId) {
            env->ExceptionClear();
            mStateId = StaticMethod(env, bCls, "func_176210_f",
                "(Lnet/minecraft/block/state/IBlockState;)I");
          }
          if (!mStateId) env->ExceptionClear();
          jobject state = mDef ? env->CallObjectMethod(redstone, mDef) : nullptr;
          if (env->ExceptionCheck()) { env->ExceptionClear(); state = nullptr; }
          if (mStateId && state) {
            stateId = env->CallStaticIntMethod(bCls, mStateId, state);
            if (env->ExceptionCheck()) { env->ExceptionClear(); stateId = 0; }
          }
          if (state) env->DeleteLocalRef(state);
          env->DeleteLocalRef(bCls);
        }
        env->DeleteLocalRef(redstone);
      }
      jobject crack = GetStaticFieldObj(env, "net/minecraft/util/EnumParticleTypes",
                                        "BLOCK_CRACK", "BLOCK_CRACK",
                                        "Lnet/minecraft/util/EnumParticleTypes;");
      if (crack) {
        jintArray data = env->NewIntArray(1);
        if (data) {
          env->SetIntArrayRegion(data, 0, 1, (const jint*)&stateId);
          if (env->ExceptionCheck()) env->ExceptionClear();
          for (int i = 0; i < 50; ++i) {
            const double vx = (((double)rand() / (double)RAND_MAX) - 0.5) * 0.4;
            const double vy = ((double)rand() / (double)RAND_MAX) * 0.3;
            const double vz = (((double)rand() / (double)RAND_MAX) - 0.5) * 0.4;
            env->CallVoidMethod(world, mSpawn, crack, x, y + 1.0, z, vx, vy, vz, data);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
            any = true;
          }
          env->DeleteLocalRef(data);
        }
        env->DeleteLocalRef(crack);
      }
      PlayLocalSound(env, player, "dig.stone", 0.7f, 0.8f);
    }
    // --- Soul Effects (Almas): espiral ascendente de particulas misticas ----
    if (soul) {
      jobject portal = GetStaticFieldObj(env, "net/minecraft/util/EnumParticleTypes",
                                        "PORTAL", "PORTAL",
                                        "Lnet/minecraft/util/EnumParticleTypes;");
      jobject enchant = GetStaticFieldObj(env, "net/minecraft/util/EnumParticleTypes",
                                         "ENCHANTMENT_TABLE", "ENCHANTMENT_TABLE",
                                         "Lnet/minecraft/util/EnumParticleTypes;");
      jobject cloud = GetStaticFieldObj(env, "net/minecraft/util/EnumParticleTypes",
                                       "CLOUD", "CLOUD",
                                       "Lnet/minecraft/util/EnumParticleTypes;");
      jintArray empty = env->NewIntArray(0);
      if (empty) {
        const int count = (soulMode == 1) ? 32 : 24;
        for (int i = 0; i < count; ++i) {
          const double progress = (double)i / (double)count;
          const double angle = progress * 6.283185307179586 * (soulMode == 1 ? 3.0 : 2.0);
          const double rad = (soulMode == 2) ? 0.35 : (0.18 + progress * 0.45);
          const double px = x + cos(angle) * rad;
          const double pz = z + sin(angle) * rad;
          const double py = y + 0.15 + progress * 2.2;
          const double vy = 0.08 + progress * 0.12;
          const double vx = (soulMode == 1) ? (-sin(angle) * 0.06) : (((double)rand() / (double)RAND_MAX - 0.5) * 0.04);
          const double vz = (soulMode == 1) ? (cos(angle) * 0.06) : (((double)rand() / (double)RAND_MAX - 0.5) * 0.04);

          if (portal) {
            env->CallVoidMethod(world, mSpawn, portal, px, py, pz, vx, vy, vz, empty);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
          }
          if (enchant && (i % 2 == 0)) {
            env->CallVoidMethod(world, mSpawn, enchant, px, py, pz, vx * 0.5, vy * 0.5, vz * 0.5, empty);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
          }
          if (cloud && (i % 4 == 0)) {
            env->CallVoidMethod(world, mSpawn, cloud, x, y + 0.3 + progress * 1.5, z, 0.0, 0.05, 0.0, empty);
            if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
          }
          any = true;
        }
        env->DeleteLocalRef(empty);
      }
      if (portal) env->DeleteLocalRef(portal);
      if (enchant) env->DeleteLocalRef(enchant);
      if (cloud) env->DeleteLocalRef(cloud);

      if (soulSound) {
        PlayLocalSound(env, player, "mob.ghast.scream", 0.5f, 1.8f);
        PlayLocalSound(env, player, "portal.portal", 0.6f, 1.4f);
      }
    }
  }
  env->DeleteLocalRef(wCls);
  if (player) env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return any;
}

// --- Lote 4i: Trajectories / Explosions / ItemPhysics -----------------------
bool GetEyePosition(double& x, double& y, double& z) {
  x = y = z = 0.0;
  double px = 0.0, py = 0.0, pz = 0.0;
  float yaw = 0.0f, pitch = 0.0f;
  if (!GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  float eye = 1.62f;
  JNIEnv* env = Env();
  if (env && g_minecraft && g_fThePlayer) {
    jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
    if (player && !env->ExceptionCheck()) {
      jclass c = env->GetObjectClass(player);
      if (c) {
        jmethodID m = FindMethod3(env, c, "getEyeHeight", "func_70047_e", nullptr, "()F");
        if (m) {
          const float h = env->CallFloatMethod(player, m);
          if (!env->ExceptionCheck() && h > 0.1f && h < 3.0f) eye = h;
          else env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(c);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(player);
    } else {
      env->ExceptionClear();
    }
  }
  x = px; y = py + (double)eye; z = pz;
  return true;
}

int GetItemInUseCount() {
  JNIEnv* env = Env();
  if (!env || !g_minecraft || !g_fThePlayer) return 0;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return 0; }
  int out = 0;
  jclass c = env->GetObjectClass(player);
  if (c) {
    jmethodID m = MemberMethod(env, c, "getItemInUseDuration", "()I");
    if (!m) {
      env->ExceptionClear();
      m = MemberMethod(env, c, "func_71052_bv", "()I");
    }
    if (m) {
      out = env->CallIntMethod(player, m);
      if (env->ExceptionCheck()) { env->ExceptionClear(); out = 0; }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(c);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(player);
  return out;
}

// Definido mas abajo (scan de SafeWalk); se declara aqui para reutilizarlo.
static bool CellIsAir(JNIEnv* env, jobject world, int bx, int by, int bz);

bool IsAirAtBlock(double x, double y, double z) {
  JNIEnv* env = Env();
  if (!env || !g_minecraft || !g_fTheWorld) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  const bool air = CellIsAir(env, world, (int)floor(x), (int)floor(y), (int)floor(z));
  env->DeleteLocalRef(world);
  return air;
}

// --- Lote 4j: BedPlates ------------------------------------------------------
// Nombre sin ofuscar del bloque (tile.wool, tile.wood, tile.obsidian, ...), su
// metadata y si es aire. Base de las defensas, la herramienta y el color de equipo.
bool GetBlockInfoAt(int x, int y, int z, BlockInfo& out) {
  out.air = true;
  out.meta = 0;
  out.valid = false;
  out.name[0] = '\0';
  JNIEnv* env = Env();
  if (!env || !g_minecraft || !g_fTheWorld) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jclass wCls = env->GetObjectClass(world);
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  if (!wCls || !posCls || !posCtor) {
    env->ExceptionClear();
    if (wCls) env->DeleteLocalRef(wCls);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject bp = env->NewObject(posCls, posCtor, (jint)x, (jint)y, (jint)z);
  if (env->ExceptionCheck() || !bp) {
    env->ExceptionClear();
    env->DeleteLocalRef(wCls);
    env->DeleteLocalRef(world);
    return false;
  }
  jmethodID mState = MemberMethod(env, wCls, "getBlockState",
      "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
  if (!mState) {
    env->ExceptionClear();
    mState = MemberMethod(env, wCls, "func_180495_p",
        "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
  }
  if (!mState) {
    env->ExceptionClear();
    env->DeleteLocalRef(bp);
    env->DeleteLocalRef(wCls);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject state = env->CallObjectMethod(world, mState, bp);
  env->DeleteLocalRef(bp);
  if (env->ExceptionCheck() || !state) {
    env->ExceptionClear();
    env->DeleteLocalRef(wCls);
    env->DeleteLocalRef(world);
    return false;
  }
  jclass sCls = env->GetObjectClass(state);
  if (sCls) {
    jmethodID mBlock = MemberMethod(env, sCls, "getBlock", "()Lnet/minecraft/block/Block;");
    if (!mBlock) {
      env->ExceptionClear();
      mBlock = MemberMethod(env, sCls, "func_177230_c", "()Lnet/minecraft/block/Block;");
    }
    jobject block = mBlock ? env->CallObjectMethod(state, mBlock) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); block = nullptr; }
    if (block) {
      jclass bCls = env->GetObjectClass(block);
      if (bCls) {
        // Metadata 0..15: Block.getMetaFromState(state)
        jmethodID mMeta = StaticMethod(env, bCls, "getMetaFromState",
            "(Lnet/minecraft/block/state/IBlockState;)I");
        if (!mMeta) {
          env->ExceptionClear();
          mMeta = StaticMethod(env, bCls, "func_176201_c",
              "(Lnet/minecraft/block/state/IBlockState;)I");
        }
        if (mMeta) {
          const jint meta = env->CallStaticIntMethod(bCls, mMeta, state);
          if (!env->ExceptionCheck()) out.meta = (int)meta & 15;
          else env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        jmethodID mName = MemberMethod(env, bCls, "getUnlocalizedName", "()Ljava/lang/String;");
        if (!mName) {
          env->ExceptionClear();
          mName = MemberMethod(env, bCls, "func_149739_a", "()Ljava/lang/String;");
        }
        if (mName) {
          jstring js = (jstring)env->CallObjectMethod(block, mName);
          if (!env->ExceptionCheck() && js) {
            const char* utf = env->GetStringUTFChars(js, nullptr);
            if (utf) {
              int w = 0;
              for (int r = 0; utf[r] != '\0' && w < 63; ++r) out.name[w++] = utf[r];
              out.name[w] = '\0';
              env->ReleaseStringUTFChars(js, utf);
            }
            env->DeleteLocalRef(js);
          } else {
            env->ExceptionClear();
          }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(bCls);
      } else {
        env->ExceptionClear();
      }
      // Aire = el nombre sin ofuscar contiene "air" (tile.air / air).
      out.air = (out.name[0] == '\0') || (std::string(out.name).find("air") != std::string::npos);
      out.valid = true;
      env->DeleteLocalRef(block);
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(sCls);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(state);
  env->DeleteLocalRef(wCls);
  env->DeleteLocalRef(world);
  return out.valid;
}
static std::map<int, double> g_itemSpinRates;
static double ItemSpinRand() { return (double)rand() / (double)RAND_MAX; }

bool UpdateItemPhysics(float spinSpeed) {
  if (!g_resolved || !g_minecraft || !g_fTheWorld || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 512);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = LoadedEntities(env, world);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  jclass clsItem = CachedClass(env, "net/minecraft/entity/item/EntityItem");
  const int size = env->CallIntMethod(list, g_listSize);
  bool any = false;
  if (!env->ExceptionCheck() && clsItem && size > 0) {
    for (int i = 0; i < size; ++i) {
      jobject e = env->CallObjectMethod(list, g_listGet, i);
      if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
      if (!env->IsInstanceOf(e, clsItem)) { env->DeleteLocalRef(e); continue; }
      jclass c = env->GetObjectClass(e);
      jmethodID mId = CachedEntityId(env, c);
      int id = 0;
      if (mId) {
        id = env->CallIntMethod(e, mId);
        if (env->ExceptionCheck()) { env->ExceptionClear(); id = 0; }
      }
      jfieldID fHover = c ? MemberField(env, c, "hoverStart", "F") : nullptr;
      if (!fHover) { env->ExceptionClear(); fHover = c ? MemberField(env, c, "field_70290_d", "F") : nullptr; }
      if (!fHover) {
        env->ExceptionClear();
        if (c) env->DeleteLocalRef(c);
        env->DeleteLocalRef(e);
        continue;
      }
      double rate = 0.0;
      std::map<int, double>::iterator it = g_itemSpinRates.find(id);
      if (it == g_itemSpinRates.end()) {
        // JAR: (random*2 - 1) * (0.02 + random*0.06) * spinSpeed
        rate = (ItemSpinRand() * 2.0 - 1.0) * (0.02 + ItemSpinRand() * 0.06) * (double)spinSpeed;
        g_itemSpinRates[id] = rate;
      } else {
        rate = it->second;
      }
      float hover = env->GetFloatField(e, fHover);
      if (!env->ExceptionCheck()) {
        hover += (float)rate;
        if (hover > 6.2831855f || hover < 0.0f) hover = (float)fmod((double)hover, 6.2831855);
        env->SetFloatField(e, fHover, hover);
        if (!env->ExceptionCheck()) any = true;
        else env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      if (c) env->DeleteLocalRef(c);
      env->DeleteLocalRef(e);
    }
  } else {
    env->ExceptionClear();
  }
  if (g_itemSpinRates.size() > 1024) g_itemSpinRates.clear();
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return any;
}

void ResetItemPhysics() { g_itemSpinRates.clear(); }

// --- Lote 4j: NoHurtCam ------------------------------------------------------
bool ZeroHurtOnDamage(bool removeFlash) {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  if (!pCls) { env->ExceptionClear(); env->DeleteLocalRef(player); return false; }
  jfieldID fHurt = MemberField(env, pCls, "hurtTime", "I");
  if (!fHurt) { env->ExceptionClear(); fHurt = MemberField(env, pCls, "field_70737_aN", "I"); }
  bool applied = false;
  if (fHurt) {
    const jint hurt = env->GetIntField(player, fHurt);
    if (!env->ExceptionCheck()) {
      if (hurt > 0) {                     // el JAR solo actua si hurtTime > 0
        env->SetIntField(player, fHurt, 0);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else applied = true;
        if (removeFlash) {
          jfieldID fMax = MemberField(env, pCls, "maxHurtTime", "I");
          if (!fMax) { env->ExceptionClear(); fMax = MemberField(env, pCls, "field_70738_aO", "I"); }
          if (fMax) {
            env->SetIntField(player, fMax, 0);
            if (env->ExceptionCheck()) env->ExceptionClear();
          } else {
            env->ExceptionClear();
          }
        }
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return applied;
}

// ===========================================================================
//  AimAssist (spec JAR): getEnemy (menor |fov|) + caja del objetivo + raton
// ===========================================================================

// getEntityBoundingBox() -> AxisAlignedBB: los 6 dobles con fallback
// MCP -> SRG -> notch (en Lunar la clase es net.minecraft.* con miembros SRG).
static bool ReadBoundingBox(JNIEnv* env, jobject entity,
                            double& minX, double& minY, double& minZ,
                            double& maxX, double& maxY, double& maxZ) {
  jclass eCls = env->GetObjectClass(entity);
  if (!eCls) { env->ExceptionClear(); return false; }
  jmethodID m = MemberMethod(env, eCls, "getEntityBoundingBox",
                                 "()Lnet/minecraft/util/AxisAlignedBB;");
  if (!m) {
    env->ExceptionClear();
    m = MemberMethod(env, eCls, "func_174813_aQ", "()Lnet/minecraft/util/AxisAlignedBB;");
  }
  jobject bb = nullptr;
  if (m) {
    bb = env->CallObjectMethod(entity, m);
    if (env->ExceptionCheck()) { env->ExceptionClear(); bb = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(eCls);
  if (!bb) return false;
  jclass bCls = env->GetObjectClass(bb);
  if (!bCls) { env->ExceptionClear(); env->DeleteLocalRef(bb); return false; }
  static const char* kMcp[6] = { "minX", "minY", "minZ", "maxX", "maxY", "maxZ" };
  static const char* kSrg[6] = { "field_72340_a", "field_72338_b", "field_72339_c",
                                 "field_72336_d", "field_72337_e", "field_72334_f" };
  static const char* kObf[6] = { "a", "b", "c", "d", "e", "f" };
  double* out[6] = { &minX, &minY, &minZ, &maxX, &maxY, &maxZ };
  bool ok = true;
  for (int i = 0; i < 6 && ok; ++i) {
    jfieldID f = MemberField(env, bCls, kMcp[i], "D");
    if (!f) { env->ExceptionClear(); f = MemberField(env, bCls, kSrg[i], "D"); }
    if (!f) { env->ExceptionClear(); f = MemberField(env, bCls, kObf[i], "D"); }
    if (f) {
      *out[i] = env->GetDoubleField(bb, f);
      if (env->ExceptionCheck()) { env->ExceptionClear(); ok = false; }
    } else {
      env->ExceptionClear();
      ok = false;
    }
  }
  env->DeleteLocalRef(bCls);
  env->DeleteLocalRef(bb);
  return ok;
}

// canEntityBeSeen() del jugador local. Fail-open: si no resuelve el metodo se
// considera visible (mejor apuntar de mas que descartar objetivos validos).
static bool CanSeeEntity(JNIEnv* env, jobject self, jobject other) {
  if (!self || !other) return true;
  jclass c = env->GetObjectClass(self);
  if (!c) { env->ExceptionClear(); return true; }
  jmethodID m = MemberMethod(env, c, "canEntityBeSeen", "(Lnet/minecraft/entity/Entity;)Z");
  if (!m) {
    env->ExceptionClear();
    m = MemberMethod(env, c, "func_70685_l", "(Lnet/minecraft/entity/Entity;)Z");
  }
  bool seen = true;
  if (m) {
    const jboolean r = env->CallBooleanMethod(self, m, other);
    if (!env->ExceptionCheck()) seen = (r == JNI_TRUE);
    else { env->ExceptionClear(); seen = true; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return seen;
}

// Armadura agregada del jugador (damage reduction total). 1.8 la expone en
// EntityPlayer.getTotalArmorValue() (SRG func_70632_bB / func_70630_aJ segun el
// mapping). Si no resuelve devuelve -1: el Target Mode "Armor" cae entonces a la
// vida como criterio, nunca inventa un valor.
static float EntTotalArmor(JNIEnv* env, jobject e) {
  jclass c = env->GetObjectClass(e);
  if (!c) { env->ExceptionClear(); return -1.0f; }
  jmethodID m = MemberMethod(env, c, "getTotalArmorValue", "()I");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_70632_bB", "()I"); }
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, c, "func_70630_aJ", "()I"); }
  float v = -1.0f;
  if (m) {
    const jint r = env->CallIntMethod(e, m);
    if (!env->ExceptionCheck()) v = (float)r;
    else env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(c);
  return v;
}

bool GetAimTargetBox(float distance, float maxAngle, bool throughBlock, bool ignoreTeammates,
                     float& minX, float& minY, float& minZ,
                     float& maxX, float& maxY, float& maxZ,
                     double& ex, double& ey, double& ez, float& eyeHeight,
                     bool& mouseOver, float& fov, int targetMode,
                     int lockedId, int* outId, bool ignoreInvisible, bool ignoreBots) {
  minX = minY = minZ = maxX = maxY = maxZ = 0.0f;
  ex = ey = ez = 0.0;
  eyeHeight = 1.62f;
  mouseOver = false;
  fov = 0.0f;
  if (outId) *outId = 0;
  if (!g_resolved || !g_fPlayerEntities || !g_listSize || !g_listGet) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 256);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jobject list = env->GetObjectField(world, g_fPlayerEntities);
  if (env->ExceptionCheck() || !list) {
    env->ExceptionClear();
    env->DeleteLocalRef(world);
    return false;
  }
  const int size = env->CallIntMethod(list, g_listSize);
  if (env->ExceptionCheck() || size <= 1) {
    env->ExceptionClear();
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  double px, py, pz;
  float pyaw, ppitch;
  if (!GetLocalPlayer(px, py, pz, pyaw, ppitch)) {
    env->DeleteLocalRef(list);
    env->DeleteLocalRef(world);
    return false;
  }
  jobject self = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck()) { env->ExceptionClear(); self = nullptr; }
  if (ignoreBots) RefreshTabUuids(env);
  // objectMouseOver.entityHit -> flag "Aim while on target"
  jobject hit = nullptr;
  if (g_fObjectMouseOver && g_fEntityHit) {
    jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
    if (env->ExceptionCheck()) { env->ExceptionClear(); mop = nullptr; }
    if (mop) {
      hit = env->GetObjectField(mop, g_fEntityHit);
      if (env->ExceptionCheck()) { env->ExceptionClear(); hit = nullptr; }
      env->DeleteLocalRef(mop);
    }
  }
  bool found = false;
  // Puntuacion unica "mayor = mejor": cada Target Mode normaliza su metrica a
  // este formato (Distance -> -dist, Yaw -> -|fov|, Health -> -vida,
  // Armor -> -armadura, Threat -> amenaza, Lock -> +infinito).
  float bestScore = -1.0e30f;
  for (int i = 0; i < size; ++i) {
    jobject e = env->CallObjectMethod(list, g_listGet, i);
    if (!e || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
    if (self && env->IsSameObject(e, self)) { env->DeleteLocalRef(e); continue; }
    // isDead / deathTime (JAR: field_70128_L y field_70725_aQ)
    bool skip = false;
    jclass eCls = env->GetObjectClass(e);
    if (eCls) {
      jfieldID fDead = MemberField(env, eCls, "isDead", "Z");
      if (!fDead) { env->ExceptionClear(); fDead = MemberField(env, eCls, "field_70128_L", "Z"); }
      if (fDead) {
        if (env->GetBooleanField(e, fDead)) skip = true;
        if (env->ExceptionCheck()) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      jfieldID fDeath = MemberField(env, eCls, "deathTime", "I");
      if (!fDeath) { env->ExceptionClear(); fDeath = MemberField(env, eCls, "field_70725_aQ", "I"); }
      if (fDeath) {
        if (env->GetIntField(e, fDeath) != 0) skip = true;
        if (env->ExceptionCheck()) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(eCls);
    } else {
      env->ExceptionClear();
    }
    if (skip) { env->DeleteLocalRef(e); continue; }
    double tx, ty, tz;
    if (!EntPos(env, e, tx, ty, tz)) { env->DeleteLocalRef(e); continue; }
    const double ddx = tx - px, ddy = ty - py, ddz = tz - pz;
    const double dist3 = sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
    if (dist3 > (double)distance) { env->DeleteLocalRef(e); continue; }
    // fovToEntity del JAR: -atan2(dx, dz) en grados; fov firmado = wrap(yaw - el)
    const float fovTo = (float)(-atan2(ddx, ddz) * 180.0 / 3.141592653589793);
    float f = pyaw - fovTo;
    while (f > 180.0f) f -= 360.0f;
    while (f < -180.0f) f += 360.0f;
    if (fabsf(f) > maxAngle) { env->DeleteLocalRef(e); continue; }
    if (!throughBlock && !CanSeeEntity(env, self, e)) { env->DeleteLocalRef(e); continue; }
    if (ignoreTeammates && (SameTeam(env, world, self, e) || IsFriendFlagged(env, e))) { env->DeleteLocalRef(e); continue; }
    // Slinky trata a los "bots" (marca Anti Bot o fuera de la tab-list) como no
    // validos para apuntar (entity_flags_has(e, 7)); fail-open sin datos.
    if (ignoreBots && IsBotEntity(env, e)) { env->DeleteLocalRef(e); continue; }
    if (ignoreInvisible && EntInvisible(env, e)) { env->DeleteLocalRef(e); continue; }
    // entityId del candidato: lo necesitan el Target Lock y el outId.
    int eid = 0;
    jclass idCls = env->GetObjectClass(e);
    if (idCls) {
      jmethodID mId = CachedEntityId(env, idCls);
      if (mId) {
        eid = env->CallIntMethod(e, mId);
        if (env->ExceptionCheck()) { env->ExceptionClear(); eid = 0; }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(idCls);
    } else {
      env->ExceptionClear();
    }

    // Target Lock (Vape 4.21, "Require mouse down"): el objetivo ya fijado por el
    // llamador manda mientras siga cumpliendo distancia/angulo (filtrado antes),
    // asi la mira no salta de enemigo cuando dos rivales se cruzan.
    const bool locked = (lockedId != 0 && eid == lockedId);

    float score = 0.0f;
    if (locked) {
      score = 1.0e29f;
    } else if (targetMode == 0) {          // Distance
      score = (float)-dist3;
    } else if (targetMode == 2) {          // Health
      score = -EntHealth(env, e);
    } else if (targetMode == 3) {          // Armor (cae a vida si no resuelve)
      const float armor = EntTotalArmor(env, e);
      score = (armor >= 0.0f) ? -armor : -EntHealth(env, e);
    } else if (targetMode == 4) {          // Threat
      float threatScore = 100.0f - fabsf(f);
      jclass ec = env->GetObjectClass(e);
      if (ec) {
        jfieldID fy = MemberField(env, ec, "rotationYaw", "F");
        if (!fy) { env->ExceptionClear(); fy = MemberField(env, ec, "field_70177_z", "F"); }
        if (!fy) { env->ExceptionClear(); fy = MemberField(env, ec, "y", "F"); }
        if (fy) {
          const float tYaw = env->GetFloatField(e, fy);
          if (!env->ExceptionCheck()) {
            const float yawToUs = (float)(atan2(pz - tz, px - tx) * 180.0 / 3.141592653589793 - 90.0);
            float dYaw = fabsf(tYaw - yawToUs);
            while (dYaw > 180.0f) dYaw -= 360.0f;
            if (fabsf(dYaw) < 35.0f) threatScore += 65.0f;
          } else {
            env->ExceptionClear();
          }
        }
        env->DeleteLocalRef(ec);
      }
      threatScore += (20.0f - EntHealth(env, e)) * 1.5f;
      threatScore += ((float)distance - (float)dist3) * 2.0f;
      score = threatScore;
    }
    if (score <= bestScore) { env->DeleteLocalRef(e); continue; }
    bestScore = score;
    if (outId) *outId = eid;
    fov = f;

    double bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ;
    if (!ReadBoundingBox(env, e, bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ)) {
      // Respaldo: caja estandar de jugador (0.6 x 1.8) si el AABB no resuelve.
      bMinX = tx - 0.3; bMinY = ty; bMinZ = tz - 0.3;
      bMaxX = tx + 0.3; bMaxY = ty + 1.8; bMaxZ = tz + 0.3;
    }
    // AxisAlignedBB.expand(-0.05, -0.9, -0.1).offset(0, 0.405, 0) del JAR.
    minX = (float)(bMinX + 0.05);
    minY = (float)(bMinY + 0.9 + 0.405);
    minZ = (float)(bMinZ + 0.1);
    maxX = (float)(bMaxX - 0.05);
    maxY = (float)(bMaxY - 0.9 + 0.405);
    maxZ = (float)(bMaxZ - 0.1);
    ex = tx; ey = ty; ez = tz;
    eyeHeight = 1.62f;
    jclass eCls2 = env->GetObjectClass(e);
    if (eCls2) {
      jmethodID mEye = MemberMethod(env, eCls2, "getEyeHeight", "()F");
      if (!mEye) { env->ExceptionClear(); mEye = MemberMethod(env, eCls2, "func_70047_e", "()F"); }
      if (mEye) {
        const float h = env->CallFloatMethod(e, mEye);
        if (!env->ExceptionCheck() && h > 0.1f && h < 3.0f) eyeHeight = h;
        else env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(eCls2);
    } else {
      env->ExceptionClear();
    }
    mouseOver = (hit && env->IsSameObject(hit, e)) ? true : false;
    found = true;
    env->DeleteLocalRef(e);
  }
  if (hit) env->DeleteLocalRef(hit);
  if (self) env->DeleteLocalRef(self);
  env->DeleteLocalRef(list);
  env->DeleteLocalRef(world);
  return found;
}

bool GetMouseDelta(int& dx, int& dy) {
  dx = 0;
  dy = 0;
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  if (!mcCls) { env->ExceptionClear(); return false; }
  jfieldID fH = MemberField(env, mcCls, "mouseHelper", "Lnet/minecraft/util/MouseHelper;");
  if (!fH) {
    env->ExceptionClear();
    fH = MemberField(env, mcCls, "field_71417_B", "Lnet/minecraft/util/MouseHelper;");
  }
  env->DeleteLocalRef(mcCls);
  if (!fH) { env->ExceptionClear(); return false; }
  jobject mh = env->GetObjectField(g_minecraft, fH);
  if (env->ExceptionCheck() || !mh) { env->ExceptionClear(); return false; }
  jclass hCls = env->GetObjectClass(mh);
  bool ok = false;
  if (hCls) {
    jfieldID fx = MemberField(env, hCls, "deltaX", "I");
    if (!fx) { env->ExceptionClear(); fx = MemberField(env, hCls, "field_74377_a", "I"); }
    jfieldID fy = MemberField(env, hCls, "deltaY", "I");
    if (!fy) { env->ExceptionClear(); fy = MemberField(env, hCls, "field_74375_b", "I"); }
    if (fx && fy) {
      dx = env->GetIntField(mh, fx);
      dy = env->GetIntField(mh, fy);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(hCls);
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mh);
  return ok;
}

static std::string g_edgeHow = "none";
const char* EdgeHow() { return g_edgeHow.c_str(); }

bool IsNearEdge(float edgeRange) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  double px, py, pz;
  float yaw, pitch;
  if (!GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  jclass wCls = env->GetObjectClass(world);
  jmethodID mState = MemberMethod(env, wCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
  if (!mState) { env->ExceptionClear(); mState = MemberMethod(env, wCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;"); }
  jclass stCls = CachedClass(env, "net/minecraft/block/state/IBlockState");
  jmethodID mBlock = stCls ? MemberMethod(env, stCls, "getBlock", "()Lnet/minecraft/block/Block;") : nullptr;
  if (!mBlock) { env->ExceptionClear(); mBlock = stCls ? MemberMethod(env, stCls, "func_177230_c", "()Lnet/minecraft/block/Block;") : nullptr; }
  jclass bCls = CachedClass(env, "net/minecraft/block/Block");
  jmethodID mMat = bCls ? MemberMethod(env, bCls, "getMaterial", "()Lnet/minecraft/block/material/Material;") : nullptr;
  if (!mMat) { env->ExceptionClear(); mMat = bCls ? MemberMethod(env, bCls, "func_149688_o", "()Lnet/minecraft/block/material/Material;") : nullptr; }
  jclass mCls = CachedClass(env, "net/minecraft/block/material/Material");
  jfieldID fAir = mCls ? StaticField(env, mCls, "air", "Lnet/minecraft/block/material/Material;") : nullptr;
  if (!fAir) { env->ExceptionClear(); fAir = mCls ? StaticField(env, mCls, "field_151579_a", "Lnet/minecraft/block/material/Material;") : nullptr; }
  bool edge = false;
  if (posCtor && mState && mBlock && mMat && fAir && !env->ExceptionCheck()) {
    g_edgeHow = "scan";
    jobject air = env->GetStaticObjectField(mCls, fAir);
    const int r = (std::max)(1, (int)edgeRange);
    const int bx = (int)floor(px), by = (int)floor(py), bz = (int)floor(pz);
    for (int dx = -r; dx <= r && !edge; ++dx) {
      for (int dz = -r; dz <= r && !edge; ++dz) {
        bool columnAir = true;
        for (int dy = 0; dy >= -5 && columnAir; --dy) {
          jobject bp = env->NewObject(posCls, posCtor, (jint)(bx + dx), (jint)(by + dy), (jint)(bz + dz));
          if (!bp || env->ExceptionCheck()) { env->ExceptionClear(); columnAir = false; break; }
          jobject state = env->CallObjectMethod(world, mState, bp);
          bool isAir = true;
          if (state && !env->ExceptionCheck()) {
            jobject blk = env->CallObjectMethod(state, mBlock);
            if (blk && !env->ExceptionCheck()) {
              jobject mat = env->CallObjectMethod(blk, mMat);
              if (mat && !env->ExceptionCheck()) {
                isAir = air && env->IsSameObject(mat, air);
                env->DeleteLocalRef(mat);
              } else {
                env->ExceptionClear();
              }
              env->DeleteLocalRef(blk);
            } else {
              env->ExceptionClear();
            }
            env->DeleteLocalRef(state);
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(bp);
          if (!isAir) columnAir = false;
        }
        if (columnAir) edge = true;
      }
    }
    if (air) env->DeleteLocalRef(air);
  } else {
    env->ExceptionClear();
    g_edgeHow = "math";
    // Fallback sin mappings (vanilla ofuscado / Lunar: las clases
    // BlockPos/IBlockState van ofuscadas y el escaneo de mundo no resuelve).
    // Dirigido por MOVIMIENTO, no por mirada: al puentear hacia atrás
    // (eagle/fastbridge) el borde está DETRÁS y proyectar al frente jamás lo
    // veía (solo cazaba saltos hacia delante). Con velocidad se proyecta en
    // la dirección de movimiento; quieto, se vigilan los 4 bordes cercanos.
    // Equivale en espíritu al isAirBlock bajo los pies del JAR: agnóstico a
    // la dirección. A 500 Hz de poll, 0.35 m dan ~30 ticks de antelación.
    double mx = 0.0, my = 0.0, mz = 0.0;
    const bool hasMotion = GetMotion(mx, my, mz);
    const double kProj = edgeRange < 0.35f ? 0.35 : (double)edgeRange;
    auto crosses = [&](double ax, double az) {
      return (floor(ax) != floor(px)) || (floor(az) != floor(pz));
    };
    const double sp2 = mx * mx + mz * mz;
    if (hasMotion && sp2 > 0.03 * 0.03) {
      const double sp = sqrt(sp2);
      edge = crosses(px + mx / sp * kProj, pz + mz / sp * kProj);
    } else {
      edge = crosses(px + kProj, pz) || crosses(px - kProj, pz) ||
             crosses(px, pz + kProj) || crosses(px, pz - kProj);
    }
  }
    env->DeleteLocalRef(wCls);
    env->DeleteLocalRef(world);
  return edge;
}

// ---------------------------------------------------------------------------
// BORDE REAL DEL JAR (SafeWalk.playerOverAir)
//
// El JAR no escanea un area: pregunta por el UNICO bloque bajo los pies,
// `world.isAirBlock(BlockPos(floor(x), floor(y-1), floor(z)))`. La diferencia
// importa: en un puente de 1 bloque el scan 3x3 de IsNearEdge ve aire en los
// vecinos LATERALES de todo el puente, asi que devolvia "borde" siempre -> el
// modulo se quedaba agachado en medio del puente y no se podia puentear
// rapido. Bajo los pies el aire solo aparece cuando el centro del jugador ya
// paso el borde, que es exactamente cuando el JAR pulsaba sneak.
//
// `ahead` (opt, metros) adelanta la comprobacion en la direccion de MOVIMIENTO
// usando el bloque bajo el punto proyectado: a velocidad de puenteo son 2-3
// ticks de antelacion (margen para el ping). Quieto se evalua solo bajo los
// pies. Direccion de movimiento, no de mirada: al puentear hacia atras el
// hueco esta en el sentido en el que te mueves y la antelacion debe ir ahi.
// ---------------------------------------------------------------------------
static std::string g_overAirHow = "none";
const char* OverAirHow() { return g_overAirHow.c_str(); }

// Celda de aire: via rapida World.isAirBlock(BlockPos) (lo que llama el JAR) y,
// si ese nombre no resuelve (ofuscado), getBlockState -> Block.getMaterial ==
// Material.air (la misma cadena que usa el scan de IsNearEdge).
static bool CellIsAir(JNIEnv* env, jobject world, int bx, int by, int bz) {
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  if (!posCls || !posCtor) { env->ExceptionClear(); return false; }
  jobject bp = env->NewObject(posCls, posCtor, (jint)bx, (jint)by, (jint)bz);
  if (!bp || env->ExceptionCheck()) { env->ExceptionClear(); return false; }
  jclass wCls = env->GetObjectClass(world);
  // 1) World.isAirBlock(BlockPos) / func_175623_d: exactamente lo del JAR.
  jmethodID mAir = MemberMethod(env, wCls, "isAirBlock", "(Lnet/minecraft/util/BlockPos;)Z");
  if (!mAir) { env->ExceptionClear(); mAir = MemberMethod(env, wCls, "func_175623_d", "(Lnet/minecraft/util/BlockPos;)Z"); }
  if (mAir) {
    const jboolean r = env->CallBooleanMethod(world, mAir, bp);
    if (!env->ExceptionCheck()) {
      g_overAirHow = "isAirBlock";
      env->DeleteLocalRef(wCls);
      env->DeleteLocalRef(bp);
      return r != 0;
    }
    env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  // 2) Respaldo por material.
  jmethodID mState = MemberMethod(env, wCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
  if (!mState) { env->ExceptionClear(); mState = MemberMethod(env, wCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;"); }
  jclass stCls = CachedClass(env, "net/minecraft/block/state/IBlockState");
  jmethodID mBlock = stCls ? MemberMethod(env, stCls, "getBlock", "()Lnet/minecraft/block/Block;") : nullptr;
  if (!mBlock) { env->ExceptionClear(); mBlock = stCls ? MemberMethod(env, stCls, "func_177230_c", "()Lnet/minecraft/block/Block;") : nullptr; }
  jclass bCls = CachedClass(env, "net/minecraft/block/Block");
  jmethodID mMat = bCls ? MemberMethod(env, bCls, "getMaterial", "()Lnet/minecraft/block/material/Material;") : nullptr;
  if (!mMat) { env->ExceptionClear(); mMat = bCls ? MemberMethod(env, bCls, "func_149688_o", "()Lnet/minecraft/block/material/Material;") : nullptr; }
  jclass mCls = CachedClass(env, "net/minecraft/block/material/Material");
  jfieldID fAir = mCls ? StaticField(env, mCls, "air", "Lnet/minecraft/block/material/Material;") : nullptr;
  if (!fAir) { env->ExceptionClear(); fAir = mCls ? StaticField(env, mCls, "field_151579_a", "Lnet/minecraft/block/material/Material;") : nullptr; }
  bool air = false;
  if (mState && mBlock && mMat && fAir) {
    jobject state = env->CallObjectMethod(world, mState, bp);
    if (state && !env->ExceptionCheck()) {
      jobject blk = env->CallObjectMethod(state, mBlock);
      if (blk && !env->ExceptionCheck()) {
        jobject mat = env->CallObjectMethod(blk, mMat);
        if (mat && !env->ExceptionCheck()) {
          jobject airMat = env->GetStaticObjectField(mCls, fAir);
          if (airMat && !env->ExceptionCheck()) {
            air = env->IsSameObject(mat, airMat) != 0;
            g_overAirHow = "material";
            env->DeleteLocalRef(airMat);
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(mat);
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(blk);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(state);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(wCls);
  env->DeleteLocalRef(bp);
  return air;
}

bool IsOverAir(float ahead) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  double px, py, pz;
  float yaw, pitch;
  if (!GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return false; }
  // Misma formula que el JAR: MathHelper.floor(y - 1.0).
  const int by = (int)floor(py - 1.0);
  bool air = CellIsAir(env, world, (int)floor(px), by, (int)floor(pz));
  if (!air && ahead > 0.0f) {
    double mx = 0.0, my = 0.0, mz = 0.0;
    if (GetMotion(mx, my, mz)) {
      const double sp = sqrt(mx * mx + mz * mz);
      if (sp > 0.03) {
        air = CellIsAir(env, world, (int)floor(px + mx / sp * (double)ahead), by,
                        (int)floor(pz + mz / sp * (double)ahead));
      }
    }
  }
  env->DeleteLocalRef(world);
  return air;
}

// ---------------------------------------------------------------------------
// SNAPSHOT DE INVENTARIO / MUNDO / PAQUETES DE ESTADO (spec JAR player)
// ---------------------------------------------------------------------------
static std::string LowerStr(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}
static std::string JStr(JNIEnv* env, jstring js) {
  if (!js) return {};
  const char* p = env->GetStringUTFChars(js, nullptr);
  std::string s = p ? p : "";
  if (p) env->ReleaseStringUTFChars(js, p);
  return s;
}
// mainInventory (MCP) / field_70462_a (SRG+obf "a"?). El llamante libera.
static jobjectArray HotbarArray(JNIEnv* env, jobject inv) {
  jclass invCls = env->GetObjectClass(inv);
  jfieldID fMain = MemberField(env, invCls, "mainInventory", "[Lnet/minecraft/item/ItemStack;");
  if (!fMain) { env->ExceptionClear(); fMain = MemberField(env, invCls, "field_70462_a", "[Lnet/minecraft/item/ItemStack;"); }
  jobjectArray arr = nullptr;
  if (fMain) {
    arr = (jobjectArray)env->GetObjectField(inv, fMain);
    if (env->ExceptionCheck()) { env->ExceptionClear(); arr = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(invCls);
  return arr;
}
static jobject InvObj(JNIEnv* env, jobject player) {
  jclass pCls = env->GetObjectClass(player);
  jfieldID fInv = MemberField(env, pCls, "inventory", "Lnet/minecraft/entity/player/InventoryPlayer;");
  if (!fInv) { env->ExceptionClear(); fInv = MemberField(env, pCls, "bi", "Lwm;"); }
  jobject inv = nullptr;
  if (fInv) {
    inv = env->GetObjectField(player, fInv);
    if (env->ExceptionCheck()) { env->ExceptionClear(); inv = nullptr; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  return inv;
}
// Enteros de ItemStack con triple fallback (MCP / SRG / obf).
static int StackInt(JNIEnv* env, jobject stack, const char* mcp, const char* srg, const char* obf) {
  jclass sCls = env->GetObjectClass(stack);
  jfieldID f = MemberField(env, sCls, mcp, "I");
  if (!f) { env->ExceptionClear(); f = MemberField(env, sCls, srg, "I"); }
  if (!f && obf) { env->ExceptionClear(); f = MemberField(env, sCls, obf, "I"); }
  int v = 0;
  if (f) {
    v = env->GetIntField(stack, f);
    if (env->ExceptionCheck()) { env->ExceptionClear(); v = 0; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(sCls);
  return v;
}
static void FillItemInfo(JNIEnv* env, jobject stack, ItemInfo& out) {
  out = ItemInfo{};
  if (!stack) return;
  out.empty = false;
  out.stackSize = StackInt(env, stack, "stackSize", "field_77994_a", "e");
  out.damage = StackInt(env, stack, "itemDamage", "field_77991_e", "f");
  jobject item = StackItem(env, stack);
  if (!item) return;
  // maxDamage via Item.
  {
    jclass iCls = env->GetObjectClass(item);
    jmethodID m = MemberMethod(env, iCls, "getMaxDamage", "()I");
    if (!m) { env->ExceptionClear(); m = MemberMethod(env, iCls, "func_77958_k", "()I"); }
    if (m) {
      out.maxDamage = env->CallIntMethod(item, m);
      if (env->ExceptionCheck()) { env->ExceptionClear(); out.maxDamage = 0; }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(iCls);
  }
  // useAction ("eat","drink","block","bow","none") via EnumAction.toString.
  {
    jclass iCls = env->GetObjectClass(item);
    jmethodID m = MemberMethod(env, iCls, "getItemUseAction",
        "(Lnet/minecraft/item/ItemStack;)Lnet/minecraft/item/EnumAction;");
    if (!m) { env->ExceptionClear(); m = MemberMethod(env, iCls, "func_77661_b",
        "(Lnet/minecraft/item/ItemStack;)Lnet/minecraft/item/EnumAction;"); }
    if (m) {
      jobject act = env->CallObjectMethod(item, m, stack);
      if (act && !env->ExceptionCheck()) {
        jclass aCls = env->GetObjectClass(act);
        jmethodID mTo = MemberMethod(env, aCls, "toString", "()Ljava/lang/String;");
        if (!mTo) { env->ExceptionClear(); mTo = MemberMethod(env, aCls, "func_77629_a", "()Ljava/lang/String;"); }
        if (!mTo) { env->ExceptionClear(); mTo = MemberMethod(env, aCls, "name", "()Ljava/lang/String;"); }
        if (mTo) {
          jstring js = (jstring)env->CallObjectMethod(act, mTo);
          if (js && !env->ExceptionCheck()) out.useAction = LowerStr(JStr(env, js));
          else env->ExceptionClear();
          if (js) env->DeleteLocalRef(js);
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(aCls);
        env->DeleteLocalRef(act);
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(iCls);
  }
  // Nombre (ItemStack.getUnlocalizedName).
  {
    jclass sCls = env->GetObjectClass(stack);
    jmethodID m = MemberMethod(env, sCls, "getUnlocalizedName", "()Ljava/lang/String;");
    if (!m) { env->ExceptionClear(); m = MemberMethod(env, sCls, "func_77977_d", "()Ljava/lang/String;"); }
    if (m) {
      jstring js = (jstring)env->CallObjectMethod(stack, m);
      if (js && !env->ExceptionCheck()) out.name = LowerStr(JStr(env, js));
      else env->ExceptionClear();
      if (js) env->DeleteLocalRef(js);
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(sCls);
  }
  out.isBlock = IsInstance(env, item, "net/minecraft/item/ItemBlock");
  out.isSword = IsInstance(env, item, "net/minecraft/item/ItemSword");
  out.isAxe = IsInstance(env, item, "net/minecraft/item/ItemAxe");
  {
    jclass iCls = env->GetObjectClass(item);
    jmethodID mId = StaticMethod(env, iCls, "getIdFromItem",
                                 "(Lnet/minecraft/item/Item;)I");
    if (!mId) {
      env->ExceptionClear();
      mId = StaticMethod(env, iCls, "func_150891_b", "(Lnet/minecraft/item/Item;)I");
    }
    if (mId) {
      out.itemId = env->CallStaticIntMethod(iCls, mId, item);
      if (env->ExceptionCheck()) { env->ExceptionClear(); out.itemId = 0; }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(iCls);
  }
  {
    std::vector<std::pair<int, int>> enchs;
    StackEnchants(env, stack, enchs);
    for (const auto& e : enchs) {
      if (e.first == 16 && e.second > out.enchSharp) out.enchSharp = e.second;
      if (e.first == 19 && e.second > out.enchKnockback) out.enchKnockback = e.second;
      if (e.first == 20 && e.second > out.enchFireAspect) out.enchFireAspect = e.second;
    }
  }
  out.isTool = IsInstance(env, item, "net/minecraft/item/ItemTool") ||
               IsInstance(env, item, "net/minecraft/item/ItemShears") ||
               IsInstance(env, item, "net/minecraft/item/ItemHoe") ||
               IsInstance(env, item, "net/minecraft/item/ItemPickaxe") ||
               IsInstance(env, item, "net/minecraft/item/ItemAxe") ||
               IsInstance(env, item, "net/minecraft/item/ItemSpade");
  out.isFood = IsInstance(env, item, "net/minecraft/item/ItemFood") ||
               IsInstance(env, item, "net/minecraft/item/ItemAppleGold") ||
               out.useAction == "eat" || out.useAction == "drink";
  out.isBow = IsInstance(env, item, "net/minecraft/item/ItemBow") || out.useAction == "bow";
  out.isRod = IsInstance(env, item, "net/minecraft/item/ItemFishingRod") ||
              out.name.find("fishingrod") != std::string::npos ||
              out.name.find("fishing_rod") != std::string::npos;
  out.isPotion = IsInstance(env, item, "net/minecraft/item/ItemPotion") ||
                 out.name.find("potion") != std::string::npos;
  out.isSkull = IsInstance(env, item, "net/minecraft/item/ItemSkull") ||
                out.name.find("skull") != std::string::npos;
  out.splash = out.isPotion && ((out.damage & 16384) != 0);
  env->DeleteLocalRef(item);
}

bool GetHotbarItem(int slot, ItemInfo& out) {
  out = ItemInfo{};
  if (!g_resolved || slot < 0 || slot > 8) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject inv = InvObj(env, player);
  bool ok = false;
  if (inv) {
    jobjectArray arr = HotbarArray(env, inv);
    if (arr && env->GetArrayLength(arr) > slot) {
      jobject stack = env->GetObjectArrayElement(arr, slot);
      if (stack && !env->ExceptionCheck()) {
        FillItemInfo(env, stack, out);
        ok = !out.empty;
        env->DeleteLocalRef(stack);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(arr);
    }
    env->DeleteLocalRef(inv);
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool GetMainInvItem(int slot, ItemInfo& out) {
  out = ItemInfo{};
  if (!g_resolved || slot < 9 || slot > 35) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject inv = InvObj(env, player);
  bool ok = false;
  if (inv) {
    jobjectArray arr = HotbarArray(env, inv);
    if (arr && env->GetArrayLength(arr) > slot) {
      jobject stack = env->GetObjectArrayElement(arr, slot);
      if (stack && !env->ExceptionCheck()) {
        FillItemInfo(env, stack, out);
        ok = !out.empty;
        env->DeleteLocalRef(stack);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(arr);
    }
    env->DeleteLocalRef(inv);
  }
  env->DeleteLocalRef(player);
  return ok;
}

bool GetHeldItem(ItemInfo& out) {
  out = ItemInfo{};
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jobject stack = EquippedStack(env, player);
  bool ok = false;
  if (stack) {
    FillItemInfo(env, stack, out);
    ok = !out.empty;
    env->DeleteLocalRef(stack);
  }
  env->DeleteLocalRef(player);
  return ok;
}

// objectMouseOver tipo BLOCK -> BlockPos + sideHit. El llamante libera facing.
static bool MopBlock(JNIEnv* env, int& bx, int& by, int& bz, jobject& facing) {
  facing = nullptr;
  if (!g_fObjectMouseOver) return false;
  jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mop) { env->ExceptionClear(); return false; }
  bool ok = false;
  jclass mCls = env->GetObjectClass(mop);
  jfieldID fType = MemberField(env, mCls, "typeOfHit",
      "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
  if (!fType) { env->ExceptionClear(); fType = MemberField(env, mCls, "field_72313_a",
      "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;"); }
  if (fType) {
    jobject type = env->GetObjectField(mop, fType);
    if (type && !env->ExceptionCheck()) {
      jclass tCls = env->GetObjectClass(type);
      jmethodID mName = MemberMethod(env, tCls, "name", "()Ljava/lang/String;");
      std::string tn;
      if (mName) {
        jstring js = (jstring)env->CallObjectMethod(type, mName);
        if (js && !env->ExceptionCheck()) tn = JStr(env, js);
        else env->ExceptionClear();
        if (js) env->DeleteLocalRef(js);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(tCls);
      env->DeleteLocalRef(type);
      if (tn == "BLOCK") {
        jfieldID fPos = MemberField(env, mCls, "blockPos", "Lnet/minecraft/util/BlockPos;");
        if (!fPos) { env->ExceptionClear(); fPos = MemberField(env, mCls, "field_178782_b", "Lnet/minecraft/util/BlockPos;"); }
        jfieldID fSide = MemberField(env, mCls, "sideHit", "Lnet/minecraft/util/EnumFacing;");
        if (!fSide) { env->ExceptionClear(); fSide = MemberField(env, mCls, "field_178783_e", "Lnet/minecraft/util/EnumFacing;"); }
        if (fPos && fSide) {
          jobject bp = env->GetObjectField(mop, fPos);
          jobject sd = env->GetObjectField(mop, fSide);
          if (bp && sd && !env->ExceptionCheck()) {
            jclass bpCls = env->GetObjectClass(bp);
            jmethodID mX = MemberMethod(env, bpCls, "getX", "()I");
            jmethodID mY = MemberMethod(env, bpCls, "getY", "()I");
            jmethodID mZ = MemberMethod(env, bpCls, "getZ", "()I");
            if (!mX || !mY || !mZ) {
              env->ExceptionClear();
              mX = MemberMethod(env, bpCls, "func_177958_n", "()I");
              mY = MemberMethod(env, bpCls, "func_177956_o", "()I");
              mZ = MemberMethod(env, bpCls, "func_177952_p", "()I");
            }
            if (mX && mY && mZ) {
              bx = env->CallIntMethod(bp, mX);
              by = env->CallIntMethod(bp, mY);
              bz = env->CallIntMethod(bp, mZ);
              if (!env->ExceptionCheck()) {
                facing = sd; // se transfiere al llamante
                sd = nullptr;
                ok = true;
              } else {
                env->ExceptionClear();
              }
            } else {
              env->ExceptionClear();
            }
            env->DeleteLocalRef(bpCls);
          } else {
            env->ExceptionClear();
          }
          if (bp) env->DeleteLocalRef(bp);
          if (sd) env->DeleteLocalRef(sd);
        } else {
          if (!fPos || !fSide) env->ExceptionClear();
        }
      }
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mCls);
  env->DeleteLocalRef(mop);
  return ok;
}
// Nombre del bloque en (x,y,z) via world.getBlockState (fail-open: "").
static std::string WorldBlockName(JNIEnv* env, int x, int y, int z) {
  std::string name;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  if (env->ExceptionCheck() || !world) { env->ExceptionClear(); return name; }
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  jclass wCls = env->GetObjectClass(world);
  jmethodID mState = MemberMethod(env, wCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
  if (!mState) { env->ExceptionClear(); mState = MemberMethod(env, wCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;"); }
  if (posCtor && mState) {
    jobject bp = env->NewObject(posCls, posCtor, (jint)x, (jint)y, (jint)z);
    if (bp && !env->ExceptionCheck()) {
      jobject state = env->CallObjectMethod(world, mState, bp);
      if (state && !env->ExceptionCheck()) {
        jclass stCls = env->GetObjectClass(state);
        jmethodID mBlock = MemberMethod(env, stCls, "getBlock", "()Lnet/minecraft/block/Block;");
        if (!mBlock) { env->ExceptionClear(); mBlock = MemberMethod(env, stCls, "func_177230_c", "()Lnet/minecraft/block/Block;"); }
        if (mBlock) {
          jobject blk = env->CallObjectMethod(state, mBlock);
          if (blk && !env->ExceptionCheck()) {
            jclass bCls = env->GetObjectClass(blk);
            jmethodID mName = MemberMethod(env, bCls, "getUnlocalizedName", "()Ljava/lang/String;");
            if (!mName) { env->ExceptionClear(); mName = MemberMethod(env, bCls, "func_149732_f", "()Ljava/lang/String;"); }
            if (mName) {
              jstring js = (jstring)env->CallObjectMethod(blk, mName);
              if (js && !env->ExceptionCheck()) name = LowerStr(JStr(env, js));
              else env->ExceptionClear();
              if (js) env->DeleteLocalRef(js);
            } else {
              env->ExceptionClear();
            }
            env->DeleteLocalRef(bCls);
            env->DeleteLocalRef(blk);
          } else {
            env->ExceptionClear();
          }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(stCls);
        env->DeleteLocalRef(state);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(bp);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(wCls);
  env->DeleteLocalRef(world);
  return name;
}

bool GetTargetBlock(int& x, int& y, int& z, std::string& name, bool& isBlock) {
  x = y = z = 0; name.clear(); isBlock = false;
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  // Lectura en dos fases para distinguir "mira al aire" de "sin lectura":
  // 1) tipo de la mira (haya o no bloque), 2) pos+nombre solo si es bloque.
  if (!g_fObjectMouseOver) return false;
  jobject mop = env->GetObjectField(g_minecraft, g_fObjectMouseOver);
  if (env->ExceptionCheck() || !mop) { env->ExceptionClear(); return false; }
  bool read = false;
  jclass mCls = env->GetObjectClass(mop);
  jfieldID fType = MemberField(env, mCls, "typeOfHit",
      "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;");
  if (!fType) { env->ExceptionClear(); fType = MemberField(env, mCls, "field_72313_a",
      "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;"); }
  if (fType) {
    jobject type = env->GetObjectField(mop, fType);
    if (type && !env->ExceptionCheck()) {
      jclass tCls = env->GetObjectClass(type);
      jmethodID mName = MemberMethod(env, tCls, "name", "()Ljava/lang/String;");
      if (mName) {
        jstring js = (jstring)env->CallObjectMethod(type, mName);
        if (js && !env->ExceptionCheck()) {
          read = true;
          isBlock = (JStr(env, js) == "BLOCK");
        } else {
          env->ExceptionClear();
        }
        if (js) env->DeleteLocalRef(js);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(tCls);
      env->DeleteLocalRef(type);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  if (read && isBlock) {
    jobject facing = nullptr;
    // Relee pos+side con el lector existente (consume su propio frame).
    int bx, by, bz;
    // MopBlock re-abre la mira; inline rapido aqui:
    jfieldID fPos = MemberField(env, mCls, "blockPos", "Lnet/minecraft/util/BlockPos;");
    if (!fPos) { env->ExceptionClear(); fPos = MemberField(env, mCls, "field_178782_b", "Lnet/minecraft/util/BlockPos;"); }
    if (fPos) {
      jobject bp = env->GetObjectField(mop, fPos);
      if (bp && !env->ExceptionCheck()) {
        jclass bpCls = env->GetObjectClass(bp);
        jmethodID mX = MemberMethod(env, bpCls, "getX", "()I");
        jmethodID mY = MemberMethod(env, bpCls, "getY", "()I");
        jmethodID mZ = MemberMethod(env, bpCls, "getZ", "()I");
        if (!mX || !mY || !mZ) {
          env->ExceptionClear();
          mX = MemberMethod(env, bpCls, "func_177958_n", "()I");
          mY = MemberMethod(env, bpCls, "func_177956_o", "()I");
          mZ = MemberMethod(env, bpCls, "func_177952_p", "()I");
        }
        if (mX && mY && mZ) {
          bx = env->CallIntMethod(bp, mX);
          by = env->CallIntMethod(bp, mY);
          bz = env->CallIntMethod(bp, mZ);
          if (!env->ExceptionCheck()) {
            x = bx; y = by; z = bz;
            name = WorldBlockName(env, x, y, z);
          } else {
            env->ExceptionClear();
          }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(bpCls);
        env->DeleteLocalRef(bp);
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
    (void)facing;
  }
  env->DeleteLocalRef(mCls);
  env->DeleteLocalRef(mop);
  return read;
}

float GetToolScoreVs(int slot) {
  if (!g_resolved || slot < 0 || slot > 8) return -1.0f;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return -1.0f;
  LocalFrame frame(env, 128);
  if (!frame.ok) return -1.0f;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return -1.0f; }
  float score = -1.0f;
  jobject inv = InvObj(env, player);
  if (inv) {
    jobjectArray arr = HotbarArray(env, inv);
    if (arr && env->GetArrayLength(arr) > slot) {
      jobject stack = env->GetObjectArrayElement(arr, slot);
      if (stack && !env->ExceptionCheck()) {
        jobject item = StackItem(env, stack);
        if (item) {
          int bx, by, bz; jobject facing = nullptr;
          if (MopBlock(env, bx, by, bz, facing)) {
            std::string bn = WorldBlockName(env, bx, by, bz);
            if (!bn.empty() || true) {
              // Bloque para getStrVsBlock: world.getBlockState(pos).getBlock().
              jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
              if (world && !env->ExceptionCheck()) {
                jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
                jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
                jclass wCls = env->GetObjectClass(world);
                jmethodID mState = MemberMethod(env, wCls, "getBlockState", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;");
                if (!mState) { env->ExceptionClear(); mState = MemberMethod(env, wCls, "func_180495_p", "(Lnet/minecraft/util/BlockPos;)Lnet/minecraft/block/state/IBlockState;"); }
                if (posCtor && mState) {
                  jobject bp = env->NewObject(posCls, posCtor, (jint)bx, (jint)by, (jint)bz);
                  if (bp && !env->ExceptionCheck()) {
                    jobject state = env->CallObjectMethod(world, mState, bp);
                    if (state && !env->ExceptionCheck()) {
                      jclass stCls = env->GetObjectClass(state);
                      jmethodID mBlock = MemberMethod(env, stCls, "getBlock", "()Lnet/minecraft/block/Block;");
                      if (!mBlock) { env->ExceptionClear(); mBlock = MemberMethod(env, stCls, "func_177230_c", "()Lnet/minecraft/block/Block;"); }
                      if (mBlock) {
                        jobject blk = env->CallObjectMethod(state, mBlock);
                        if (blk && !env->ExceptionCheck()) {
                          jclass iCls = env->GetObjectClass(item);
                          jmethodID mStr = MemberMethod(env, iCls, "getStrVsBlock",
                              "(Lnet/minecraft/item/ItemStack;Lnet/minecraft/block/Block;)F");
                          if (!mStr) { env->ExceptionClear(); mStr = MemberMethod(env, iCls, "func_77660_a",
                              "(Lnet/minecraft/item/ItemStack;Lnet/minecraft/block/Block;)F"); }
                          if (mStr) {
                            score = env->CallFloatMethod(item, mStr, stack, blk);
                            if (env->ExceptionCheck()) { env->ExceptionClear(); score = -1.0f; }
                          } else {
                            env->ExceptionClear();
                          }
                          env->DeleteLocalRef(iCls);
                          env->DeleteLocalRef(blk);
                        } else {
                          env->ExceptionClear();
                        }
                      } else {
                        env->ExceptionClear();
                      }
                      env->DeleteLocalRef(stCls);
                      env->DeleteLocalRef(state);
                    } else {
                      env->ExceptionClear();
                    }
                    env->DeleteLocalRef(bp);
                  } else {
                    env->ExceptionClear();
                  }
                } else {
                  env->ExceptionClear();
                }
                env->DeleteLocalRef(wCls);
                env->DeleteLocalRef(world);
              } else {
                env->ExceptionClear();
              }
            }
            if (facing) env->DeleteLocalRef(facing);
          }
          env->DeleteLocalRef(item);
        }
        env->DeleteLocalRef(stack);
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(arr);
    }
    env->DeleteLocalRef(inv);
  }
  env->DeleteLocalRef(player);
  return score;
}

int GetBestToolSlot(float minDurabilityPct) {
  if (!g_resolved) return -1;
  int best = -1; float bestScore = 1.0f; // base JAR: 1.0F
  for (int i = 0; i < 9; ++i) {
    ItemInfo info;
    if (!GetHotbarItem(i, info) || info.empty) continue;
    if (!info.isTool && !info.isSword) continue;
    if (info.maxDamage > 0) {
      const float left = 100.0f * (float)(info.maxDamage - info.damage) / (float)info.maxDamage;
      if (left < minDurabilityPct) continue; // veto JAR por durabilidad
    }
    const float sc = GetToolScoreVs(i);
    if (sc > bestScore) { bestScore = sc; best = i; }
  }
  return best;
}

bool FindBedNear(float range, double& x, double& y, double& z) {
  x = y = z = 0;
  if (!g_resolved || range <= 0) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  double px, py, pz; float yaw, pitch;
  if (!GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  const int r = (int)ceil(range);
  double best = (double)range * range; bool found = false;
  for (int dx = -r; dx <= r && range > 0; ++dx)
    for (int dy = -r; dy <= r; ++dy)
      for (int dz = -r; dz <= r; ++dz) {
        std::string n = WorldBlockName(env, (int)floor(px) + dx, (int)floor(py) + dy, (int)floor(pz) + dz);
        if (n.find("bed") == std::string::npos) continue;
        const double d2 = (double)(dx * dx + dy * dy + dz * dz);
        if (d2 <= best) {
          best = d2; found = true;
          x = floor(px) + dx + 0.5; y = floor(py) + dy; z = floor(pz) + dz + 0.5;
        }
      }
  return found;
}

bool ClickTargetBlock() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  int bx, by, bz; jobject facing = nullptr;
  if (!MopBlock(env, bx, by, bz, facing)) return false;
  bool ok = false;
  jobject pc = PlayerControllerObj(env);
  if (pc && facing) {
    jclass pcCls = env->GetObjectClass(pc);
    jmethodID m = MemberMethod(env, pcCls, "clickBlock",
        "(Lnet/minecraft/util/BlockPos;Lnet/minecraft/util/EnumFacing;)Z");
    if (!m) { env->ExceptionClear(); m = MemberMethod(env, pcCls, "func_180511_b",
        "(Lnet/minecraft/util/BlockPos;Lnet/minecraft/util/EnumFacing;)Z"); }
    if (m) {
      jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
      jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
      if (posCtor) {
        jobject bp = env->NewObject(posCls, posCtor, (jint)bx, (jint)by, (jint)bz);
        if (bp && !env->ExceptionCheck()) {
          env->CallBooleanMethod(pc, m, bp, facing);
          ok = !env->ExceptionCheck();
          if (!ok) env->ExceptionClear();
          env->DeleteLocalRef(bp);
        } else {
          env->ExceptionClear();
        }
      }
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pcCls);
    env->DeleteLocalRef(pc);
  }
  if (facing) env->DeleteLocalRef(facing);
  return ok;
}

// Coloca un bloque en la celda (x,y,z) usando el pipeline REAL de clic del
// juego: PlayerControllerMP.onPlayerRightClick(player, world, stack, vecino,
// cara, hitVec). El ItemBlock en mano decide si la celda es reemplazable y si
// el vecino sirve de apoyo, igual que en un clic normal. No valida la mira
// vanilla: el llamante (Block In) ya oriento al jugador, y esta es la via que
// usa el JAR para colocar desde su "PlacementFrame" sin depender del raycast.
//
// Se prueban las 6 caras en un orden natural (apoyar sobre el bloque de abajo,
// luego paredes laterales, y por ultimo colgar de un techo) y se devuelve true
// en cuanto el juego acepta la colocacion.
bool PlaceBlockAt(int x, int y, int z) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 320);
  if (!frame.ok) return false;
  jobject world = env->GetObjectField(g_minecraft, g_fTheWorld);
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !world || !player) {
    env->ExceptionClear();
    if (player) env->DeleteLocalRef(player);
    if (world) env->DeleteLocalRef(world);
    return false;
  }

  // Solo tiene sentido colocar en una celda vacia: si ya es solida no se toca
  // (y se evita abrir la GUI de un vecino interactivo sin necesidad).
  if (!CellIsAir(env, world, x, y, z)) {
    env->DeleteLocalRef(player);
    env->DeleteLocalRef(world);
    return false;
  }

  jobject pc = PlayerControllerObj(env);
  jobject stack = EquippedStack(env, player);
  jclass pcCls = pc ? env->GetObjectClass(pc) : nullptr;
  static const char* kUseSig =
      "(Lnet/minecraft/entity/player/EntityPlayer;Lnet/minecraft/world/World;"
      "Lnet/minecraft/item/ItemStack;Lnet/minecraft/util/BlockPos;"
      "Lnet/minecraft/util/EnumFacing;Lnet/minecraft/util/Vec3;)Z";
  jmethodID mUse = pcCls ? MemberMethod(env, pcCls, "onPlayerRightClick", kUseSig) : nullptr;
  if (pcCls && !mUse) {
    env->ExceptionClear();
    mUse = MemberMethod(env, pcCls, "func_178890_a", kUseSig);
  }
  jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
  jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
  jclass faceCls = CachedClass(env, "net/minecraft/util/EnumFacing");
  jclass vecCls = CachedClass(env, "net/minecraft/util/Vec3");
  jmethodID vecCtor = vecCls ? MemberMethod(env, vecCls, "<init>", "(DDD)V") : nullptr;
  // getFront(int): 0=DOWN 1=UP 2=NORTH 3=SOUTH 4=WEST 5=EAST. Evita depender de
  // los nombres de los campos estaticos (que en ofuscado no resuelven).
  jmethodID mFront = faceCls ? StaticMethod(env, faceCls, "getFront",
      "(I)Lnet/minecraft/util/EnumFacing;") : nullptr;
  if (faceCls && !mFront) {
    env->ExceptionClear();
    mFront = StaticMethod(env, faceCls, "func_82600_a",
        "(I)Lnet/minecraft/util/EnumFacing;");
  }

  bool ok = false;
  if (pc && stack && mUse && posCtor && vecCtor && mFront && !env->ExceptionCheck()) {
    // Un clic del juego sobre una celda: pos = bloque clicado, front = cara,
    // hit = punto de impacto. ItemBlock.onItemUse NO desplaza la posicion si el
    // bloque clicado es reemplazable, asi que pasar la propia celda destino
    // coloca ahi sin exigir apoyo (necesario para el techo del JAR).
    auto tryClick = [&](int cx, int cy, int cz, int front) -> bool {
      jobject facing = env->CallStaticObjectMethod(faceCls, mFront, (jint)front);
      if (!facing || env->ExceptionCheck()) {
        env->ExceptionClear();
        if (facing) env->DeleteLocalRef(facing);
        return false;
      }
      jobject bp = env->NewObject(posCls, posCtor, (jint)cx, (jint)cy, (jint)cz);
      if (!bp || env->ExceptionCheck()) {
        env->ExceptionClear();
        if (bp) env->DeleteLocalRef(bp);
        env->DeleteLocalRef(facing);
        return false;
      }
      jobject hit = env->NewObject(vecCls, vecCtor,
          (double)cx + 0.5, (double)cy + 0.5, (double)cz + 0.5);
      bool placed = false;
      if (hit && !env->ExceptionCheck()) {
        const jboolean r = env->CallBooleanMethod(pc, mUse, player, world, stack, bp, facing, hit);
        placed = (r != 0) && !env->ExceptionCheck();
        if (env->ExceptionCheck()) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      if (hit) env->DeleteLocalRef(hit);
      env->DeleteLocalRef(bp);
      env->DeleteLocalRef(facing);
      return placed;
    };

    // 1) Directo en la celda destino (aire reemplazable): no necesita apoyo.
    ok = tryClick(x, y, z, 1);

    // 2) Fallback: clic contra un vecino solido (colocacion clasica). offset =
    // posicion del VECINO respecto a la celda; front = cara que mira a la celda.
    static const struct { int ox, oy, oz, front; } kFaces[] = {
      {  0, -1,  0, 1 },  // vecino debajo -> cara UP
      {  1,  0,  0, 4 },  // vecino al este -> cara WEST
      { -1,  0,  0, 5 },  // vecino al oeste -> cara EAST
      {  0,  0,  1, 2 },  // vecino al sur -> cara NORTH
      {  0,  0, -1, 3 },  // vecino al norte -> cara SOUTH
      {  0,  1,  0, 0 },  // vecino encima -> cara DOWN
    };
    for (int i = 0; i < 6 && !ok; ++i) {
      const int nx = x + kFaces[i].ox;
      const int ny = y + kFaces[i].oy;
      const int nz = z + kFaces[i].oz;
      if (CellIsAir(env, world, nx, ny, nz)) continue;  // el vecino debe ser solido
      ok = tryClick(nx, ny, nz, kFaces[i].front);
    }
  } else {
    env->ExceptionClear();
  }

  if (stack) env->DeleteLocalRef(stack);
  if (pcCls) env->DeleteLocalRef(pcCls);
  if (pc) env->DeleteLocalRef(pc);
  env->DeleteLocalRef(player);
  env->DeleteLocalRef(world);
  return ok;
}

bool GetChestInfo(int& totalSlots, int& firstFilled) {
  totalSlots = 0; firstFilled = -1;
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 128);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass pCls = env->GetObjectClass(player);
  jfieldID fCont = MemberField(env, pCls, "openContainer", "Lnet/minecraft/inventory/Container;");
  if (!fCont) { env->ExceptionClear(); fCont = MemberField(env, pCls, "field_71070_bA", "Lnet/minecraft/inventory/Container;"); }
  bool isChest = false;
  if (fCont) {
    jobject cont = env->GetObjectField(player, fCont);
    if (cont && !env->ExceptionCheck()) {
      isChest = IsInstance(env, cont, "net/minecraft/inventory/ContainerChest");
      if (isChest) {
        jclass cCls = env->GetObjectClass(cont);
        jfieldID fSlots = MemberField(env, cCls, "inventorySlots", "Ljava/util/List;");
        if (!fSlots) { env->ExceptionClear(); fSlots = MemberField(env, cCls, "field_75151_b", "Ljava/util/List;"); }
        if (fSlots) {
          jobject list = env->GetObjectField(cont, fSlots);
          if (list && !env->ExceptionCheck()) {
            jclass lCls = env->GetObjectClass(list);
            jmethodID mSize = MemberMethod(env, lCls, "size", "()I");
            jmethodID mGet = MemberMethod(env, lCls, "get", "(I)Ljava/lang/Object;");
            if (mSize && mGet) {
              totalSlots = env->CallIntMethod(list, mSize);
              if (!env->ExceptionCheck()) {
                for (int i = 0; i < totalSlots; ++i) {
                  jobject slot = env->CallObjectMethod(list, mGet, (jint)i);
                  if (!slot || env->ExceptionCheck()) { env->ExceptionClear(); continue; }
                  jclass sCls = env->GetObjectClass(slot);
                  jmethodID mHas = MemberMethod(env, sCls, "getHasStack", "()Z");
                  if (!mHas) { env->ExceptionClear(); mHas = MemberMethod(env, sCls, "func_75216_d", "()Z"); }
                  bool has = false;
                  if (mHas) {
                    has = env->CallBooleanMethod(slot, mHas) != 0;
                    if (env->ExceptionCheck()) { env->ExceptionClear(); has = false; }
                  } else {
                    env->ExceptionClear();
                  }
                  env->DeleteLocalRef(sCls);
                  env->DeleteLocalRef(slot);
                  if (has) { firstFilled = i; break; }
                }
              } else {
                env->ExceptionClear();
              }
            } else {
              env->ExceptionClear();
            }
            env->DeleteLocalRef(lCls);
            env->DeleteLocalRef(list);
          } else {
            env->ExceptionClear();
          }
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(cCls);
      }
      env->DeleteLocalRef(cont);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(pCls);
  env->DeleteLocalRef(player);
  return isChest;
}

bool CloseCurrentScreen() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jclass mcCls = env->GetObjectClass(g_minecraft);
  jmethodID m = MemberMethod(env, mcCls, "displayGuiScreen", "(Lnet/minecraft/client/gui/GuiScreen;)V");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, mcCls, "func_147108_a", "(Lnet/minecraft/client/gui/GuiScreen;)V"); }
  bool ok = false;
  if (m) {
    env->CallVoidMethod(g_minecraft, m, nullptr);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(mcCls);
  return ok;
}

bool SendRespawnPacket() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jclass stCls = CachedClass(env, "net/minecraft/network/play/client/C16PacketClientStatus$EnumState");
  bool ok = false;
  if (stCls) {
    jfieldID fResp = StaticField(env, stCls, "PERFORM_RESPAWN",
        "Lnet/minecraft/network/play/client/C16PacketClientStatus$EnumState;");
    if (fResp) {
      jobject state = env->GetStaticObjectField(stCls, fResp);
      if (state && !env->ExceptionCheck()) {
        jclass c16 = CachedClass(env, "net/minecraft/network/play/client/C16PacketClientStatus");
        jmethodID ctor = c16 ? MemberMethod(env, c16, "<init>",
            "(Lnet/minecraft/network/play/client/C16PacketClientStatus$EnumState;)V") : nullptr;
        if (ctor) {
          jobject pkt = env->NewObject(c16, ctor, state);
          if (pkt && !env->ExceptionCheck()) ok = SendPacket(env, pkt);
          else env->ExceptionClear();
          if (pkt) env->DeleteLocalRef(pkt);
        } else {
          env->ExceptionClear();
        }
        env->DeleteLocalRef(state);
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
  }
  return ok;
}

bool ClearJumpTicks() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eCls = env->GetObjectClass(player);
  jfieldID f = MemberField(env, eCls, "jumpTicks", "I");
  if (!f) { env->ExceptionClear(); f = MemberField(env, eCls, "field_70773_bE", "I"); }
  bool ok = false;
  if (f) {
    if (env->GetIntField(player, f) > 0) env->SetIntField(player, f, 0);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(eCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool IsLocalDead() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eCls = env->GetObjectClass(player);
  jfieldID f = MemberField(env, eCls, "isDead", "Z");
  if (!f) { env->ExceptionClear(); f = MemberField(env, eCls, "field_70128_L", "Z"); }
  bool dead = false;
  if (f) {
    dead = env->GetBooleanField(player, f) != 0;
    if (env->ExceptionCheck()) { env->ExceptionClear(); dead = false; }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(eCls);
  env->DeleteLocalRef(player);
  return dead;
}

bool GetActivePotionIds(std::vector<int>& ids) {
  ids.clear();
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eCls = env->GetObjectClass(player);
  jmethodID mFx = MemberMethod(env, eCls, "getActivePotionEffects", "()Ljava/util/Collection;");
  if (!mFx) { env->ExceptionClear(); mFx = MemberMethod(env, eCls, "func_70651_bq", "()Ljava/util/Collection;"); }
  bool ok = false;
  if (mFx) {
    jobject col = env->CallObjectMethod(player, mFx);
    if (col && !env->ExceptionCheck()) {
      jclass cCls = env->GetObjectClass(col);
      jmethodID mIt = MemberMethod(env, cCls, "iterator", "()Ljava/util/Iterator;");
      if (mIt) {
        jobject it = env->CallObjectMethod(col, mIt);
        if (it && !env->ExceptionCheck()) {
          jclass itCls = env->GetObjectClass(it);
          jmethodID mHas = MemberMethod(env, itCls, "hasNext", "()Z");
          jmethodID mNext = MemberMethod(env, itCls, "next", "()Ljava/lang/Object;");
          if (mHas && mNext) {
            ok = true;
            while (env->CallBooleanMethod(it, mHas) && !env->ExceptionCheck()) {
              jobject fx = env->CallObjectMethod(it, mNext);
              if (!fx || env->ExceptionCheck()) { env->ExceptionClear(); break; }
              jclass fCls = env->GetObjectClass(fx);
              jmethodID mId = MemberMethod(env, fCls, "getPotionID", "()I");
              if (!mId) { env->ExceptionClear(); mId = MemberMethod(env, fCls, "func_76453_d", "()I"); }
              if (mId) {
                const int id = env->CallIntMethod(fx, mId);
                if (!env->ExceptionCheck()) ids.push_back(id);
                else env->ExceptionClear();
              } else {
                env->ExceptionClear();
              }
              env->DeleteLocalRef(fCls);
              env->DeleteLocalRef(fx);
            }
            if (env->ExceptionCheck()) env->ExceptionClear();
          } else {
            env->ExceptionClear();
          }
          env->DeleteLocalRef(itCls);
          env->DeleteLocalRef(it);
        } else {
          env->ExceptionClear();
        }
      } else {
        env->ExceptionClear();
      }
      env->DeleteLocalRef(cCls);
      env->DeleteLocalRef(col);
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(eCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool ClearPotionEffect(int potionId) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 32);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eCls = env->GetObjectClass(player);
  jmethodID mRem = MemberMethod(env, eCls, "removePotionEffect", "(I)V");
  if (!mRem) { env->ExceptionClear(); mRem = MemberMethod(env, eCls, "func_70618_n", "(I)V"); }
  jmethodID mCli = MemberMethod(env, eCls, "removePotionEffectClient", "(I)V");
  if (!mCli) { env->ExceptionClear(); mCli = MemberMethod(env, eCls, "func_82170_o", "(I)V"); }
  bool ok = false;
  if (mRem) {
    env->CallVoidMethod(player, mRem, (jint)potionId);
    ok = !env->ExceptionCheck();
    if (!ok) env->ExceptionClear();
  } else {
    env->ExceptionClear();
  }
  if (mCli) {
    env->CallVoidMethod(player, mCli, (jint)potionId);
    if (env->ExceptionCheck()) env->ExceptionClear();
    else ok = true;
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(eCls);
  env->DeleteLocalRef(player);
  return ok;
}

bool SendGroundPacket(bool onGround) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  double px, py, pz; float yaw, pitch;
  if (!GetLocalPlayer(px, py, pz, yaw, pitch)) return false;
  jclass c06 = CachedClass(env, "net/minecraft/network/play/client/C03PacketPlayer$C06PacketPlayerPosLook");
  bool ok = false;
  if (c06) {
    jmethodID ctor = MemberMethod(env, c06, "<init>", "(DDDFFZ)V");
    if (ctor && !env->ExceptionCheck()) {
      jobject pkt = env->NewObject(c06, ctor, px, py, pz, yaw, pitch, (jboolean)onGround);
      if (pkt && !env->ExceptionCheck()) ok = SendPacket(env, pkt);
      else env->ExceptionClear();
      if (pkt) env->DeleteLocalRef(pkt);
    } else {
      env->ExceptionClear();
    }
  }
  return ok;
}

bool SendStopDestroy() {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 64);
  if (!frame.ok) return false;
  int bx, by, bz; jobject facing = nullptr;
  if (!MopBlock(env, bx, by, bz, facing)) return false;
  bool ok = false;
  if (facing) {
    jclass aCls = CachedClass(env, "net/minecraft/network/play/client/C07PacketPlayerDigging$Action");
    jfieldID fStop = aCls ? StaticField(env, aCls, "STOP_DESTROY_BLOCK",
        "Lnet/minecraft/network/play/client/C07PacketPlayerDigging$Action;") : nullptr;
    jobject action = (aCls && fStop) ? env->GetStaticObjectField(aCls, fStop) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); action = nullptr; }
    jclass c07 = CachedClass(env, "net/minecraft/network/play/client/C07PacketPlayerDigging");
    jmethodID ctor = (c07 && action) ? MemberMethod(env, c07, "<init>",
        "(Lnet/minecraft/network/play/client/C07PacketPlayerDigging$Action;Lnet/minecraft/util/BlockPos;Lnet/minecraft/util/EnumFacing;)V") : nullptr;
    jclass posCls = CachedClass(env, "net/minecraft/util/BlockPos");
    jmethodID posCtor = posCls ? MemberMethod(env, posCls, "<init>", "(III)V") : nullptr;
    if (ctor && posCtor) {
      jobject bp = env->NewObject(posCls, posCtor, (jint)bx, (jint)by, (jint)bz);
      if (bp && !env->ExceptionCheck()) {
        jobject pkt = env->NewObject(c07, ctor, action, bp, facing);
        if (pkt && !env->ExceptionCheck()) ok = SendPacket(env, pkt);
        else env->ExceptionClear();
        if (pkt) env->DeleteLocalRef(pkt);
        env->DeleteLocalRef(bp);
      } else {
        env->ExceptionClear();
      }
    } else {
      env->ExceptionClear();
    }
    if (action) env->DeleteLocalRef(action);
    env->DeleteLocalRef(facing);
  }
  return ok;
}

static jfieldID BlockDamageField(JNIEnv* env, jobject pc) {
  jclass pcCls = env->GetObjectClass(pc);
  jfieldID f = MemberField(env, pcCls, "curBlockDamageMP", "F");
  if (!f) { env->ExceptionClear(); f = MemberField(env, pcCls, "field_78770_f", "F"); }
  env->DeleteLocalRef(pcCls);
  return f;
}
bool GetBlockDamage(float& dmg) {
  dmg = 0.0f;
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject pc = PlayerControllerObj(env);
  bool ok = false;
  if (pc) {
    jfieldID f = BlockDamageField(env, pc);
    if (f) {
      dmg = env->GetFloatField(pc, f);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pc);
  }
  return ok;
}
bool SetBlockDamage(float dmg) {
  if (!g_resolved) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject pc = PlayerControllerObj(env);
  bool ok = false;
  if (pc) {
    jfieldID f = BlockDamageField(env, pc);
    if (f) {
      env->SetFloatField(pc, f, dmg);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
    env->DeleteLocalRef(pc);
  }
  return ok;
}

bool SendChatMessage(const std::string& text) {
  if (!g_resolved || text.empty()) return false;
  JNIEnv* env = Env();
  if (!env || !g_minecraft) return false;
  LocalFrame frame(env, 16);
  if (!frame.ok) return false;
  jobject player = env->GetObjectField(g_minecraft, g_fThePlayer);
  if (env->ExceptionCheck() || !player) { env->ExceptionClear(); return false; }
  jclass eCls = env->GetObjectClass(player);
  jmethodID m = MemberMethod(env, eCls, "sendChatMessage", "(Ljava/lang/String;)V");
  if (!m) { env->ExceptionClear(); m = MemberMethod(env, eCls, "func_71165_d", "(Ljava/lang/String;)V"); }
  bool ok = false;
  if (m) {
    jstring js = env->NewStringUTF(text.c_str());
    if (js) {
      env->CallVoidMethod(player, m, js);
      ok = !env->ExceptionCheck();
      if (!ok) env->ExceptionClear();
      env->DeleteLocalRef(js);
    }
  } else {
    env->ExceptionClear();
  }
  env->DeleteLocalRef(eCls);
  env->DeleteLocalRef(player);
  return ok;
}

// ===========================================================================
//  MOTOR DE PAQUETES (Modules/PacketEngine)
// ---------------------------------------------------------------------------
// Se define en runtime un ChannelDuplexHandler (CloudClientPacketHandler, clon
// de dev.slinky.client.packet.PacketPipeline) y se instala en el pipeline de
// Netty ANTES de "packet_handler". Cada mensaje entrante/saliente llama a
// classify() y aplica el veredicto (0 pasar/cola, 1 retener, 2 descartar,
// 3 enviar ya). Los hilos del juego solo publican estado en PacketEngine.
//
// Todo falla ABIERTO: si una clase, un campo o el pipeline no resuelven, no se
// toca nada y classify() devuelve 0 (pasar). Nunca puede romper la conexion.
// ===========================================================================

// Bytes de CloudClientPacketHandler.class / CloudClientPacketHandler$Entry.class
// (generados por tools/gen_packet_handler.ps1) incluidos al principio del
// archivo como arrays `static const`, visibles en esta unidad.

// Indice = (int)Packets::Kind.
static jclass g_pktClass[15] = {};
static jobject g_pktHandler = nullptr;
static jclass g_pktEntryClass = nullptr;   // global ref (definida una sola vez)
static jclass g_pktHandlerClass = nullptr; // global ref (definida una sola vez)
static jobject g_pktChannel = nullptr;
static jmethodID g_enumOrdinal = nullptr;
static jclass g_itemClass = nullptr;
static jmethodID g_getIdFromItem = nullptr;

static const char* kPktClassNames[15] = {
  nullptr,
  "net/minecraft/network/play/server/S00PacketKeepAlive",
  "net/minecraft/network/play/server/S06PacketUpdateHealth",
  "net/minecraft/network/play/server/S08PacketPlayerPosLook",
  "net/minecraft/network/play/server/S12PacketEntityVelocity",
  "net/minecraft/network/play/server/S19PacketEntityStatus",
  "net/minecraft/network/play/server/S27PacketExplosion",
  "net/minecraft/network/play/server/S29PacketSoundEffect",
  "net/minecraft/network/play/server/S2APacketParticles",
  "net/minecraft/network/play/client/C00PacketKeepAlive",
  "net/minecraft/network/play/client/C02PacketUseEntity",
  "net/minecraft/network/play/client/C03PacketPlayer",
  "net/minecraft/network/play/client/C07PacketPlayerDigging",
  "net/minecraft/network/play/client/C08PacketPlayerBlockPlacement",
  "net/minecraft/network/play/client/C0BPacketEntityAction",
};

// Campo por nombre MCP, luego SRG, luego descubrimiento por firma.
static jfieldID PktField(JNIEnv* env, jclass cls, const char* a, const char* b,
                         const char* sig) {
  if (!env || !cls) return nullptr;
  jfieldID f = env->GetFieldID(cls, a, sig);
  if (f) return f;
  env->ExceptionClear();
  if (b) {
    f = env->GetFieldID(cls, b, sig);
    if (f) return f;
    env->ExceptionClear();
  }
  f = DiscoverField(env, cls, sig, false);
  if (!f) env->ExceptionClear();
  return f;
}

static int PktEnumOrdinal(JNIEnv* env, jobject e) {
  if (!e) return -1;
  if (!g_enumOrdinal) {
    jclass ec = env->FindClass("java/lang/Enum");
    if (!ec) { env->ExceptionClear(); return -1; }
    g_enumOrdinal = env->GetMethodID(ec, "ordinal", "()I");
    env->DeleteLocalRef(ec);
    if (!g_enumOrdinal) { env->ExceptionClear(); return -1; }
  }
  const int v = (int)env->CallIntMethod(e, g_enumOrdinal);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
  return v;
}

// Item.getIdFromItem(stack.getItem()); -1 si no hay item.
static int PktItemId(JNIEnv* env, jobject stack) {
  if (!stack) return -1;
  jclass sc = env->GetObjectClass(stack);
  jmethodID mGet = sc ? MemberMethod(env, sc, "getItem", "()Lnet/minecraft/item/Item;") : nullptr;
  jobject item = mGet ? env->CallObjectMethod(stack, mGet) : nullptr;
  if (env->ExceptionCheck()) { env->ExceptionClear(); item = nullptr; }
  if (sc) env->DeleteLocalRef(sc);
  if (!item) return -1;
  if (!g_itemClass) g_itemClass = CachedClass(env, "net/minecraft/item/Item");
  if (!g_getIdFromItem && g_itemClass) {
    g_getIdFromItem = StaticMethod(env, g_itemClass, "getIdFromItem",
                                   "(Lnet/minecraft/item/Item;)I");
    if (!g_getIdFromItem) {
      env->ExceptionClear();
      g_getIdFromItem = StaticMethod(env, g_itemClass, "func_151463_a",
                                     "(Lnet/minecraft/item/Item;)I");
    }
    if (!g_getIdFromItem) env->ExceptionClear();
  }
  int id = -1;
  if (g_itemClass && g_getIdFromItem) {
    id = (int)env->CallStaticIntMethod(g_itemClass, g_getIdFromItem, item);
    if (env->ExceptionCheck()) { env->ExceptionClear(); id = -1; }
  }
  env->DeleteLocalRef(item);
  return id;
}

static Packets::Kind PacketKindOf(JNIEnv* env, jobject packet) {
  if (!packet) return Packets::Kind::Unknown;
  for (int i = 1; i < 15; ++i) {
    if (g_pktClass[i] && env->IsInstanceOf(packet, g_pktClass[i])) {
      if (env->ExceptionCheck()) env->ExceptionClear();
      return (Packets::Kind)i;
    }
  }
  if (env->ExceptionCheck()) env->ExceptionClear();
  return Packets::Kind::Unknown;
}

static jint JNICALL NativeClassify(JNIEnv* env, jclass, jobject packet,
                                   jboolean outbound, jlong ageMillis,
                                   jint sequence) {
  if (!packet) return (jint)Packets::Pass;
  Packets::View v;
  v.outbound = (outbound == JNI_TRUE);
  v.ageMs = (long long)ageMillis;
  v.sequence = (int)sequence;
  v.kind = PacketKindOf(env, packet);
  if (env->ExceptionCheck()) env->ExceptionClear();

  jclass cls = env->GetObjectClass(packet);
  if (cls) {
    switch (v.kind) {
      case Packets::Kind::S12: {
        jfieldID f = PktField(env, cls, "entityID", "field_149042_a", "I");
        if (f) v.entityId = (int)env->GetIntField(packet, f);
        break;
      }
      case Packets::Kind::S19: {
        jfieldID f = PktField(env, cls, "entityId", "field_149164_a", "I");
        if (f) v.entityId = (int)env->GetIntField(packet, f);
        break;
      }
      case Packets::Kind::S27: {
        jfieldID fx = PktField(env, cls, "f", "field_149152_f", "F");
        jfieldID fz = PktField(env, cls, "h", "field_149159_h", "F");
        if (fx) v.x = (double)env->GetFloatField(packet, fx);
        if (fz) v.z = (double)env->GetFloatField(packet, fz);
        break;
      }
      case Packets::Kind::C03: {
        jfieldID fm = PktField(env, cls, "moving", "field_149480_h", "Z");
        jfieldID fg = PktField(env, cls, "onGround", "field_149474_g", "Z");
        jfieldID fx = PktField(env, cls, "x", "field_149479_a", "D");
        jfieldID fy = PktField(env, cls, "y", "field_149477_b", "D");
        jfieldID fz = PktField(env, cls, "z", "field_149478_c", "D");
        if (fm) v.moving = env->GetBooleanField(packet, fm) == JNI_TRUE;
        if (fg) v.onGround = env->GetBooleanField(packet, fg) == JNI_TRUE;
        if (fx) v.x = env->GetDoubleField(packet, fx);
        if (fy) v.y = env->GetDoubleField(packet, fy);
        if (fz) v.z = env->GetDoubleField(packet, fz);
        break;
      }
      case Packets::Kind::C07: {
        jfieldID f = PktField(env, cls, "status", "field_149506_a",
            "Lnet/minecraft/network/play/client/C07PacketPlayerDigging$Action;");
        if (f) {
          jobject a = env->GetObjectField(packet, f);
          v.action = PktEnumOrdinal(env, a);
          if (a) env->DeleteLocalRef(a);
        }
        break;
      }
      case Packets::Kind::C08: {
        jmethodID ms = MemberMethod(env, cls, "getStack", "()Lnet/minecraft/item/ItemStack;");
        if (!ms) {
          env->ExceptionClear();
          ms = MemberMethod(env, cls, "func_149561_c", "()Lnet/minecraft/item/ItemStack;");
        }
        jobject stack = ms ? env->CallObjectMethod(packet, ms) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); stack = nullptr; }
        v.itemId = PktItemId(env, stack);
        if (stack) env->DeleteLocalRef(stack);
        break;
      }
      case Packets::Kind::C0B: {
        jfieldID f = PktField(env, cls, "action", "field_149515_b",
            "Lnet/minecraft/network/play/client/C0BPacketEntityAction$Action;");
        if (f) {
          jobject a = env->GetObjectField(packet, f);
          v.action = PktEnumOrdinal(env, a);
          if (a) env->DeleteLocalRef(a);
        }
        break;
      }
      default:
        break;
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
  }

  int verdict = Packets::Classify(v);
  if (env->ExceptionCheck()) { env->ExceptionClear(); return (jint)Packets::Pass; }
  if (verdict < 0 || verdict > 3) verdict = Packets::Pass;
  return (jint)verdict;
}

// Define una clase desde bytes en el ClassLoader del juego (defineClass es
// protected: JNI no aplica control de acceso, por eso se invoca directamente).
static jclass DefineEmbeddedClass(JNIEnv* env, jobject loader, const char* name,
                                  const unsigned char* bytes, jint len) {
  if (!env || !loader || !name || !bytes || len <= 0) return nullptr;
  jclass clCls = env->FindClass("java/lang/ClassLoader");
  if (!clCls) { env->ExceptionClear(); return nullptr; }
  jmethodID mDef = env->GetMethodID(clCls, "defineClass",
                                    "(Ljava/lang/String;[BII)Ljava/lang/Class;");
  jclass result = nullptr;
  jstring jname = nullptr;
  jbyteArray jbytes = nullptr;
  if (mDef) {
    jname = env->NewStringUTF(name);
    jbytes = env->NewByteArray(len);
    if (jname && jbytes) {
      env->SetByteArrayRegion(jbytes, 0, len, (const jbyte*)bytes);
      jobject c = env->CallObjectMethod(loader, mDef, jname, jbytes, (jint)0, len);
      if (!env->ExceptionCheck() && c) result = (jclass)c;
      else env->ExceptionClear();
    } else {
      env->ExceptionClear();
    }
  } else {
    env->ExceptionClear();
  }
  if (jbytes) env->DeleteLocalRef(jbytes);
  if (jname) env->DeleteLocalRef(jname);
  env->DeleteLocalRef(clCls);
  return result;
}

static jobject PktPipeline(JNIEnv* env, jobject chan) {
  if (!chan) return nullptr;
  jclass chanCls = env->GetObjectClass(chan);
  jmethodID mPipe = chanCls ? MemberMethod(env, chanCls, "pipeline",
      "()Lio/netty/channel/ChannelPipeline;") : nullptr;
  if (chanCls) env->DeleteLocalRef(chanCls);
  jobject pipe = mPipe ? env->CallObjectMethod(chan, mPipe) : nullptr;
  if (env->ExceptionCheck()) { env->ExceptionClear(); pipe = nullptr; }
  return pipe;
}

bool EnsurePacketHandler() {
  if (!g_resolved || !g_minecraft) return false;
  JNIEnv* env = Env();
  if (!env) return false;
  LocalFrame frame(env, 200);
  if (!frame.ok) return false;

  // 1. Resolver las clases de paquete (idempotente).
  for (int i = 1; i < 15; ++i) {
    if (!g_pktClass[i] && kPktClassNames[i]) {
      g_pktClass[i] = CachedClass(env, kPktClassNames[i]);
      if (!g_pktClass[i]) env->ExceptionClear();
    }
  }

  // 2. Canal. Si es el mismo ya instrumentado, nada que hacer.
  jobject chan = NetChannel(env);
  if (!chan) return false;
  if (g_pktChannel && env->IsSameObject(chan, g_pktChannel)) {
    env->DeleteLocalRef(chan);
    return true;
  }

  // Canal nuevo: soltar el handler viejo (su canal ya no existe) e instalar.
  if (g_pktChannel) { env->DeleteGlobalRef(g_pktChannel); g_pktChannel = nullptr; }
  if (g_pktHandler) { env->DeleteGlobalRef(g_pktHandler); g_pktHandler = nullptr; }

  jobject loader = GameLoader();
  if (!loader) { env->DeleteLocalRef(chan); return false; }

  // 3. Definir Entry y luego la clase externa UNA SOLA VEZ (defineClass no
  //    admite redefinir el mismo nombre en el mismo loader: un segundo intento
  //    lanzaria LinkageError al reconectar). Los class refs se guardan como
  //    globales y se reutilizan en cada canal.
  if (!g_pktEntryClass) {
    jclass entryCls = DefineEmbeddedClass(env, loader,
        "CloudClientPacketHandler$Entry", kCloudClientPacketHandlerEntry,
        (jint)kCloudClientPacketHandlerEntrySize);
    if (!entryCls) { env->ExceptionClear(); env->DeleteLocalRef(chan); return false; }
    g_pktEntryClass = (jclass)env->NewGlobalRef(entryCls);
    env->DeleteLocalRef(entryCls);
    if (!g_pktEntryClass) { env->DeleteLocalRef(chan); return false; }
  }

  if (!g_pktHandlerClass) {
    jclass outerCls = DefineEmbeddedClass(env, loader, "CloudClientPacketHandler",
        kCloudClientPacketHandler, (jint)kCloudClientPacketHandlerSize);
    if (!outerCls) { env->ExceptionClear(); env->DeleteLocalRef(chan); return false; }

    JNINativeMethod nativeMethods[1];
    nativeMethods[0].name = (char*)"classify";
    nativeMethods[0].signature = (char*)"(Ljava/lang/Object;ZJI)I";
    nativeMethods[0].fnPtr = (void*)&NativeClassify;
    if (env->RegisterNatives(outerCls, nativeMethods, 1) != JNI_OK) {
      env->ExceptionClear();
      env->DeleteLocalRef(outerCls);
      env->DeleteLocalRef(chan);
      return false;
    }
    g_pktHandlerClass = (jclass)env->NewGlobalRef(outerCls);
    env->DeleteLocalRef(outerCls);
    if (!g_pktHandlerClass) { env->DeleteLocalRef(chan); return false; }
  }

  jmethodID ctor = env->GetMethodID(g_pktHandlerClass, "<init>", "()V");
  jobject handler = ctor ? env->NewObject(g_pktHandlerClass, ctor) : nullptr;
  if (env->ExceptionCheck()) { env->ExceptionClear(); handler = nullptr; }
  if (!handler) { env->DeleteLocalRef(chan); return false; }
  g_pktHandler = env->NewGlobalRef(handler);
  env->DeleteLocalRef(handler);

  // 4. Insertar antes del handler vanilla.
  bool installed = false;
  jobject pipe = PktPipeline(env, chan);
  if (pipe) {
    jclass pipeCls = env->GetObjectClass(pipe);
    jstring jname = env->NewStringUTF("cloudclient_packets");
    jmethodID mGet = pipeCls ? MemberMethod(env, pipeCls, "get",
        "(Ljava/lang/String;)Lio/netty/channel/ChannelHandler;") : nullptr;
    jobject existing = (mGet && jname) ? env->CallObjectMethod(pipe, mGet, jname) : nullptr;
    if (env->ExceptionCheck()) { env->ExceptionClear(); existing = nullptr; }
    if (existing) {
      installed = true;  // ya habia uno (p. ej. reenganche)
      env->DeleteLocalRef(existing);
    } else {
      jmethodID mAdd = pipeCls ? MemberMethod(env, pipeCls, "addBefore",
          "(Ljava/lang/String;Ljava/lang/String;Lio/netty/channel/ChannelHandler;)Lio/netty/channel/ChannelPipeline;") : nullptr;
      jstring jbase = env->NewStringUTF("packet_handler");
      if (mAdd && jname && jbase) {
        env->CallObjectMethod(pipe, mAdd, jbase, jname, g_pktHandler);
        installed = !env->ExceptionCheck();
        if (!installed) env->ExceptionClear();
      } else {
        env->ExceptionClear();
      }
      if (jbase) env->DeleteLocalRef(jbase);
    }
    if (jname) env->DeleteLocalRef(jname);
    if (pipeCls) env->DeleteLocalRef(pipeCls);
    env->DeleteLocalRef(pipe);
  }

  if (!installed) {
    if (g_pktHandler) { env->DeleteGlobalRef(g_pktHandler); g_pktHandler = nullptr; }
    env->DeleteLocalRef(chan);
    return false;
  }
  g_pktChannel = env->NewGlobalRef(chan);
  env->DeleteLocalRef(chan);
  return g_pktChannel != nullptr;
}

void RemovePacketHandler() {
  JNIEnv* env = Env();
  if (env && g_pktHandler && g_pktChannel) {
    LocalFrame frame(env, 64);
    if (frame.ok) {
      jobject pipe = PktPipeline(env, g_pktChannel);
      if (pipe) {
        jclass pipeCls = env->GetObjectClass(pipe);
        jmethodID mRemove = pipeCls ? MemberMethod(env, pipeCls, "remove",
            "(Lio/netty/channel/ChannelHandler;)Lio/netty/channel/ChannelPipeline;") : nullptr;
        if (mRemove) {
          env->CallObjectMethod(pipe, mRemove, g_pktHandler);
          if (env->ExceptionCheck()) env->ExceptionClear();
        } else {
          env->ExceptionClear();
        }
        if (pipeCls) env->DeleteLocalRef(pipeCls);
        env->DeleteLocalRef(pipe);
      }
    }
  }
  if (env && g_pktHandler) env->DeleteGlobalRef(g_pktHandler);
  if (env && g_pktChannel) env->DeleteGlobalRef(g_pktChannel);
  g_pktHandler = nullptr;
  g_pktChannel = nullptr;
  Packets::Reset();
}

} // namespace JNI
