#include "Util/Diag.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

// ---------------------------------------------------------------------------
//  DIAGNOSTICO DE CAMPO (Util/Diag.h)
// ---------------------------------------------------------------------------
// Una linea por segundo en %TEMP%\cloudclient_diag.log. Que significa cada campo esta
// documentado en el encabezado de Util/Diag.h. Nada de esto toca la carpeta del
// juego (misma convencion que cloudclient_backdrop.log / cloudclient_attach.log) y todas las
// llamadas salen del hilo de render, asi que no hay que sincronizar nada.
//
// Este archivo no depende de ImGui ni de JNI a proposito: se puede compilar y
// probar aislado (arnes en %TEMP%\cloudclient_diagtest, misma practica que la prueba
// del plegado) para verificar que los numeros que publica son los que cree.
// ---------------------------------------------------------------------------
namespace Diag {
namespace {

HANDLE    s_file = INVALID_HANDLE_VALUE;
ULONGLONG s_start = 0;
ULONGLONG s_lastFlush = 0;

// Contadores del segundo en curso (se ponen a cero en cada volcado).
unsigned s_swaps = 0, s_uiFrames = 0, s_draws = 0;
unsigned s_wnd = 0, s_wndNested = 0, s_wndCapped = 0;
unsigned s_down = 0, s_up = 0, s_rdown = 0, s_rup = 0;
unsigned s_wheel = 0, s_key = 0, s_char = 0;
unsigned s_faults = 0, s_lastFault = 0;
unsigned s_stuck = 0;
float    s_costSum = 0.0f, s_costMax = 0.0f;

// Estado del menu en el ultimo frame (lo publica Menu.cpp).
bool s_menuOpen = false, s_imguiDown = false, s_physDown = false;
int  s_dragCat = -1;

// Estado por lista. `crossings` cuenta las veces que el plegado ha cruzado el
// umbral 0.5 en el segundo: si sube, hay parpadeo.
struct CatSnap {
  bool  valid = false, open = false, drag = false;
  bool  above = false, aboveValid = false;
  float x = 0.0f, y = 0.0f, h = 0.0f, full = 0.0f, hide = 0.0f;
  float minHide = 2.0f, maxHide = -1.0f;
  int   crossings = 0;
};
CatSnap s_cat[6];

void Print(const char* fmt, ...) {
  if (s_file == INVALID_HANDLE_VALUE) return;
  char buf[768];
  va_list ap;
  va_start(ap, fmt);
  const int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  const int len = (n > 0 && n < (int)sizeof(buf)) ? n : (int)strlen(buf);
  if (len <= 0) return;
  DWORD written = 0;
  WriteFile(s_file, buf, (DWORD)len, &written, nullptr);
}


void OpenLog() {
  if (s_file != INVALID_HANDLE_VALUE) return;
  char tmp[MAX_PATH] = {};
  if (!GetTempPathA(MAX_PATH, tmp)) return;
  const std::string path = std::string(tmp) + "cloudclient_diag.log";
  s_file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (s_file == INVALID_HANDLE_VALUE) return;   // sin TEMP se sigue sin log
  s_start = GetTickCount64();
  s_lastFlush = s_start;

  char exe[MAX_PATH] = {};
  GetModuleFileNameA(nullptr, exe, MAX_PATH);
  char self[MAX_PATH] = {};
  HMODULE hm = nullptr;
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         (LPCSTR)&Tick, &hm) && hm) {
    GetModuleFileNameA(hm, self, MAX_PATH);
  }
  SYSTEMTIME st;
  GetLocalTime(&st);
  Print("==== cloudclient_diag ====\r\n");
  Print("build=%s %s  hora=%02d:%02d:%02d\r\n", __DATE__, __TIME__,
        (int)st.wHour, (int)st.wMinute, (int)st.wSecond);
  Print("juego=%s\r\n", exe);
  Print("cliente=%s\r\n", self);
}

} // namespace

void MarkSwap() { ++s_swaps; }

void MarkSwapCost(float ms) {
  s_costSum += ms;
  if (ms > s_costMax) s_costMax = ms;
}

void MarkDraw() { ++s_draws; }

void MarkWnd(bool nested, bool capped) {
  ++s_wnd;
  if (nested) ++s_wndNested;
  if (capped) ++s_wndCapped;
}

void MarkMsg(unsigned msg) {
  switch (msg) {
    case WM_LBUTTONDOWN: ++s_down; break;
    case WM_LBUTTONUP:   ++s_up; break;
    case WM_RBUTTONDOWN: ++s_rdown; break;
    case WM_RBUTTONUP:   ++s_rup; break;
    case WM_MOUSEWHEEL:  ++s_wheel; break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:  ++s_key; break;
    case WM_CHAR:        ++s_char; break;
    default: break;
  }
}

