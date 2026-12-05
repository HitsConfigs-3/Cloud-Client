#pragma once

// ---------------------------------------------------------------------------
// HTTP MINIMO (WinHTTP) COMPARTIDO POR EL CLIENTE Y EL LAUNCHER (2026-09-21)
// ---------------------------------------------------------------------------
// Lo usan CloudLoader.exe (validar la cuenta de Discord antes de inyectar) y el DLL
// (modal de Perfil: avatar + datos de la cuenta). Dos formas de uso:
//
//   1. `Http::Request(...)`   -> SINCRONO. Bloquea el hilo que lo llama: solo
//      vale desde un hilo de trabajo propio.
//   2. `Http::Start(...)` + `Http::Poll(...)` -> ASINCRONO con UN solo trabajo
//      en vuelo. Es el que usa la interfaz: el frame nunca espera a la red.
//
// Deliberadamente pequeno: GET/POST, cabeceras sueltas, cuerpo en memoria y
// limite de bytes. Nada de cookies, redirecciones automaticas ni proxy manual
// (WinHTTP resuelve el proxy del sistema por su cuenta).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <string>
#include <vector>

namespace Http {

struct Response {
  int status = 0;          // 0 = no hubo respuesta (error de red)
  std::string body;        // cuerpo completo (hasta el limite)
  std::string error;       // descripcion corta si fallo (para la UI)
  bool Ok() const { return status >= 200 && status < 300; }
};

// Cabecera ya formateada ("Authorization: Bearer x"). Sin CRLF.
using Headers = std::vector<std::string>;

// Ancho de una cadena UTF-8 a UTF-16 (y su inverso), para WinHTTP y para
// escribir el JSON de la sesion.
std::wstring Widen(const std::string& utf8);
std::string Narrow(const std::wstring& wide);

// Peticion SINCRONA. `url` completo (https://host/ruta?query).
//   method  : "GET" o "POST"
//   headers : lineas "Nombre: valor" (se anade User-Agent si no viene)
//   body    : cuerpo (vacio = sin cuerpo)
//   maxBytes: tope de lectura (0 = 4 MB)
Response Request(const char* method, const std::string& url, const Headers& headers,
                 const std::string& body, int timeoutMs = 12000, size_t maxBytes = 0);

// --- Asincrono de un solo trabajo -----------------------------------------
// Arranca la peticion en un hilo de trabajo. Devuelve false si ya habia una en
// vuelo (el llamante decide si espera o la descarta).
bool Start(const char* method, const std::string& url, const Headers& headers,
           const std::string& body, int timeoutMs = 12000, size_t maxBytes = 0);

// Recoge el resultado si el trabajo termino. Devuelve false mientras siga vivo
// (o si nunca hubo trabajo). Deja `out` intacto cuando devuelve false.
bool Poll(Response* out);

// true mientras haya un trabajo en vuelo.
bool Busy();

// Espera a que termine el trabajo en curso (con tope). Solo para el cierre.
void WaitIdle(int timeoutMs = 3000);

}  // namespace Http
