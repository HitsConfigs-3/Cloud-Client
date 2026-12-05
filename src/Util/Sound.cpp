#include "Util/Sound.h"

#include <windows.h>
#include <mmsystem.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <vector>

namespace Sound {
namespace {

constexpr int   kSampleRate = 44100;
constexpr float kPi         = 3.14159265358979f;

bool  g_enabled = true;
float g_volume  = 0.75f;

// Un efecto = WAV PCM completo en memoria (cabecera incluida). PlaySound con
// SND_MEMORY exige que el buffer siga vivo hasta que termina, por eso los
// guardamos en un vector estatico que dura todo el proceso.
struct Clip {
  std::vector<uint8_t> wav;
  bool valid = false;
};

std::vector<Clip> g_clips((size_t)Kind::Count);
// Generacion previa de clips: se conserva hasta la SIGUIENTE reconstruccion.
// PlaySound con SND_MEMORY mapea el buffer (no lo copia), asi que liberarlo
// mientras suena seria un use-after-free; con dos generaciones vivas y una
// parada previa el hilo de audio siempre termina antes de que se libere.
std::vector<Clip> g_clipsPrev;

// --- Constructor de WAV ----------------------------------------------------
void WriteWavHeader(std::vector<uint8_t>& out, uint32_t dataBytes) {
  const uint32_t byteRate = (uint32_t)(kSampleRate * 2); // mono, 16-bit
  auto u32 = [&](uint32_t v) {
    out.push_back((uint8_t)(v & 0xFF));
    out.push_back((uint8_t)((v >> 8) & 0xFF));
    out.push_back((uint8_t)((v >> 16) & 0xFF));
    out.push_back((uint8_t)((v >> 24) & 0xFF));
  };
  auto u16 = [&](uint16_t v) {
    out.push_back((uint8_t)(v & 0xFF));
    out.push_back((uint8_t)((v >> 8) & 0xFF));
  };
  out.insert(out.end(), { 'R', 'I', 'F', 'F' });
  u32(36 + dataBytes);
  out.insert(out.end(), { 'W', 'A', 'V', 'E' });
  out.insert(out.end(), { 'f', 'm', 't', ' ' });
  u32(16);
  u16(1);                                   // PCM
  u16(1);                                   // mono
  u32((uint32_t)kSampleRate);
  u32(byteRate);
  u16(2);                                   // block align
  u16(16);                                  // bits
  out.insert(out.end(), { 'd', 'a', 't', 'a' });
  u32(dataBytes);
}

enum class Wave {
  Auto,      // la VOZ que define el pack activo (karacter del pack)
  Sine,      // seno puro
  Soft,      // seno saturado (madera suave)
  Noise,     // ruido blanco (transitorios)
  Square,    // cuadrada (8-bit / arcade)
  Triangle,  // triangular (chiptune suave)
  Saw,       // diente de sierra (brillo)
  FM,        // 2 operadores con indice decreciente (campana / marimba)
  Pluck,     // seno + 2 armonicos con decaimientos escalonados (cuerda/madera)
};

// --- PACKS de sonido --------------------------------------------------------
// Un pack NO es el mismo sonido con otro tono: define la VOZ (forma de onda y
// su sintesis), las escalas de frecuencia / duracion / decaimiento y un
// POST-PROCESO propio (eco espacial, bitcrush de 8 bits, paso-bajo para el
// caracter madera/mecanico). Todo se sintetiza en memoria: sin samples.
constexpr int kPackCount = 8;

int g_pack = 0;

struct PackSpec {
  float freq, dur, decay;    // escalas del pack
  Wave  voice;               // voz por defecto (Wave::Auto la hereda)
  float fmIndex;             // indice de modulacion de la voz FM
  float detune;              // desafinado en cents (chorus de 2 osciladores)
  int   echo;                // repeticiones de eco (0 = seco)
  float echoGain, echoStep;  // ganancia y retardo del eco
  float crude;               // 0 limpio .. 1 bitcrush fuerte
  float lowpass;             // 1 = sin filtro .. < 1 = paso-bajo marcado
};

const PackSpec kPacks[kPackCount] = {
  // 0 · Clasico — madera suave saturada, seco (el diseno original intacto)
  { 1.00f, 1.00f, 1.00f, Wave::Soft,     0.0f,  0.0f, 0, 0.00f, 0.000f, 0.00f, 1.00f },
  // 1 · Cristal — seno puro, agudo, corto y con cola larga (campanita)
  { 1.45f, 0.78f, 1.30f, Wave::Sine,     0.0f,  5.0f, 1, 0.22f, 0.045f, 0.00f, 1.00f },
  // 2 · Profundo — grave, largo y redondo (golpes de madera bajos)
  { 0.62f, 1.35f, 0.60f, Wave::Soft,     0.0f,  0.0f, 0, 0.00f, 0.000f, 0.00f, 0.85f },
  // 3 · Arcade — chip de 8 bits: cuadrada + bitcrush
  { 1.15f, 0.70f, 1.25f, Wave::Square,   0.0f,  4.0f, 0, 0.00f, 0.000f, 0.85f, 1.00f },
  // 4 · Mecanico — tecla mecanica: voz Pluck sorda y corta (paso-bajo fuerte)
  { 0.92f, 0.82f, 1.70f, Wave::Pluck,    0.0f,  0.0f, 0, 0.00f, 0.000f, 0.00f, 0.30f },
  // 5 · Marimba — FM calida con indice bajo y cola de madera
  { 1.05f, 1.00f, 0.85f, Wave::FM,       2.40f, 0.0f, 0, 0.00f, 0.000f, 0.00f, 0.70f },
  // 6 · Espacial — seno con chorus y eco (cola que se apaga sola)
  { 0.92f, 1.10f, 0.80f, Wave::Sine,     0.0f,  9.0f, 3, 0.42f, 0.085f, 0.00f, 1.00f },
  // 7 · Digital — FM agresiva y corta + cuantizacion (blips de interfaz)
  { 1.25f, 0.62f, 1.45f, Wave::FM,       6.50f, 3.0f, 0, 0.00f, 0.000f, 0.45f, 0.88f },
};

// Suma un tono sobre el buffer de floats. La frecuencia puede deslizarse
// (f0 -> f1) para dar el caracter "ascendente/descendente" de los modales.
// Los parametros pasan por el transform del PACK activo y la VOZ decide la
// forma de onda (Wave::Auto = la voz del pack; asi el mismo efecto suena a
// madera, a chip de 8 bits, a campana... segun el pack).
void AddTone(std::vector<float>& buf, float startSec, float durSec, float f0, float f1,
             float amp, float decay, Wave wave = Wave::Auto) {
  const PackSpec& P = kPacks[g_pack];
  if (wave == Wave::Auto) wave = P.voice;
  f0 *= P.freq;
  f1 *= P.freq;
  durSec *= P.dur;
  decay *= P.decay;
  startSec *= P.dur;
  const int start = (int)(startSec * kSampleRate);
  const int count = (int)(durSec * kSampleRate);
  if (count <= 0) return;
  if ((int)buf.size() < start + count) buf.resize((size_t)(start + count), 0.0f);

  const float attack = 0.0016f;              // 1.6 ms: evita el "pop" inicial
  // Chorus del pack: 2 osciladores desafinados +/- detune cents.
  const float det = (P.detune > 0.01f) ? powf(2.0f, P.detune / 1200.0f) : 1.0f;
  const float fmRatio = 2.0f;                // modulador a la octava (FM percusiva)
  float phase = 0.0f;
  uint32_t rng = 0x9E3779B9u ^ (uint32_t)(f0 * 7.0f) ^ (uint32_t)(start * 13);

  // Forma de onda de la voz (recibe la fase ya normalizada a 0..2pi).
  auto osc = [&](float ph, float t) -> float {
    switch (wave) {
    case Wave::Square:
      return (ph < kPi) ? 1.0f : -1.0f;
    case Wave::Triangle:
      return (2.0f / kPi) * asinf(sinf(ph));
    case Wave::Saw:
      return (ph / kPi) - 1.0f;
    case Wave::FM: {
      // Indice de modulacion que cae con el tiempo: ataque brillante y cola
      // limpia (el caracter percusivo de la marimba / campana).
      const float env = expf(-decay * t * 1.8f);
      return sinf(ph + P.fmIndex * env * sinf(ph * fmRatio));
    }
    case Wave::Pluck:
      // Cuerda/madera: fundamental + 2 armonicos con decaimientos escalonados.
      return sinf(ph) + 0.38f * sinf(2.0f * ph) * expf(-decay * t * 0.9f)
                       + 0.16f * sinf(3.0f * ph) * expf(-decay * t * 1.7f);
    case Wave::Soft:
      return tanhf(sinf(ph) * 1.9f) * 0.82f;   // saturacion suave (madera)
    default:
      return sinf(ph);                          // Sine
    }
  };

  for (int i = 0; i < count; i++) {
    const float t = (float)i / (float)kSampleRate;
    const float p = (float)i / (float)count;
    const float f = f0 + (f1 - f0) * p;
    phase += 2.0f * kPi * f / (float)kSampleRate;
    if (phase > 2.0f * kPi) phase -= 2.0f * kPi;

    float s;
    if (wave == Wave::Noise) {
      rng = rng * 1664525u + 1013904223u;
      s = ((float)((rng >> 9) & 0x7FFF) / 16383.5f) - 1.0f;
    } else {
      s = osc(phase, t);
      if (det > 1.0001f) {
        float ph2 = phase * det;
        if (ph2 > 2.0f * kPi) ph2 = fmodf(ph2, 2.0f * kPi);
        s = 0.5f * (s + osc(ph2, t));
      }
    }

    const float atk = (t < attack) ? (t / attack) : 1.0f;
    buf[(size_t)(start + i)] += s * amp * atk * expf(-decay * t);
  }
}

// Post-proceso del PACK (sobre el efecto ya sintetizado): paso-bajo para el
// caracter sordo (madera/mecanico), cuantizacion para el chip de 8 bits y eco
// para el pack espacial. Se aplica ANTES de normalizar, asi el pico incluye
// las repeticiones del eco.
void ApplyPackFx(std::vector<float>& b) {
  if (b.empty()) return;
  const PackSpec& P = kPacks[g_pack];

  if (P.lowpass < 0.999f) {
    const float a = (std::max)(0.03f, P.lowpass * 0.55f);
    float y = 0.0f;
    for (float& v : b) { y += (v - y) * a; v = y; }
  }
  if (P.crude > 0.001f) {
    const float steps = 6.0f + (1.0f - P.crude) * 120.0f;
    for (float& v : b) v = floorf(v * steps + 0.5f) / steps;
  }
  // El eco solo en efectos CON cuerpo: un tic de hover de 25 ms con una cola de
  // 300 ms seria molesto (el hover es el sonido mas repetido de la interfaz).
  const size_t minEcho = (size_t)(0.030f * (float)kSampleRate);
  if (P.echo > 0 && P.echoGain > 0.01f && P.echoStep > 0.0f && b.size() > minEcho) {
    const size_t step = (size_t)(P.echoStep * (float)kSampleRate);
    if (step > 0) {
      const size_t n = b.size();
      b.resize(n + step * (size_t)P.echo, 0.0f);
      for (int k = 1; k <= P.echo; k++) {
        const float g = powf(P.echoGain, (float)k);
        const size_t off = step * (size_t)k;
        for (size_t i = 0; i < n; i++) b[i + off] += b[i] * g;
      }
    }
  }
}

Clip BuildClip(std::vector<float> tones, float gain) {
  ApplyPackFx(tones);   // voz del pack ya aplicada en AddTone; aqui va su FX
  float peak = 0.0f;
  for (float v : tones) peak = (std::max)(peak, fabsf(v));
  // Normalizacion conservadora: nada de clipping aunque se sumen capas.
  float norm = 1.0f;
  if (peak > 0.0001f) norm = (26000.0f / peak) * gain * g_volume;
  Clip c;
  c.wav.reserve(tones.size() * 2 + 44);
  WriteWavHeader(c.wav, (uint32_t)(tones.size() * 2));
  for (float v : tones) {
    float s = v * norm;
    s = (std::max)(-32767.0f, (std::min)(32767.0f, s));
    const int16_t q = (int16_t)s;
    c.wav.push_back((uint8_t)(q & 0xFF));
    c.wav.push_back((uint8_t)((q >> 8) & 0xFF));
  }
  c.valid = true;
  return c;
}

void BuildAll() {
  // La generacion anterior sigue viva (ver g_clipsPrev) y los clips nuevos se
  // construyen en un vector aparte para no tocar buffers en uso.
  g_clipsPrev = std::move(g_clips);
  g_clips.assign((size_t)Kind::Count, Clip{});

  // Hover: tic cortisimo, casi imperceptible pero presente.
  {
    std::vector<float> b;
    AddTone(b, 0.0f, 0.024f, 3200.0f, 2900.0f, 0.22f, 150.0f, Wave::Auto);
    g_clips[(size_t)Kind::Hover] = BuildClip(std::move(b), 1.0f);
  }
  // Click: golpe de madera (transitorio con ruido + cuerpo con la voz del pack).
  {
    std::vector<float> b;
    AddTone(b, 0.0f, 0.014f, 2600.0f, 1700.0f, 0.26f, 190.0f, Wave::Noise);
    AddTone(b, 0.0f, 0.048f, 1250.0f,  980.0f, 0.34f, 105.0f, Wave::Auto);
    AddTone(b, 0.0f, 0.034f, 2400.0f, 2000.0f, 0.16f, 120.0f, Wave::Auto);
    g_clips[(size_t)Kind::Click] = BuildClip(std::move(b), 1.0f);
  }
  // Open: dos notas ascendentes.
  {
    std::vector<float> b;
    AddTone(b, 0.000f, 0.070f,  760.0f,  980.0f, 0.30f, 34.0f, Wave::Auto);
    AddTone(b, 0.045f, 0.090f, 1140.0f, 1360.0f, 0.24f, 40.0f, Wave::Auto);
    g_clips[(size_t)Kind::Open] = BuildClip(std::move(b), 1.0f);
  }
  // Close: las mismas notas al reves.
  {
    std::vector<float> b;
    AddTone(b, 0.000f, 0.070f, 1320.0f, 1080.0f, 0.28f, 34.0f, Wave::Auto);
    AddTone(b, 0.042f, 0.095f,  880.0f,  620.0f, 0.24f, 42.0f, Wave::Auto);
    g_clips[(size_t)Kind::Close] = BuildClip(std::move(b), 1.0f);
  }
  // Toggle: blip con segunda armonica (encender/apagar).
  {
    std::vector<float> b;
    AddTone(b, 0.0f, 0.048f, 1480.0f, 1520.0f, 0.28f, 78.0f, Wave::Auto);
    AddTone(b, 0.0f, 0.030f, 2960.0f, 3040.0f, 0.12f, 120.0f, Wave::Auto);
    g_clips[(size_t)Kind::Toggle] = BuildClip(std::move(b), 0.9f);
  }
  // Warn: grave y corto para acciones destructivas.
  {
    std::vector<float> b;
    AddTone(b, 0.000f, 0.110f, 300.0f, 250.0f, 0.30f, 20.0f, Wave::Auto);
    AddTone(b, 0.000f, 0.110f, 152.0f, 128.0f, 0.20f, 16.0f, Wave::Auto);
    g_clips[(size_t)Kind::Warn] = BuildClip(std::move(b), 1.0f);
  }
}

Clip& ClipFor(Kind k) {
  const size_t i = (size_t)k;
  if (i >= g_clips.size()) return g_clips[0];
  if (!g_clips[i].valid) BuildAll();
  return g_clips[i];
}

char   g_lastHoverKey[64] = { 0 };
double g_lastHoverAt = -1000.0;

double NowSeconds() {
  static LARGE_INTEGER freq = { { 0 } };
  static LARGE_INTEGER base = { { 0 } };
  if (freq.QuadPart == 0) {
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&base);
  }
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  return (double)(now.QuadPart - base.QuadPart) / (double)freq.QuadPart;
}

void Fire(Kind kind) {
  if (!g_enabled) return;
  Clip& c = ClipFor(kind);
  if (!c.valid || c.wav.empty()) return;
  ::PlaySoundA(reinterpret_cast<LPCSTR>(c.wav.data()), nullptr,
               SND_ASYNC | SND_MEMORY | SND_NODEFAULT);
}

} // namespace

