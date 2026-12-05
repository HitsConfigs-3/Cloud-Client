#pragma once

// ---------------------------------------------------------------------------
// Cloud Rewind: grabacion, clips, screenshots y replay-buffer de Minecraft.
// ---------------------------------------------------------------------------
// Hilo de render (GL vivo): Rewind::OnFrame() captura con glReadPixels.
// Un worker persistente downscalea + codifica JPEG (stb_image_write) y
// alimenta un ring buffer en RAM. Guardar clips (.avi MJPEG) y PNGs se hace
// en hilos detached para no congelar el juego. La reproduccion decodifica
// con el ImageDecode WIC existente y sube la textura en el hilo de render.
//
// Todo fail-open: sin GL, sin carpeta o sin frames, toasts de aviso y nada
// se rompe.
// ---------------------------------------------------------------------------

#include <string>
#include <vector>

struct Settings;

namespace Rewind {

// ---------------------------------------------------------------------------
// MANTENIMIENTO (2026-12): Cloud Rewind queda deshabilitado. La funcion es
// visible en el dock pero NO se puede abrir ni usar (captura, clips,
// screenshots y auto-clip quedan apagados). Constante unica: si algun dia se
// reactiva, basta con ponerla a false.
// ---------------------------------------------------------------------------
constexpr bool kInMaintenance = true;
inline bool IsInMaintenance() { return kInMaintenance; }

// Un frame del buffer (JPEG en memoria + instante en segundos).
struct Frame {
  std::vector<unsigned char> jpeg;
  double t = 0.0;   // reloj monotónico (segundos)
  int w = 0, h = 0;
};

struct ClipInfo {
  std::string path;
  std::string name;
  long long bytes = 0;
  double secs = 0.0;
  int frames = 0;
  std::string date;   // "2026-10-06 21:14" (hora local)
  bool video = true;  // false = PNG
  bool broken = false;
};

// Llamadas por frame desde el hook de swap (hilo de render).
void OnFrame(const Settings& s, float dt);
// Atajos (los consume OnFrame en el hilo de render; seguros desde cualquier
// hilo porque solo plantan banderas).
void WantToggleRec();
void WantClip();
void WantShot();
// Poll de flancos de teclado (Client::TickLoop, sin GL). `typing` = el usuario
// esta escribiendo (chat/GUI/captura): los atajos no disparan.
void PollKeys(const Settings& s, bool typing);

// Estado para HUD/modal (barato, con mutex interno).
bool IsRecording();
double RecElapsed();        // segundos desde REC
size_t BufferedFrames();
double BufferedSeconds();   // cuanto cubre el buffer ahora mismo
double LastWriteMs();        // cuanto tardo la ultima escritura (0 = ninguna)

// Carpeta de guardado (la crea si falta; "" si no se pudo).
std::string Folder();
// Abre la carpeta en el explorador.
void OpenFolder();

// Historial: .avi + .png de la carpeta, recientes primero.
std::vector<ClipInfo> ScanHistory();
// Borra un archivo SOLO dentro de la carpeta de Rewind (seguridad).
bool RemoveFile(const std::string& path);
// Renombra un clip dentro de la carpeta (conserva extension, evita
// colisiones con " (2)"). Devuelve la ruta nueva o "" si fallo.
std::string RenameClip(const std::string& path, const std::string& newBase);
// Abre la carpeta con el archivo SELECCIONADO (explorer /select).
void RevealInFolder(const std::string& path);
// Copia la ruta al portapapeles.
void CopyPath(const std::string& path);
// Reproduce el archivo con su app por defecto (ShellExecute).
bool OpenExternal(const std::string& path);

// --- Gestion de disco ------------------------------------------------------
// Tamano total (bytes) de la carpeta de Rewind.
long long FolderBytes();
// Si la carpeta supera `capMb` (0 = sin tope), borra los mas antiguos.
void EnforceDiskCap(int capMb);

// --- Auto-captura por evento ----------------------------------------------
// Se llama por tick (Client::TickLoop, sin GL). Detecta muerte local / kill
// cercano y guarda un clip del buffer segun los ajustes.
void UpdateAuto(const Settings& s);
// Fuerza el auto-clip (usado por UpdateAuto).
void AutoClip(const Settings& s, const char* prefix);

// --- Trim / export de un clip ----------------------------------------------
// (Definido tras `struct Movie`, mas abajo.)

// --- Reproductor -----------------------------------------------------------
// Movie utiliza el fichero en disco (no carga el clip entero en RAM): cada
// MovieFrame() busca el JPEG i-esimo, lo decodifica (WIC) y lo sube a una
// textura GL reutilizada. Solo en hilo de render.
struct Movie {
  std::string path;
  int w = 0, h = 0, fps = 10, n = 0;
  std::vector<long> off;    // offset de cada JPEG en el .avi
  std::vector<long> len;
  void* f = nullptr;        // FILE* abierto
  unsigned int tex = 0;
  int cur = -1;
};
bool OpenMovie(const std::string& path, Movie& m, std::string& err);
void CloseMovie(Movie& m);
bool MovieFrame(Movie& m, int idx);   // true si la textura quedo lista
void* MovieTex(const Movie& m);       // ImTextureID (0 si no hay frame aun)

// Vista previa de un PNG del historial (textura cacheada por ruta, hilo de
// render). "" libera. Devuelve ImTextureID o nullptr.
void* PngView(const std::string& path);

// Miniatura de un clip (primer frame del .avi o el PNG, reducido y cacheado
// por ruta) para la lista del historial. Hilo de render.
void* ClipThumb(const std::string& path);
// Libera la miniatura cacheada (al borrar el archivo).
void DropThumb(const std::string& path);

// --- Trim / export de un clip ----------------------------------------------
// Exporta los frames [first,last] del movie abierto a un nuevo .avi.
bool ExportMovieRange(const Movie& m, int first, int last, std::string& outPath);

} // namespace Rewind
