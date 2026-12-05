#pragma once

// ---------------------------------------------------------------------------
// DIAGNOSTICO DE CAMPO
// ---------------------------------------------------------------------------
// El fallo que persigue este archivo (listas que parpadean / el juego que se
// cierra solo) no se puede reproducir fuera del proceso: hay que saber QUE esta
// pasando DENTRO del juego. Este modulo escribe una linea por segundo en
// %TEMP%\cloudclient_diag.log (nunca en la carpeta del juego: misma convencion que
// cloudclient_backdrop.log y cloudclient_attach.log) y responde con numeros a lo que hasta
// ahora eran suposiciones:
//
//   swap : presentaciones de wglSwapBuffers, pasadas de DrawMenu y coste de
//          nuestro frame. Si el menu se dibujase dos veces por frame o si el
//          coste se dispara, aqui se ve.
//   wnd  : entradas al WndProc, cuantas ANIDADAS, cuantas cortadas por el tope
//          de profundidad (cadena de subclases que se muerde la cola) y cuantos
//          WM_LBUTTONDOWN / WM_LBUTTONUP ha visto el juego. Mas DOWN que UP =
//          el raton se ha quedado pulsado para siempre.
//   menu : menu abierto, que lista se arrastra, boton pulsado segun ImGui y
//          boton pulsado DE VERDAD (GetAsyncKeyState). Si ImGui dice pulsado y
//          la tecla no lo esta, hay un arrastre fantasma plegando listas.
//   catN : por lista (0=Combat, 1=Movement, 2=Player, 3=Render, 4=World,
//          5=Misc): abierta, posicion, alto animado, alto DESPLEGADO y avance
//          del plegado (0 = filas visibles, 1 = plegada) con min/max y numero
//          de cruces del umbral en ese segundo: un valor que cruza varias veces
//          por segundo ES el parpadeo, medido.
//
// Coste: contadores en memoria y un WriteFile por segundo. Todas las llamadas
// salen del hilo de render, asi que no hace falta sincronizar nada.
// ---------------------------------------------------------------------------
namespace Diag {

void MarkSwap();        // una presentacion (entrada en wglSwapBuffers)
void MarkSwapCost(float ms);  // coste medido de nuestro frame (ms)
void MarkDraw();        // una pasada de DrawMenu
void MarkWnd(bool nested, bool capped);
void MarkMsg(unsigned msg);   // solo los mensajes que interesan
void MarkFault(unsigned code);  // excepcion nativa contenida por el __except
void MarkStuck();       // boton del raton "pegado" y resincronizado
void MarkList(int cat, bool open, float x, float y, float hAnim, float hFull,
              float hideRows, bool dragging);
void MarkMenu(bool menuOpen, int dragCat, bool imguiDown, bool physDown);
void Tick();            // una vez por frame (Stats::Update)

} // namespace Diag
