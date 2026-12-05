#pragma once
// ---------------------------------------------------------------------------
//  BUSCADOR DEL GESTOR CENTRAL DE MODULOS (2026-09-20)
// ---------------------------------------------------------------------------
// El gestor central absorbe el buscador del ClickGUI (CTRL+F), asi que el
// filtro tiene que ser EXACTO y verificable: vive aqui como funcion PURA (sin
// ImGui ni estado) para que un probe la ejercite igual que la usa el modal.
//
// Reglas:
//   - consulta vacia            -> todo pasa
//   - varios terminos separados -> TODOS deben aparecer (AND), en cualquier
//     por espacio                   orden: "aim silent" encuentra AimAssist
//   - case-insensitive sobre nombre + id + descripcion
// ---------------------------------------------------------------------------
#include <cctype>
#include <string>

namespace ModSearch {

inline std::string Lower(const std::string& v) {
  std::string o = v;
  for (char& c : o) c = (char)tolower((unsigned char)c);
  return o;
}

// Recorta los extremos (mismo criterio que CfgTrim del menu).
inline std::string Trim(const std::string& v) {
  const size_t a = v.find_first_not_of(" \t\r\n");
  const size_t b = v.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
}

// Haystack = "nombre|id|descripcion" en minusculas (se construye una vez por
// modulo y frame, no dentro del bucle de terminos).
inline std::string Hay(const char* name, const char* id, const char* desc) {
  std::string h = name ? name : "";
  h += '|';
  h += (id ? id : "");
  h += '|';
  h += (desc ? desc : "");
  return Lower(h);
}

// Todos los terminos de `q` aparecen en `hay` (que ya viene en minusculas).
// La consulta se normaliza AQUI (trim + minusculas): el modal le pasa el texto
// tal cual lo escribe el usuario, asi que la funcion tiene que ser total.
inline bool MatchHay(const std::string& q, const std::string& hay) {
  const std::string query = Lower(Trim(q));
  if (query.empty()) return true;
  size_t p = 0;
  while (p < query.size()) {
    while (p < query.size() && query[p] == ' ') ++p;
    size_t e = query.find(' ', p);
    if (e == std::string::npos) e = query.size();
    if (e > p && hay.find(query.substr(p, e - p)) == std::string::npos) return false;
    p = e;
  }
  return true;
}

// Atajo: consulta + campos crudos del modulo.
inline bool Matches(const std::string& q, const char* name, const char* id, const char* desc) {
  return MatchHay(q, Hay(name, id, desc));
}

}  // namespace ModSearch
