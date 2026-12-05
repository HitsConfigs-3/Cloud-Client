#pragma once

namespace i18n {

enum class Language { English, Spanish };

// Traduce una cadena de interfaz. Los literales del codigo estan escritos en
// ESPANOL; con el idioma en espanol se devuelve el puntero sin tocar (coste
// cero) y en ingles (POR DEFECTO) se resuelve contra la tabla por contenido.
// `s` debe apuntar a un literal con duracion estatica.
const char* T(const char* s);

inline Language& Lang() {
  static Language lang = Language::English;
  return lang;
}

}  // namespace i18n

// Los call-sites usan T("...") sin calificar.
using i18n::T;
