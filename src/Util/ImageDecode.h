#pragma once

// ---------------------------------------------------------------------------
// DECODIFICADOR DE IMAGEN EN MEMORIA (WIC) — 2026-09-21
// ---------------------------------------------------------------------------
// El avatar de Discord llega como PNG (o GIF si el usuario lo tiene animado) y
// hay que convertirlo a pixeles RGBA para subirlo como textura. Se usa WIC, que
// esta en Windows: cero dependencias nuevas, cero ficheros temporales.
//
// De un GIF animado solo se decodifica el PRIMER fotograma (es lo que se ve en
// el modal: un avatar de 64px no necesita animacion).
//
// Es codigo SIN estado y sin OpenGL/D3D: lo comparten el DLL (textura GL) y
// CloudLoader.exe (textura D3D11), cada uno con su subida.
// ---------------------------------------------------------------------------

#include <string>
#include <vector>

namespace ImageDecode {

// Decodifica `bytes` a RGBA8 (4 canales, fila a fila, sin padding).
// Devuelve false y rellena `error` si el blob no es una imagen legible.
bool FromMemory(const std::string& bytes, int* outW, int* outH,
                std::vector<unsigned char>* outRgba, std::string* error);

}  // namespace ImageDecode
