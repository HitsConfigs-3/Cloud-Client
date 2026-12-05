#pragma once

// ---------------------------------------------------------------------------
// ACTUALIZACION DEL PAYLOAD (2026-11-04)
// ---------------------------------------------------------------------------
// El loader ya instalado NO se vuelve a descargar. Al arrancar pide un
// manifiesto publicado, compara la huella SHA-256 del DLL local con la del
// build publicado y, si no coincide, baja el nuevo, lo verifica y lo sustituye
// de forma atomica dejando el anterior como `.bak`.
//
// Contrato del manifiesto (JSON plano, UTF-8) -> docs/updater.md
//   {
//     "version": "1.4.2",              // solo para mostrar
//     "channel": "stable",
//     "url":     "/api/client/download",  // absoluta o relativa al manifiesto
//     "sha256":  "<64 hex>",           // la comparacion REAL
//     "size":    3079168,              // opcional (tope + comprobacion)
//     "notes":   "cambios",            // opcional
//     "mandatory": false               // opcional
//   }
// Tambien admite { "channels": { "stable": {...}, "beta": {...} } }.
//
// Seguridad:
//   * solo https (http unicamente para 127.0.0.1/localhost de desarrollo);
//   * el DLL se escribe en `.part`, se comprueba SHA-256 + cabecera PE y solo
//     entonces se mueve a su sitio;
//   * nunca se toca el DLL local si la descarga o la verificacion fallan
//     (fail-open: se inyecta lo que ya habia);
//   * el build anterior queda como `.bak` y se restaura una sola vez si la
//     inyeccion del nuevo falla (marca de inyeccion pendiente).
//
// Todo el trabajo es BLOQUEANTE: se llama desde el hilo del paso "Downloading
// DLL", nunca desde el hilo de la interfaz.
// ---------------------------------------------------------------------------

#include <string>

namespace Updater {

struct Result {
  bool havePayload = false;  // hay un DLL local inyectable al terminar
  bool updated = false;      // se sustituyo por un build publicado
  bool changed = false;      // se toco el archivo (actualizacion o rollback)
  std::string version;       // version publicada (o la recordada)
  std::string note;          // texto corto para la pantalla (UTF-8)
  std::string error;         // motivo si no se pudo comprobar/actualizar
};

// Comprueba el manifiesto y deja `destPath` con el build publicado.
//   manifestUrl : endpoint del manifiesto (vacio = solo comprobar el archivo)
//   bearer      : launcher token de Profile (vacio = manifiesto publico)
//   channel     : "stable" | "beta"
Result CheckAndApply(const std::wstring& destPath, const std::wstring& manifestUrl,
                     const std::string& bearer, const std::string& channel);

// SHA-256 en hex minusculas del archivo ("" si no se puede leer).
std::string FileSha256(const std::wstring& path);

// Marca que se VA a inyectar el build actual (justo antes de inyectar).
// Solo escribe la marca si ESTE proceso acaba de instalar una actualizacion.
void MarkInjectionPending(const std::wstring& destPath);

// La inyeccion termino bien: se descarta la marca y se conserva el `.bak`.
void CommitInjection();

// Deshace una actualizacion cuyo build no llego a inyectarse. Se llama al
// principio de CheckAndApply. Devuelve true si restauro el `.bak`.
bool ReconcilePending(const std::wstring& destPath);

}  // namespace Updater