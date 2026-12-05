#pragma once

#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// CLOUD MUSIC — motor de reproduccion del reproductor del cliente 2026-04-10.
//
// SIN dependencias nuevas: usa MCI (winmm, ya enlazado por CMakeLists) para
// reproducir archivos de audio locales (mp3/wav/wma/m4a/aac). El motor es un
// singleton de proceso gestionado SOLO desde el hilo de render (el mismo que
// dibuja ImGui): MCI con alias serializa las ordenes y permite posicion,
// duracion, seek y volumen sin decodificar nada a mano.
//
// Modelo:
//   - Lista de reproduccion en memoria (hasta 1000 pistas, sin duplicados).
//   - `Update()` sondea modo/posicion con frecuencia limitada y detecta el fin
//     de pista para pasar a la siguiente (respetando aleatorio y repeticion).
//   - Letras: archivo .lrc junto a la pista (timestamps [mm:ss.xx]).
//   - Portada: cover/folder/albumart/album/front(.jpg/.png/...) o la misma
//     base del archivo de audio con extension de imagen, en su carpeta.
// ---------------------------------------------------------------------------

namespace Music {

struct Track {
  std::string path;    // ruta absoluta del archivo de audio
  std::string file;    // nombre de archivo con extension
  std::string title;   // titulo visible ("Artista - Titulo" parseado)
  std::string artist;  // artista (vacio si el nombre no lo declara)
};

struct LyricLine {
  long long atMs;      // instante del timestamp
  std::string text;    // linea (puede ir vacia: separador/silencio)
};

// --- Lista de reproduccion ------------------------------------------------
int TrackCount();
const Track* TrackAt(int index);
int CurrentIndex();          // -1 si no hay pista seleccionada
const Track* Current();      // nullptr si no hay pista seleccionada
bool HasCurrent();

// Escanea las carpetas por defecto: <carpeta de la DLL>\music y
// %USERPROFILE%\Music (nivel superior). Devuelve cuantas pistas se añadieron.
int ScanDefaultDirs();

// Añade rutas (archivos sueltos o carpetas; una carpeta se escanea un nivel).
// Devuelve cuantas pistas nuevas entraron.
int AddPaths(const std::vector<std::string>& paths);
void ClearPlaylist();

// --- Transporte -------------------------------------------------------------
// Abre y reproduce la pista `index`. Devuelve false si el motor no pudo
// abrirla (formato sin soporte o archivo ilegible).
bool PlayIndex(int index);
void Toggle();               // play/pause sobre la pista actual (o la primera)
void Next();
void Prev();
bool SeekTo(long long ms);

bool IsPlaying();
bool IsPaused();
bool IsLoaded();             // hay una pista abierta en el motor

// --- Estado (refrescado por Update) ----------------------------------------
long long PositionMs();
long long LengthMs();
float Progress01();          // 0..1 (0 con duracion desconocida)

// --- Ajustes del motor ------------------------------------------------------
void SetVolume(float v);     // 0..1
float Volume();
void SetShuffle(bool on);
bool Shuffle();
void SetRepeat(int mode);    // 0 = off, 1 = toda la lista, 2 = una pista
int Repeat();

// --- Letras y portada de la pista actual -----------------------------------
bool HasLyrics();
const std::vector<LyricLine>& Lyrics();
int CurrentLyricIndex();     // -1 si no hay letra en el instante actual
std::string CoverPath();     // "" si no se encontro arte para la pista

// Letras para una pista EXTERNA (modo Spotify): busca "<Artista> - <Titulo>.lrc"
// en las mismas carpetas de la biblioteca y la carga como letras actuales.
// Devuelve false si no existe el archivo (las letras quedan vacias).
bool LoadLyricsFor(const std::string& artist, const std::string& title);

// Indice de la letra en un instante dado. En modo Spotify el reloj es suyo
// (CurrentLyricIndex usa el del motor local).
int LyricIndexAt(long long posMs);

// Carga letras desde TEXTO LRC en memoria (letras externas que descarga la
// integracion de Spotify desde LRCLIB).
void SetLyricsFromText(const std::string& lrcText);

// Sondea el motor (modo + posicion) y resuelve el fin de pista. Se llama una
// vez por frame desde el render; internamente limita la frecuencia del sondeo
// para que mciSendString no cueste nada.
void Update();

} // namespace Music
