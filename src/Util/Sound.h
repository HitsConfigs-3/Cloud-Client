#pragma once

// ---------------------------------------------------------------------------
// Sonidos de interaccion de la UI.
//
// No hay assets de audio ni dependencias nuevas: cada efecto se SINTETIZA una
// vez en memoria (WAV PCM 16-bit mono) y se reproduce con PlaySoundA (winmm,
// ya enlazado por CMakeLists). PlaySound con SND_ASYNC|SND_MEMORY sustituye el
// sonido anterior, que es justo lo que quiere una interfaz: el ultimo clic
// manda y nunca se solapan voces.
//
// Diseno sonoro (estilo "UI premium", corto y discreto):
//   Hover  -> tic muy suave (22 ms)
//   Click  -> clic de madera (45 ms)
//   Open   -> dos notas ascendentes
//   Close  -> dos notas descendentes
//   Toggle -> blip con segunda pulsacion armonica
//   Warn   -> tono grave para acciones destructivas
// ---------------------------------------------------------------------------

namespace Sound {

enum class Kind { Hover = 0, Click, Open, Close, Toggle, Warn, Count };

// Reproduce un efecto (no hace nada si los sonidos estan desactivados).
void Play(Kind kind);

// Sonido de hover con antirrepeticion por elemento: solo suena cuando el
// puntero entra en un elemento DISTINTO y como maximo cada 45 ms. `key` es un
// identificador estable del elemento (por ejemplo "cfgside0").
void Hover(const char* key);

// Interruptor global (lo sincroniza el menu con Settings::uiSounds).
void SetEnabled(bool on);
bool IsEnabled();

// Volumen maestro 0..1 (0 = silencio). Reconstruye los WAV sintetizados: para
// el sonido en curso antes de reciclar los buffers (PlaySound con SND_MEMORY
// mapea la memoria, no la copia).
void SetVolume(float v);
float Volume();

// Pack de sintesis de los efectos. Cada pack define una VOZ distinta (madera
// saturada, campanita de seno puro, madera grave, chip de 8 bits, tecla
// mecanica, marimba FM, seno con eco espacial y blips digitales) con sus
// escalas de frecuencia/duracion/decaimiento y su post-proceso. Reconstruye
// los WAV sintetizados con la misma regla del volumen.
void SetPack(int pack);
int  Pack();
// Numero de packs disponibles (para la UI: Ajustes > Audio).
int  PackCount();

// Detiene cualquier sonido en curso (al cerrar el menu o desactivar).
void StopAll();

} // namespace Sound