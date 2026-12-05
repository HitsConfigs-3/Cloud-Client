#pragma once

#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// SPOTIFY — integracion con la Web API 2026-04-10 (fuente de Cloud Music).
//
// Flujo OAuth 2.0 PKCE SIN client secret (app publica): se abre el navegador
// a accounts.spotify.com, el redirect vuelve a un mini-servidor en
// 127.0.0.1:8623 y el codigo se canjea por tokens. El refresh token se guarda
// CIFRADO con DPAPI (mismo patron que la sesion de Discord de Profile.cpp) y
// la UI lo persiste en la config (musicSpotifyRefreshEnc).
//
// Red: TODO el trafico vive en un hilo de trabajo propio (un unico worker con
// cola de comandos) para que el frame del render NUNCA espere a la red. La UI
// solo lee `Get()` (copia bajo mutex) y encola acciones (control y sondeo).
//
// Requisitos del usuario (una sola vez):
//   1. App gratuita en developer.spotify.com -> Client ID (se pega en la UI).
//   2. Redirect URI registrada:  http://127.0.0.1:8623/music
//   3. Su cuenta añadida en Users (modo desarrollo).
//   4. Spotify Premium para CONTROLAR la reproduccion (leer funciona gratis).
// ---------------------------------------------------------------------------

namespace Spotify {

struct Snapshot {
  bool linked = false;        // hay sesion (access token o refresh pendiente)
  bool desktop = false;       // pista detectada en la app de escritorio (sin token)
  bool waitingBrowser = false; // flujo de conexion abierto en el navegador
  bool hasTrack = false;      // hay pista en el reproductor
  bool playing = false;
  long long positionMs = 0;   // extrapolado desde el ultimo sondeo
  long long durationMs = 0;
  std::string title;
  std::string artist;
  std::string album;
  std::string device;         // nombre del dispositivo activo
  bool shuffleOn = false;
  int repeatMode = 0;         // 0 = off, 1 = la lista, 2 = una pista
  int volumePct = -1;         // -1 = desconocido
  std::string status;         // texto corto para la UI (es)
  std::string lastError;      // ultimo error real (vacio = ninguno)
  bool premiumBlocked = false;
};

// Client ID de la app de Cloud Music en Spotify (integrada). Si esta vacio no
// hay Web API: la DETECCION LOCAL de la app de escritorio sigue mostrando lo
// que suena, sin pedir ninguna credencial ni token al usuario.
const char* DefaultClientId();

// Configura client id y refresh token cifrado (idempotente: llamar por frame).
// Con un refresh token nuevo dispara la reconexion de sesion en segundo plano.
void Configure(const std::string& clientId, const std::string& refreshTokenEnc);

// Arranca el flujo de conexion (servidor local + navegador). No bloquea.
void BeginConnect(const std::string& clientId);

// Olvida la sesion (borra tokens en memoria; la UI limpia la config).
void Disconnect();

// Bombea el estado del flujo de conexion y las respuestas del worker.
// Llamar una vez por frame desde el render.
void Update();

// Copia del estado actual (extrapola la posicion con el reloj local).
Snapshot Get();

// Refresh token nuevo (recien canjeado) para persistir: devuelve true UNA vez.
bool ConsumeNewRefreshToken(std::string* encOut);

// --- Control (encola en el worker, no bloquea) ------------------------------
void TogglePlay();
void Next();
void Prev();
void Seek(long long ms);
void SetVolume(int pct);      // 0..100 (con debounce en el worker)
void SetShuffle(bool on);
void SetRepeat(int mode);     // 0/1/2 (se cicla desde la UI)

// Abre la app de escritorio de Spotify (protocolo spotify:).
void OpenApp();

// Auto-apertura: si se pide reproducir y no hay ningun dispositivo activo, el
// worker abre la app de Spotify y reintenta la reproduccion unos segundos
// despues. Desactivable desde la sheet (Visual Settings > Fuente).
void SetAutoOpen(bool on);

// --- Lista del contexto en reproduccion (album/playlist/cola) ---------------
// El worker resuelve la FUENTE actual del reproductor y entrega su lista de
// canciones al modal: el album o la playlist en reproduccion y, si el contexto
// no expone lista (artista, programa...) o no hay contexto, la cola.
struct ContextTrack {
  std::string uri;
  std::string title;
  std::string artist;
  std::string thumbUrl;      // arte 64px de la CDN ("" si no hay)
  long long durationMs = 0;
};
struct ContextList {
  bool has = false;          // hay lista disponible
  int kind = 0;              // 0 = cola, 1 = album, 2 = playlist
  std::string label;         // nombre del album/playlist ("" en la cola)
  std::string contextUri;    // contexto para reanudar con offset ("" = cola)
  std::string currentUri;    // pista en reproduccion (se resalta en la lista)
  unsigned version = 0;      // sube cuando cambia la LISTA (no al cambiar pista)
  std::vector<ContextTrack> items;
};
// Pide el refresco de la lista (idempotente; el llamante limita la frecuencia).
void RequestContext();
// Copia de la lista actual (has == false mientras no llegue el primer fetch).
ContextList GetContext();
// Reproduce una pista de la lista por su uri. Actualiza el resaltado al
// instante; el siguiente sondeo confirma el estado real.
void PlayContextTrack(const std::string& uri);

// --- Miniaturas de la lista --------------------------------------------------
// Cache del worker por URL (64px): la UI pide las VISIBLES y consume el RGBA
// UNA vez para subirlo como textura GL (el cache sobrevive al scroll).
void RequestThumb(const std::string& url);
bool TakeThumb(const std::string& url, std::vector<unsigned char>* rgba, int* w, int* h);

// Letras externas: pide a LRCLIB (API abierta) la letra sincronizada de una
// pista de Spotify. La peticion la hace el worker; el render recoge el texto
// LRC con TakeFetchedLyrics (true UNA vez; puede llegar vacio = no hay letra).
// `keyOut` recibe la clave de la pista pedida ("artista\x1f titulo") para que
// el llamante descarte resultados OBSOLETOS (p. ej. si se salto de cancion
// mientras la descarga estaba en vuelo: aplicar esa letra seria incorrecto).
void RequestLyrics(const std::string& artist, const std::string& title,
                   const std::string& album, long long durationMs);
bool TakeFetchedLyrics(std::string* lrcOut, std::string* keyOut = nullptr);

// --- Portada ----------------------------------------------------------------
// El worker descarga y decodifica el arte de la CDN a RGBA; el render lo
// consume UNA vez por version (para subirlo como textura GL).
unsigned CoverVersion();
bool TakeCover(std::vector<unsigned char>* rgba, int* w, int* h);

// Parada limpia (cierra worker y servidor) — se llama al descargar el DLL.
void Shutdown();

} // namespace Spotify
