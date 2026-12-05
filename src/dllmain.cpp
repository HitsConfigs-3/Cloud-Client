#include <windows.h>
#include "Client.h"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved) {
  switch (reason) {
  case DLL_PROCESS_ATTACH:
    DisableThreadLibraryCalls(hModule);
    // Solo lanza el hilo de arranque y retorna: NUNCA trabajo pesado aqui (el
    // loader lock estaria tomado -> deadlock en los hooks de MinHook). Ver
    // Client::Start / Client::InitThread.
    Client::Get().Start(hModule);
    break;
  case DLL_PROCESS_DETACH:
    // lpReserved != nullptr => el proceso esta TERMINANDO (ExitProcess): no se
    // puede tocar nada con seguridad (los hilos ya mueren, el loader lock esta
    // tomado). Si es FreeLibrary (nullptr), Stop() limpia de verdad.
    if (lpReserved == nullptr) Client::Get().Stop();
    break;
  }
  return TRUE;
}
