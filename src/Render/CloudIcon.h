#pragma once
// ---------------------------------------------------------------------------
//  ICONO DE LA CASA (nubes, weight Outline de reicon)
// ---------------------------------------------------------------------------
// El icono vive como MASCARA DE ALFA en RLE (CloudIconData.h). Del SVG original
// sale el corte limpio donde las dos nubes se solapan (el evenodd del propio
// archivo) y eso NO se puede reproducir con ImDrawList: no hay booleanas y
// AddConcavePolyFilled no sabe restar. Reconstruir la geometria a mano salia con
// imperfecciones, asi que el icono se rasteriza UNA vez (el SVG tal cual) y se
// pinta como TEXTURA con el tinte que pida cada pantalla.
//
// `Texture()` lo implementa CADA BINARIO: el cliente lo sube con OpenGL
// (VisualSystem.cpp) y el launcher con D3D11 (gui.cpp). Es la unica parte que
// depende del backend; el resto (decode + dibujo + brillo) es comun.
#include "imgui.h"
#include "Render/CloudIconData.h"

#include <math.h>
#include <string.h>

namespace Render {
namespace CloudIcon {

constexpr int kSide = 96;      // lado de la mascara (kCloudsPx == kSide * kSide)

// RLE -> mascara de alfa. `out` tiene que tener kSide*kSide bytes.
inline void DecodeAlpha(unsigned char* out, int n) {
  const int runs = (int)(sizeof(kCloudsRle) / sizeof(kCloudsRle[0]));
  int i = 0, p = 0;
  memset(out, 0, (size_t)n);
  while (p < n && i + 1 < runs) {
    const int cnt = kCloudsRle[i++];
    const int a = kCloudsRle[i++];
    for (int k = 0; k < cnt && p < n; k++, p++) out[p] = (unsigned char)a;
  }
}

// Textura blanca (una sola vez por proceso) con la mascara del icono.
ImTextureID Texture();

// Pinta el icono centrado en `center`, de lado `size`, con `color` de tinte y
// `rotDeg` de giro. `glow` (si no es 0) pinta DOS copias mas grandes y muy
// transparentes por debajo: es el brillo del icono.
inline void Draw(ImDrawList* d, const ImVec2& center, float size, ImU32 color,
                 float rotDeg, ImU32 glow = 0) {
  if (!d || size <= 1.0f) return;
  const ImTextureID tex = Texture();
  if (tex == 0 || tex == ImTextureID_Invalid) return;
  const float rad = rotDeg * 3.14159265f / 180.0f;
  const float cs = cosf(rad), sn = sinf(rad);
  const float half = size * 0.5f;
  auto corner = [&](float k, float sx, float sy) {
    const float dx = k * half * sx, dy = k * half * sy;
    return ImVec2(center.x + dx * cs - dy * sn, center.y + dx * sn + dy * cs);
  };
  auto quad = [&](float k, ImU32 col) {
    d->AddImageQuad(tex, corner(k, -1.0f, -1.0f), corner(k, 1.0f, -1.0f),
                    corner(k, 1.0f, 1.0f), corner(k, -1.0f, 1.0f),
                    ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1), col);
  };
  if ((glow >> IM_COL32_A_SHIFT) & 0xFF) {
    const ImU32 rgb = glow & ~IM_COL32_A_MASK;
    const int a = (int)((glow >> IM_COL32_A_SHIFT) & 0xFF);
    quad(1.34f, rgb | ((ImU32)(a * 42 / 100) << IM_COL32_A_SHIFT));
    quad(1.15f, rgb | ((ImU32)(a * 68 / 100) << IM_COL32_A_SHIFT));
  }
  quad(1.0f, color);
}

}  // namespace CloudIcon
}  // namespace Render
