#pragma once

// ---------------------------------------------------------------------------
// AVATAR DE DISCORD COMO TEXTURA (2026-09-21)
// ---------------------------------------------------------------------------
// Descarga la imagen del avatar del perfil en un hilo de trabajo, la decodifica
// con WIC y sube el resultado como textura OpenGL en el hilo de render (el
// unico con el contexto GL vivo: el backend del menu es imgui_impl_opengl2).
//
//   Avatar::Tick();                       // una vez por frame, dentro del menu
//   if (Avatar::Texture()) ImGui::Image(...)
//
// La textura se recicla por CLAVE (id + hash del avatar): si el usuario cambia
// de avatar en Discord, la clave cambia y se vuelve a descargar.
// ---------------------------------------------------------------------------

#include <string>

namespace Avatar {

// Bombea el ciclo completo: mira el perfil actual, lanza la descarga si falta y
// sube a GL lo que haya terminado. Barato cuando no hay nada que hacer.
void Tick();

unsigned int Texture();       // 0 = todavia sin textura lista
int Width();                  // px (0 si no hay)
int Height();
const std::string& Key();     // clave a la que corresponde la textura actual

// Fuerza la descarga de una URL concreta (el launcher tambien la usa para
// pintar el avatar en su propia ventana).
void Request(const std::string& url, const std::string& key);

// Olvida todo (al cerrar sesion): libera la textura GL y el estado.
void Forget();

}  // namespace Avatar
