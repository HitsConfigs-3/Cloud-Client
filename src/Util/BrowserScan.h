#pragma once

// ---------------------------------------------------------------------------
// LECTURA DEL LOGIN DE LA WEB DESDE EL NAVEGADOR (LEGACY)
// ---------------------------------------------------------------------------
// La web guarda la cuenta de Discord en el localStorage de SU origen
// (`cloudclient_discord_user`; la clave anterior se lee como legacy). Cloud
// Client ya no usa ese camino: el
// acceso se valida con Discord (cuenta vinculada + miembro del servidor + rol)
// y Profile::ScanBrowsers es un no-op. Este modulo se conserva compilado por
// compatibilidad con las pruebas puras de LevelDB/Snappy.
//
// Leerlo BIEN es el asunto. Comprobado sobre datos reales del navegador:
//
//   1. Vive en <Perfil>\Local Storage\leveldb\*.ldb y *.log (Chrome, Edge,
//      Brave, Vivaldi, Opera, Chromium...; Firefox usa sqlite).
//   2. Los .ldb son tablas de LevelDB: bloques de datos + indice al final
//      (footer: 2 varints + relleno + MAGIC de 8 bytes).
//   3. Cada bloque lleva el CONTENIDO y detras un TRAILER de 5 bytes:
//      [tipo (0 = crudo, 1 = Snappy)][crc32c]. El tipo NO va delante: quien lo
//      busque al principio leera basura (este era el fallo inicial).
//   4. Los bloques suelen ir comprimidos con Snappy crudo (sin cabecera de 4
//      bytes ni checksum: el que usa LevelDB).
//   5. La clave de una entrada es una CLAVE INTERNA: la clave real mas 8 bytes
//      de (secuencia << 8 | tipo). Tipo 1 = valor, tipo 0 = BORRADO (logout de
//      la web): hay que quedarse con la secuencia mas alta, no con lo ultimo
//      que aparezca en el archivo.
//   6. El valor lleva delante un byte de tipo de Chromium y suele venir en
//      UTF-16LE.
//   7. El .log es el WAL: sin comprimir, registros [crc32c(4)][len(2)][tipo(1)]
//      y dentro [len clave][clave][secuencia(8)][len valor][valor].
//
// Las piezas puras (sin Windows ni disco) se prueban en build/_jsonprobe.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <string>

namespace BrowserScan {

// Clave que usa la web de Cloud Client (la anterior se sigue leyendo como
// legacy en IsOurKey()).
inline const char* SessionKey() { return "cloudclient_discord_user"; }

// Tope de memoria por bloque descomprimido: el almacen de otro sitio no puede
// hacernos reservar cientos de MB.
constexpr size_t kMaxBlock = 32u << 20;

// Estado del almacen para nuestra clave.
enum class Store {
  Absent,    // no hay ni rastro de la clave
  Deleted,   // lo mas nuevo es un borrado (el usuario cerro sesion en la web)
  Live,      // hay una cuenta valida (json en `out`)
};

// --- Piezas puras (probadas en build/_jsonprobe) --------------------------

// Descompresor Snappy crudo (el que usa LevelDB): preambulo varint + etiquetas.
bool SnappyUncompress(const char* src, size_t len, std::string* out, size_t maxOut = kMaxBlock);

// Bloque de tabla LevelDB: contenido en [off, off+size) y trailer en
// [off+size, off+size+5). Devuelve el contenido ya descomprimido.
bool DecodeTableBlock(const char* data, size_t len, size_t off, size_t size, std::string* out);

// UTF-16LE -> UTF-8 (pares subrogados incluidos). Lo invalido se vuelve '?'.
std::string Utf16ToUtf8(const char* data, size_t len);

// --- Lectores -------------------------------------------------------------

// .ldb / .sst: tabla LevelDB completa (footer -> indice -> bloques de datos).
Store ReadTable(const char* data, size_t len, std::string* out);

// .log: WAL de LevelDB (registros crc/len/tipo con clave y valor internos).
Store ReadWal(const char* data, size_t len, std::string* out);

// Tolerante: prueba tabla, WAL y, si nada cuadra, busca la clave en crudo.
Store ReadUserJson(const char* data, size_t len, std::string* out);

// Azucar: true solo si hay cuenta viva.
bool ExtractUserJson(const char* data, size_t len, std::string* out);

// --- Barrido del equipo ---------------------------------------------------

// Recorre los perfiles de navegador instalados y devuelve el primer JSON vivo.
//  - `where` recibe una etiqueta corta para la interfaz (el navegador) o
//    "deleted" si lo mas nuevo que hay es un cierre de sesion.
//  - `budgetMs` limita el tiempo total: es IO de disco, nunca puede colgar la
//    interfaz.
bool FindInBrowsers(std::string* out, std::string* where, int budgetMs = 2500);

}  // namespace BrowserScan