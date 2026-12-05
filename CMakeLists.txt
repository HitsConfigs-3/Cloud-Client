cmake_minimum_required(VERSION 3.25)
project(CloudClient LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Solo 64-bit (Minecraft Java moderno es 64-bit)
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(WARNING "Se recomienda compilar en x64 para Minecraft Java 64-bit.")
endif()

find_package(JNI REQUIRED)

include(FetchContent)

# --- MinHook ---
FetchContent_Declare(
  minhook
  GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
  GIT_TAG master
)
FetchContent_MakeAvailable(minhook)

# --- ImGui (sin submodulo, via FetchContent) ---
FetchContent_Declare(
  imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG master
)
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl2.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)
target_include_directories(imgui PUBLIC
  ${imgui_SOURCE_DIR}
  ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(imgui PUBLIC opengl32 gdi32 dwmapi d3d11 dxgi)

# --- DLL del cliente CloudClient. El archivo sale como CloudClient.dll: el
# --- launcher (CloudLoader.exe) y el inyector buscan ESE nombre junto al exe.
file(GLOB_RECURSE CLIENT_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

# Util/ImageDecode (WIC) vuelve al binario para CLOUD MUSIC: decodifica la
# portada de la pista (cover/folder/albumart de su carpeta) a RGBA, y el
# reproductor la sube como textura GL. Util/Avatar sigue fuera (la vista
# PERFIL se retiro el 2026-09-21): se queda en el repo como utilidad.
list(FILTER CLIENT_SOURCES EXCLUDE REGEX "src/Util/Avatar\\.(cpp|h)$")

add_library(CloudClient SHARED ${CLIENT_SOURCES})

target_include_directories(CloudClient PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/IconFontCppHeaders
  ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/stb
  ${JNI_INCLUDE_DIRS}
)

target_link_libraries(CloudClient PRIVATE
  imgui
  minhook
  opengl32
  winmm
  comdlg32
  shell32
  ${JNI_LIBRARIES}
)

target_compile_definitions(CloudClient PRIVATE
  WIN32_LEAN_AND_MEAN
  NOMINMAX
  _CRT_SECURE_NO_WARNINGS
)

# Advertencias utiles en MSVC
if(MSVC)
  target_compile_options(CloudClient PRIVATE /W3 /EHsc /utf-8)
  target_compile_options(imgui PRIVATE /W0 /EHsc)
endif()

# --- Inyector de consola (herramienta secundaria) ---
add_executable(CloudInjector injector/main.cpp)
set_target_properties(CloudInjector PROPERTIES OUTPUT_NAME "CloudInjector")
target_compile_definitions(CloudInjector PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
if(MSVC)
  target_compile_options(CloudInjector PRIVATE /W3 /EHsc /utf-8)
endif()

# --- CloudLoader (launcher GUI sin consola, ImGui + DirectX 11) ---
# El ejecutable de la casa. Comparte con el cliente el nucleo de sesion
# (Util/Http, Util/Profile y Util/Json): el launcher valida la cuenta de Discord
# (servidor + rol), guarda la sesion con DPAPI y el DLL la lee.
add_executable(CloudLoader WIN32
  injector/gui.cpp injector/logo.rc
  injector/updater.cpp
  src/Util/Http.cpp
  src/Util/Profile.cpp
  src/Util/BrowserScan.cpp
  src/Util/I18n.cpp
)
# El archivo sale como CloudLoader.exe. El DLL del cliente se publica como
# CloudClient.dll (OUTPUT_NAME, mas abajo): es el modulo que busca una copia ya
# instalada, `FindRemoteModule` y el payload publicado.
target_compile_definitions(CloudLoader PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
target_include_directories(CloudLoader PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/IconFontCppHeaders)
target_link_libraries(CloudLoader PRIVATE imgui dwmapi shell32 winhttp crypt32 bcrypt)
if(MSVC)
  target_compile_options(CloudLoader PRIVATE /W3 /EHsc /utf-8)
endif()

# --- DLL EMBEBIDO: CloudLoader.exe lleva CloudClient.dll DENTRO ------------
# Un solo archivo para el usuario. El DLL se compila como siempre, se copia a
# un nombre estable y se enlaza como recurso RCDATA en CloudLoader.exe. Al
# arrancar, el loader lo extrae a %LOCALAPPDATA%\CloudClient\CloudClient.dll y
# lo inyecta desde ahi: no hay ningun DLL suelto junto al ejecutable.
set(CLOUD_EMBED_DIR "${CMAKE_CURRENT_BINARY_DIR}/embedded")
set(CLOUD_EMBED_DLL "${CLOUD_EMBED_DIR}/CloudClient.dll")
set(CLOUD_EMBED_RC  "${CLOUD_EMBED_DIR}/client_dll.rc")
file(TO_NATIVE_PATH "${CLOUD_EMBED_DLL}" CLOUD_EMBED_DLL_NATIVE)
add_custom_command(
  OUTPUT "${CLOUD_EMBED_DLL}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CLOUD_EMBED_DIR}"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:CloudClient>" "${CLOUD_EMBED_DLL}"
  DEPENDS CloudClient
  COMMENT "Preparando CloudClient.dll para embeberlo en CloudLoader"
  VERBATIM)
add_custom_target(cloud_embed_dll DEPENDS "${CLOUD_EMBED_DLL}")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/injector/client_dll.rc.in"
               "${CLOUD_EMBED_RC}" @ONLY)
set_source_files_properties("${CLOUD_EMBED_RC}" PROPERTIES OBJECT_DEPENDS "${CLOUD_EMBED_DLL}")
add_dependencies(CloudLoader CloudClient cloud_embed_dll)
target_sources(CloudLoader PRIVATE "${CLOUD_EMBED_RC}")

# --- Recursos del cliente (fuentes + nametags/items) ------------------------
# El cliente los busca JUNTO AL DLL (DllSideFile en Hooks.cpp / HUD.cpp). Al
# extraer el DLL a %LOCALAPPDATA%\CloudClient hay que dejar tambien estos
# archivos ahi o el cliente pierde Changa One (textos) y Font Awesome (iconos)
# y cae en los respaldos. Se embeben como RCDATA y se extraen junto al DLL:
# el usuario sigue recibiendo un solo .exe.
file(GLOB_RECURSE CLOUD_CLIENT_ASSETS
  "${CMAKE_CURRENT_SOURCE_DIR}/assets/nametags/*"
  "${CMAKE_CURRENT_SOURCE_DIR}/assets/items/*")
list(APPEND CLOUD_CLIENT_ASSETS
  "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/fa-solid-900.ttf"
  "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/ChangaOne-Italic.ttf")

file(MAKE_DIRECTORY "${CLOUD_EMBED_DIR}")
set(CLOUD_ASSET_RC    "${CLOUD_EMBED_DIR}/client_assets.rc")
set(CLOUD_ASSET_TABLE "${CLOUD_EMBED_DIR}/client_assets.inc")
file(WRITE "${CLOUD_ASSET_RC}" "// Generado por CMake: recursos del cliente.\n")
file(WRITE "${CLOUD_ASSET_TABLE}" "static const EmbeddedAsset kEmbeddedAssets[] = {\n")
set(_asset_id 2000)
foreach(_f ${CLOUD_CLIENT_ASSETS})
  if(IS_DIRECTORY "${_f}")
    continue()
  endif()
  file(TO_NATIVE_PATH "${_f}" _f_native)
  # El compilador de recursos interpreta `\a`, `\b`... como escapes: se
  # duplican las barras para que la ruta llegue intacta.
  string(REPLACE "\\" "\\\\" _f_rc "${_f_native}")
  file(APPEND "${CLOUD_ASSET_RC}" "${_asset_id} RCDATA \"${_f_rc}\"\n")
  if(_f MATCHES "/assets/fonts/")
    # Las fuentes van en la raiz, junto al DLL (DllSideFile las busca ahi).
    get_filename_component(_dest "${_f}" NAME)
  else()
    # nametags/items conservan su ruta "assets/...".
    file(RELATIVE_PATH _dest "${CMAKE_CURRENT_SOURCE_DIR}" "${_f}")
  endif()
  file(APPEND "${CLOUD_ASSET_TABLE}" "  { ${_asset_id}, L\"${_dest}\" },\n")
  math(EXPR _asset_id "${_asset_id} + 1")
endforeach()
file(APPEND "${CLOUD_ASSET_TABLE}" "};\n")

target_sources(CloudLoader PRIVATE "${CLOUD_ASSET_RC}")
target_include_directories(CloudLoader PRIVATE "${CLOUD_EMBED_DIR}")

set_target_properties(CloudClient CloudInjector CloudLoader PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# Un solo DLL con el nombre de la casa: CloudClient.dll.
set_target_properties(CloudClient PROPERTIES OUTPUT_NAME "CloudClient")

# Fuentes junto a la DLL (iconos FA + Changa One para cabeceras)
add_custom_command(TARGET CloudClient POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/fa-solid-900.ttf"
    "$<TARGET_FILE_DIR:CloudClient>/fa-solid-900.ttf"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/ChangaOne-Italic.ttf"
    "$<TARGET_FILE_DIR:CloudClient>/ChangaOne-Italic.ttf"
  # Nametags: icono de jugador + set Webisso (minecraft-item-icons).
  # Si no existen, el HUD usa fallback FA/vector (fail-open, nunca rompe).
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/nametags"
    "$<TARGET_FILE_DIR:CloudClient>/assets/nametags"
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/items"
    "$<TARGET_FILE_DIR:CloudClient>/assets/items"
)
