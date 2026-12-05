#pragma once

// ---------------------------------------------------------------------------
// JSON MINIMO Y TOLERANTE (2026-09-21)
// ---------------------------------------------------------------------------
// No hace falta un parser completo: solo leer campos sueltos de las respuestas
// que usa el cliente (la API de Cloud Client y la sesion que guarda CloudLoader.exe).
// Las claves llegan en snake_case o camelCase segun el origen, asi que el
// patron es "prueba estas claves EN ORDEN".
//
// Es una funcion PURA (sin red, sin ImGui, sin estado): se prueba en
// `build/_jsonprobe`. En los caminos de exito no asigna memoria (string_view).
//
// Lo que NO hace, a proposito: validar el documento entero, mirar dentro de
// arrays ni entender notaciones raras. Si algo no esta, devuelve false y deja
// la salida intacta.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <string_view>

namespace Json {

// Valor crudo (con sus comillas o llaves) que sigue a `"key"` + ':'.
// Recorre el nivel respetando cadenas y anidamiento, asi que una coma dentro de
// un texto no corta el valor. Vacio si la clave no aparece.
inline std::string_view RawValue(std::string_view doc, std::string_view key) {
  std::string pat;
  pat.reserve(key.size() + 2);
  pat += '"';
  pat += key;
  pat += '"';
  size_t at = 0;
  while (true) {
    const size_t k = doc.find(pat, at);
    if (k == std::string_view::npos) return {};
    at = k + pat.size();
    // Tras la clave tiene que venir ':': si no, esa aparicion estaba dentro de
    // otra cadena (una descripcion, por ejemplo).
    size_t i = at;
    while (i < doc.size() && (doc[i] == ' ' || doc[i] == '\t' || doc[i] == '\n' || doc[i] == '\r')) ++i;
    if (i >= doc.size() || doc[i] != ':') continue;
    ++i;
    while (i < doc.size() && (doc[i] == ' ' || doc[i] == '\t' || doc[i] == '\n' || doc[i] == '\r')) ++i;
    if (i >= doc.size()) return {};
    if (doc[i] == '"') {                       // cadena
      size_t j = i + 1;
      while (j < doc.size()) {
        if (doc[j] == '\\') { j += 2; continue; }
        if (doc[j] == '"') return doc.substr(i, j - i + 1);
        ++j;
      }
      return {};
    }
    if (doc[i] == '{' || doc[i] == '[') {      // objeto o array
      const char open = doc[i];
      const char close = (open == '{') ? '}' : ']';
      int depth = 0;
      bool inStr = false;
      for (size_t j = i; j < doc.size(); ++j) {
        const char c = doc[j];
        if (inStr) {
          if (c == '\\') { ++j; continue; }
          if (c == '"') inStr = false;
        } else if (c == '"') {
          inStr = true;
        } else if (c == open) {
          ++depth;
        } else if (c == close) {
          if (--depth == 0) return doc.substr(i, j - i + 1);
        }
      }
      return {};
    }
    size_t j = i;                              // numero, true, false, null
    while (j < doc.size() && doc[j] != ',' && doc[j] != '}' && doc[j] != ']') ++j;
    std::string_view v = doc.substr(i, j - i);
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r' || v.back() == '\n'))
      v.remove_suffix(1);
    return v;
  }
}

// Quita las comillas y resuelve los escapes de la API (\" \\ \n \t \r \uXXXX).
// Sin comillas exteriores devuelve el texto tal cual (numeros, true, false).
inline std::string Unquote(std::string_view v) {
  if (v.size() < 2 || v.front() != '"' || v.back() != '"') return std::string(v);
  std::string out;
  out.reserve(v.size());
  for (size_t i = 1; i + 1 < v.size(); ++i) {
    const char c = v[i];
    if (c != '\\' || i + 2 >= v.size()) {
      out.push_back(c);
      continue;
    }
    const char n = v[++i];
    switch (n) {
      case 'n': out.push_back('\n'); break;
      case 't': out.push_back('\t'); break;
      case 'r': out.push_back('\r'); break;
      case 'b': out.push_back('\b'); break;
      case 'f': out.push_back('\f'); break;
      case '"': out.push_back('"'); break;
      case '\\': out.push_back('\\'); break;
      case '/': out.push_back('/'); break;
      case 'u': {
        // \uXXXX al plano basico: a UTF-8 (los pares subrogados no aparecen en
        // los campos que leemos: nombres y hashes).
        unsigned cp = 0;
        for (int k = 0; k < 4 && i + 1 < v.size(); ++k) {
          const char h = v[++i];
          cp <<= 4;
          if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
          else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
          else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
        }
        if (cp < 0x80) {
          out.push_back((char)cp);
        } else if (cp < 0x800) {
          out.push_back((char)(0xC0 | (cp >> 6)));
          out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
          out.push_back((char)(0xE0 | (cp >> 12)));
          out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
          out.push_back((char)(0x80 | (cp & 0x3F)));
        }
        break;
      }
      default: out.push_back(n); break;
    }
  }
  return out;
}


// ---------------------------------------------------------------------------
// Lectores tipados. `keys` se prueba EN ORDEN: acepta las dos convenciones
// (snake_case del backend / camelCase normalizado) sin ramificar en cada uso.
// ---------------------------------------------------------------------------

// Cadena. La salida solo se toca si la clave existe.
inline bool StrAny(std::string_view doc, std::initializer_list<const char*> keys, std::string* out) {
  for (const char* k : keys) {
    const std::string_view v = RawValue(doc, k);
    if (v.empty()) continue;
    if (out) *out = Unquote(v);
    return true;
  }
  return false;
}

inline bool Str(std::string_view doc, std::string_view key, std::string* out) {
  const std::string_view v = RawValue(doc, key);
  if (v.empty()) return false;
  if (out) *out = Unquote(v);
  return true;
}

// Cadena de una clave que vive en el NIVEL SUPERIOR del objeto (las anidadas
// se ignoran). Necesario cuando un sub-objeto repite la clave antes que la
// raiz: p. ej. en /me/player de Spotify el "album" trae su propio "name" antes
// del "name" de la pista. El escaneo respeta cadenas/escapes y profundidad;
// una cadena seguida de ':' es una CLAVE, seguida de ',' o '}' es un valor.
inline bool TopLevelStr(std::string_view doc, std::string_view key, std::string* out) {
  const size_t n = doc.size();
  if (n < 2 || doc.front() != '{') return false;
  int depth = 0;
  size_t i = 0;
  while (i < n) {
    const char c = doc[i];
    if (c == '"') {
      size_t j = i + 1;
      while (j < n) {
        if (doc[j] == '\\') { j += 2; continue; }
        if (doc[j] == '"') break;
        ++j;
      }
      if (j >= n) return false;
      size_t k = j + 1;
      while (k < n && (doc[k] == ' ' || doc[k] == '\t' || doc[k] == '\n' || doc[k] == '\r')) ++k;
      const bool isKey = (k < n && doc[k] == ':');
      if (isKey && depth == 1 && doc.substr(i + 1, j - i - 1) == key) {
        const std::string_view raw = RawValue(doc.substr(i), key);
        if (raw.empty()) return false;
        if (out) *out = Unquote(raw);
        return true;
      }
      i = j + 1;
      continue;
    }
    if (c == '{' || c == '[') ++depth;
    else if (c == '}' || c == ']') --depth;
    ++i;
  }
  return false;
}

// Numero (entero o decimal). Acepta la forma entrecomillada ("123") porque los
// ids de Discord pueden llegar como texto.
inline bool Num(std::string_view doc, std::string_view key, double* out) {
  const std::string_view raw = RawValue(doc, key);
  if (raw.empty()) return false;
  const std::string s = Unquote(raw);
  if (s.empty()) return false;
  char* end = nullptr;
  const double d = std::strtod(s.c_str(), &end);
  if (end == s.c_str()) return false;
  if (out) *out = d;
  return true;
}

// Booleano: true/false, 1/0 y sus formas entrecomilladas.
inline bool Bool(std::string_view doc, std::string_view key, bool* out) {
  const std::string_view raw = RawValue(doc, key);
  if (raw.empty()) return false;
  const std::string s = Unquote(raw);
  if (s == "true" || s == "1") {
    if (out) *out = true;
    return true;
  }
  if (s == "false" || s == "0") {
    if (out) *out = false;
    return true;
  }
  return false;
}

// Sub-objeto `{...}` de una clave (llaves incluidas). Vacio si no existe.
inline std::string_view Object(std::string_view doc, std::string_view key) {
  const std::string_view v = RawValue(doc, key);
  if (v.size() >= 2 && v.front() == '{' && v.back() == '}') return v;
  return {};
}

// ---------------------------------------------------------------------------
// Escritura: lo justo para cuerpos de peticion pequenos.
// ---------------------------------------------------------------------------

// Escapa el CONTENIDO de una cadena JSON (sin comillas exteriores).
inline std::string Escape(std::string_view s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if ((unsigned char)c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)(unsigned char)c);
          out += buf;
        } else {
          out.push_back(c);
        }
        break;
    }
  }
  return out;
}


}  // namespace Json
