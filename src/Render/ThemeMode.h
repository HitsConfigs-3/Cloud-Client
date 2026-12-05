#pragma once

// ---------------------------------------------------------------------------
// C32: color literal del TEMA OSCURO que se traduce solo al tema claro.
//
// La interfaz del cliente (Menu / HUD / Indicadores) esta pintada a mano con
// literales `IM_COL32(r,g,b,a)` del diseno oscuro. El modo claro NO duplica ese
// dibujo: cada literal pasa por `Visual::Mode()`, que devuelve su pareja clara
// (tabla de VisualSystem.cpp) y en oscuro devuelve el mismo color. De ahi que
// los sitios que hoy escriben `IM_COL32(...)` escriban `C32(...)` y el modo
// claro salga completo, incluidos los estados de hover y los filos.
//
// Reglas:
//   - NADA de `static const ImU32 X = C32(...)` en ambito de fichero: se
//     evaluaria UNA vez (al cargar el DLL, en oscuro) y quedaria congelado. Las
//     familias de colores son macros (`#define SUB_CARD C32(...)`), que se
//     re-evaluan en cada uso.
//   - Un color de TEMA (acento, color de accion, derivadas) no se traduce: se
//     usa tal cual, porque es la eleccion del usuario.
//   - Texturas del juego (capturas del blur) y los telones/velos de los
//     modales: `IM_COL32` DIRECTO, nunca C32. Son el fondo del diseno, no una
//     superficie del tema: en claro se ven igual que en oscuro (teñirlos de
//     blanco lavaba el gameplay detras del menu).
//   - Pares explicitos del diseno: `Visual::Pick()`.
// ---------------------------------------------------------------------------
#include "Render/VisualSystem.h"

// OJO: CUATRO parametros con nombre, no `(...)`. El preprocesador tradicional de
// MSVC no reparte `__VA_ARGS__` cuando se pasa a OTRA macro de funcion
// (avisaba "no hay suficientes argumentos para IM_COL32"): con R,G,B,A el
// reparto es exacto y todas las llamadas del cliente tienen los cuatro.
#define C32(R, G, B, A) ::Render::Visual::Mode(IM_COL32(R, G, B, A))
