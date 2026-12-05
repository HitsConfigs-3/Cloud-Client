#include "Util/MouseInput.h"

namespace MouseInput {
namespace {
// Se escriben desde el hilo del WndProc y se leen desde el hilo de modulos.
volatile LONG g_seen = 0;
volatile LONG g_left = 0;
volatile LONG g_right = 0;

// --- Anillo de clics reales (sin locks: lo escribe el WndProc del juego Y el
// hilo de modulos) --------------------------------------------------------
// g_clickSeq cuenta TODOS los clics; el slot de cada uno sale de su indice, asi
// que la marca mas reciente esta en (g_clickSeq-1). Una escritura de 64 bits
// alineada es atomica en x64 y los lectores solo usan las marcas como
// heuristica de ventana temporal.
volatile LONG g_clickSeq = 0;
volatile ULONGLONG g_clickAt[kClickRing] = {};
volatile LONG g_lastInjectLeft = 0;   // GetTickCount64 de la ultima inyeccion LMB
volatile LONG g_injectLeftSeen = 0;
volatile LONG g_lastInjectLeftDown = 0;  // 1 = ultimo evento inyectado fue DOWN

inline int RingIndex(int seq) { return (int)((unsigned)(seq - 1) & (unsigned)(kClickRing - 1)); }
}  // namespace

void NoteLeftClick() {
  const int seq = (int)InterlockedIncrement(&g_clickSeq);
  g_clickAt[RingIndex(seq)] = GetTickCount64();
}

bool RecentLeftClick(unsigned withinMs) {
  const int seq = (int)InterlockedCompareExchange(&g_clickSeq, 0, 0);
  if (seq <= 0) return false;
  const ULONGLONG t = g_clickAt[RingIndex(seq)];
  return (ULONGLONG)(GetTickCount64() - t) < (ULONGLONG)withinMs;
}

int LeftClicksInWindow(unsigned windowMs) {
  const int seq = (int)InterlockedCompareExchange(&g_clickSeq, 0, 0);
  const int n = (seq < kClickRing) ? seq : kClickRing;
  const ULONGLONG now = GetTickCount64();
  int count = 0;
  for (int i = 0; i < n; ++i) {
    const ULONGLONG t = g_clickAt[RingIndex(seq - i)];
    // Sin `break`: una marca a medio escribir no debe cortar el recuento.
    if ((ULONGLONG)(now - t) < (ULONGLONG)windowMs) ++count;
  }
  return count;
}

void NoteInjectedLeftEvent(bool down) {
  // Solo importa CUANDO (la ventana de gracia), no la direccion: cualquier
  // DOWN/UP inyectado deja el sondeo del SO fuera de la realidad fisica.
  InterlockedExchange(&g_lastInjectLeft, (LONG)GetTickCount64());
  InterlockedExchange(&g_lastInjectLeftDown, down ? 1 : 0);
  InterlockedExchange(&g_injectLeftSeen, 1);
}

bool LastInjectedLeftWasUp() {
  if (InterlockedCompareExchange(&g_injectLeftSeen, 0, 0) == 0) return false;
  return InterlockedCompareExchange(&g_lastInjectLeftDown, 0, 0) == 0;
}

bool InjectedLeftRecently(unsigned withinMs) {
  if (InterlockedCompareExchange(&g_injectLeftSeen, 0, 0) == 0) return false;
  const LONGLONG now = (LONGLONG)GetTickCount64();
  const LONGLONG at = (LONGLONG)(LONG)InterlockedCompareExchange(&g_lastInjectLeft, 0, 0);
  return (now - at) < (LONGLONG)withinMs;
}

void OnWindowMessage(UINT msg, ULONG_PTR extraInfo) {
  // Nuestro propio input inyectado (SendInput con la firma) no cuenta como
  // estado fisico del usuario.
  if (extraInfo == kInjectTag) return;

  switch (msg) {
  case WM_LBUTTONDOWN:
    InterlockedExchange(&g_left, 1);
    InterlockedExchange(&g_seen, 1);
    // Clic FISICO real: alimenta el contador de CPS (AimAssist > Click aim).
    NoteLeftClick();
    break;
  case WM_LBUTTONUP:
    InterlockedExchange(&g_left, 0);
    InterlockedExchange(&g_seen, 1);
    break;
  case WM_RBUTTONDOWN:
    InterlockedExchange(&g_right, 1);
    InterlockedExchange(&g_seen, 1);
    break;
  case WM_RBUTTONUP:
    InterlockedExchange(&g_right, 0);
    InterlockedExchange(&g_seen, 1);
    break;
  case WM_KILLFOCUS:
    // Sin foco no llegan los UPs: no dejar botones pegados.
    ClearPhysical();
    break;
  default:
    break;
  }
}

bool HasPhysicalState() { return InterlockedCompareExchange(&g_seen, 0, 0) != 0; }
bool PhysicalLeftDown() { return InterlockedCompareExchange(&g_left, 0, 0) != 0; }
bool PhysicalRightDown() { return InterlockedCompareExchange(&g_right, 0, 0) != 0; }

void ClearPhysical() {
  InterlockedExchange(&g_left, 0);
  InterlockedExchange(&g_right, 0);
}

}  // namespace MouseInput
