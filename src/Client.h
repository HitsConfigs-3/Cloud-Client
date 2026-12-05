#pragma once
#include <windows.h>
#include "Util/Config.h"
#include <atomic>

// Singleton del client: gestiona Settings, bucle de modulos y ganchos de render.
class Client {
public:
  static Client& Get();

  void Start(HMODULE hMod);
  void Stop();
  void SelfDestruct();

  void SetMenuOpen(bool open);
  void ToggleMenu();

  Settings settings;
  std::atomic<bool> running{ false };
  // true mientras un campo de texto del menu tiene el teclado (buscadores,
  // nombres de config...). Lo publica el render (Hooks.cpp) cada frame y lo usa
  // el bucle de modulos para NO alternar un modulo mientras el usuario escribe.
  std::atomic<bool> uiTextInput{ false };
  // true mientras el modal de Keybinds esta capturando una tecla ("Press
  // key..."). La tecla que se esta asignando no debe ademas activar/desactivar
  // su propio modulo.
  std::atomic<bool> uiKeyCapture{ false };
  HMODULE module{ nullptr };

private:
  HANDLE tickThread{ nullptr };
  static DWORD WINAPI InitThread(LPVOID p);
  static DWORD WINAPI TickLoop(LPVOID p);
  static DWORD WINAPI UnloadRoutine(LPVOID p);
};