void Play(Kind kind) { Fire(kind); }

void Hover(const char* key) {
  if (!g_enabled || !key || !key[0]) return;
  const double now = NowSeconds();
  const bool same = (strncmp(g_lastHoverKey, key, sizeof(g_lastHoverKey) - 1) == 0);
  if (same) return;
  const bool tooSoon = (now - g_lastHoverAt) < 0.040;   // barrido rapido del puntero
  strncpy_s(g_lastHoverKey, key, _TRUNCATE);
  g_lastHoverAt = now;
  if (tooSoon) return;
  Fire(Kind::Hover);
}

void SetEnabled(bool on) {
  if (g_enabled == on) return;
  g_enabled = on;
  if (!on) StopAll();
}

bool  IsEnabled() { return g_enabled; }

void SetVolume(float v) {
  const float nv = (std::max)(0.0f, (std::min)(1.0f, v));
  if (fabsf(nv - g_volume) < 0.001f) return;
  // Parar antes de renormalizar: los WAV se reconstruyen y el sonido en curso
  // (un tic de hover de 22 ms) no debe seguir leyendo el buffer antiguo.
  StopAll();
  g_volume = nv;
  BuildAll();                                    // vuelve a normalizar los clips
}

float Volume() { return g_volume; }

// Pack de sintesis activo (0..kPackCount-1). Reconstruye los WAV con la misma
// formula del volumen (StopAll previo: SND_MEMORY mapea los buffers en uso).
void SetPack(int pack) {
  const int np = (std::max)(0, (std::min)(kPackCount - 1, pack));
  if (g_pack == np) return;
  StopAll();
  g_pack = np;
  BuildAll();
}

int Pack() { return g_pack; }

int PackCount() { return kPackCount; }

void StopAll() {
  ::PlaySoundA(nullptr, nullptr, 0);
  g_lastHoverKey[0] = 0;
}

} // namespace Sound