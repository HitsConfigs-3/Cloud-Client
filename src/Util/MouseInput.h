#include "Util/I18n.h"
#pragma once
#include <windows.h>

// ---------------------------------------------------------------------------
// Estado FISICO del raton (independiente de los clics que inyecta el cliente)
// ---------------------------------------------------------------------------
// Los modulos de combate inyectan DOWN/UP con SendInput para generar clics
// rapidos. Ese input sintetico tambien actualiza el estado que devuelve
// GetAsyncKeyState, asi que un modulo que pregunte "¿el usuario sigue pulsando
// el boton?" recibe "no" en cuanto suelta su propio UP y se apaga solo: es el
// sintoma clasico de T("se queda el clic pulsado y ya no clickea").
//
// La solucion es marcar TODO el input inyectado con una firma en dwExtraInfo y
// leerla en el WndProc del juego (GetMessageExtraInfo): los mensajes que llevan
// nuestra firma son nuestros; el resto son del usuario. Este estado es ademas
// inmune a que otro modulo (BlockHit, RightClicker...) inyecte clics mientras
// lo consultamos.
namespace MouseInput {

constexpr ULONG_PTR kInjectTag = 0x434C4E54;  // 'CLNT'

// Firma que hay que poner en INPUT.dwExtraInfo de cada evento inyectado.
inline ULONG_PTR Tag() { return kInjectTag; }

// Llamar desde el WndProc del juego con CADA mensaje de ventana.
void OnWindowMessage(UINT msg, ULONG_PTR extraInfo);

// true cuando ya se ha visto algun evento fisico (el tracking esta vivo).
bool HasPhysicalState();
bool PhysicalLeftDown();
bool PhysicalRightDown();

// Devuelve ambos botones a "suelto" (perdida de foco, etc.).
void ClearPhysical();

// ---------------------------------------------------------------------------
// Eventos INYECTADOS con SendInput (los que genera el propio cliente)
// ---------------------------------------------------------------------------
// SendInput no solo entrega mensajes: tambien mueve el estado GLOBAL que
// devuelve GetAsyncKeyState. Por eso cualquier reconciliacion que compare ese
// sondeo con el estado fisico tiene que saber si el cliente acaba de inyectar:
// si el autoclicker inyecta su LEFTUP, GetAsyncKeyState dice "suelto" aunque el
// usuario siga manteniendo el boton, y una reconciliacion ingenua borraria el
// estado fisico -> los modulos de clic se apagarian solos ("no clickea al
// mantener"). Ver Render/Hooks.cpp (reconciliacion del boton pegado).
void NoteInjectedLeftEvent(bool down);
bool InjectedLeftRecently(unsigned withinMs);
// true si el ULTIMO evento de LMB inyectado fue un UP (el juego tiene el boton
// arriba por culpa nuestra y hay que volver a bajarlo antes de sostenerlo).
bool LastInjectedLeftWasUp();

// ---------------------------------------------------------------------------
// Clics REALES (fisicos + inyectados)
// ---------------------------------------------------------------------------
// Cada flanco de bajada real del boton izquierdo -fisico (WM_LBUTTONDOWN sin
// nuestra firma) o generado por un modulo (SendMouseDown)- queda registrado con
// su marca de tiempo en un anillo sin locks. Es lo que permite preguntar "¿se
// estan generando clics de verdad?" (CPS) en vez de conformarse con "¿el boton
// esta pulsado?", que es lo que necesitaba AimAssist > Click aim.
void NoteLeftClick();
// Hubo un clic real hace menos de `withinMs`.
bool RecentLeftClick(unsigned withinMs);
// Clics reales dentro de la ventana (maximo kClickRing marcas).
int LeftClicksInWindow(unsigned windowMs);
// Capacidad del anillo de clics (documental, para los umbrales de CPS).
constexpr int kClickRing = 64;

// --- Lectura comoda para los modulos --------------------------------------
// Estado FISICO si el WndProc ya lo alimenta; si no (primeros instantes tras
// inyectar el DLL) el clasico GetAsyncKeyState. Asi ningun modulo se apaga
// solo por culpa de sus propias inyecciones ni de las de otro modulo.
inline bool LeftDown() {
  return HasPhysicalState() ? PhysicalLeftDown()
                            : (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
}
inline bool RightDown() {
  return HasPhysicalState() ? PhysicalRightDown()
                            : (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
}

}  // namespace MouseInput