void MarkFault(unsigned code) {
  ++s_faults;
  s_lastFault = code;
}

void MarkStuck() { ++s_stuck; }

void MarkList(int cat, bool open, float x, float y, float hAnim, float hFull,
              float hideRows, bool dragging) {
  if (cat < 0 || cat > 5) return;
  CatSnap& c = s_cat[cat];
  c.valid = true;
  c.open = open;
  c.drag = dragging;
  c.x = x; c.y = y; c.h = hAnim; c.full = hFull; c.hide = hideRows;
  if (hideRows < c.minHide) c.minHide = hideRows;
  if (hideRows > c.maxHide) c.maxHide = hideRows;
  const bool above = hideRows > 0.5f;
  if (c.aboveValid && above != c.above) ++c.crossings;
  c.above = above;
  c.aboveValid = true;
}

void MarkMenu(bool menuOpen, int dragCat, bool imguiDown, bool physDown) {
  s_menuOpen = menuOpen;
  s_dragCat = dragCat;
  s_imguiDown = imguiDown;
  s_physDown = physDown;
}

void Tick() {
  OpenLog();
  if (s_file == INVALID_HANDLE_VALUE) return;
  ++s_uiFrames;

  const ULONGLONG now = GetTickCount64();
  if (now - s_lastFlush < 1000) return;
  const double secs = (double)(now - s_lastFlush) / 1000.0;
  s_lastFlush = now;
  const unsigned t = (unsigned)((now - s_start) / 1000);

  // Fila 1: ritmo del proceso. `swap` y `ui` tienen que ir a la par (una
  // presentacion = un frame); `draws` = pasadas del ClickGUI en ese segundo,
  // nunca mas que `ui` (si fuera mayor, el menu se dibuja dos veces por frame).
  Print("[T+%us] swap=%u ui=%u draws=%u cost=%.1f/%.1fms wnd=%u nest=%u cap=%u "
        "fault=%u(0x%08X) stuck=%u L=%u/%u R=%u/%u wheel=%u key=%u char=%u dt=%.0fms\r\n",
        t, s_swaps, s_uiFrames, s_draws,
        s_uiFrames > 0 ? s_costSum / (float)s_uiFrames : 0.0f, s_costMax,
        s_wnd, s_wndNested, s_wndCapped, s_faults, s_lastFault, s_stuck,
        s_down, s_up, s_rdown, s_rup, s_wheel, s_key, s_char, secs * 1000.0);

  // Fila 2: estado del raton visto por nosotros y por ImGui. Si `imguiDown` es 1
  // y `physDown` es 0, ImGui se ha quedado con el boton pulsado (el WM_LBUTTONUP
  // no ha llegado) y el arrastre se queda pegado: las listas de debajo no se
  // vuelven a desplegar solas.
  Print("[T+%us] menu=%d drag=%d imguiDown=%d physDown=%d\r\n", t,
        s_menuOpen ? 1 : 0, s_dragCat, s_imguiDown ? 1 : 0, s_physDown ? 1 : 0);

  // Fila por lista: solo las que estan pintando algo raro (plegadas o plegandose
  // en ese segundo). `hide` = avance del plegado por colision (0 filas visibles,
  // 1 plegada) y `xNN` = cruces del umbral en el segundo: mas de uno ES el
  // parpadeo.
  for (int i = 0; i < 6; i++) {
    const CatSnap& c = s_cat[i];
    if (!c.valid || !c.open) continue;
    const bool interesting = c.hide > 0.001f || c.minHide > 0.001f ||
                             c.maxHide > 0.001f || c.drag;
    if (!interesting) continue;
    Print("[T+%us] cat%d pos=%.0f,%.0f h=%.0f full=%.0f hide=%.2f[min %.2f max %.2f "
          "x%d] drag=%d\r\n",
          t, i, c.x, c.y, c.h, c.full, c.hide, c.minHide, c.maxHide, c.crossings,
          c.drag ? 1 : 0);
  }

  // Contadores del segundo: a cero. El estado (menu, drag, snapshots) se
  // conserva para que los cruces de umbral se cuenten entre volcados.
  s_swaps = s_uiFrames = s_draws = 0;
  s_wnd = s_wndNested = s_wndCapped = 0;
  s_down = s_up = s_rdown = s_rup = 0;
  s_wheel = s_key = s_char = 0;
  s_faults = 0;
  s_stuck = 0;
  s_costSum = 0.0f;
  s_costMax = 0.0f;
  for (int i = 0; i < 6; i++) {
    s_cat[i].minHide = 2.0f;
    s_cat[i].maxHide = -1.0f;
    s_cat[i].crossings = 0;
  }
}

} // namespace Diag

