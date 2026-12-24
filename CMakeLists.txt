# Umihara Kawase as a PC program. Needs a C compiler and SDL2 (2.0.18 or later); no ROM, no Python, no 65816 tools.
#
#   cmake -B build/cmake -DCMAKE_BUILD_TYPE=Release        (from this folder)
#   cmake --build build/cmake
#
# SDL2 is looked for on the system. Anywhere else: -DCMAKE_PREFIX_PATH=<unpacked SDL2-devel folder, or its cmake subfolder>,
# or -DUMIHARA_FETCH_SDL2=ON to have CMake download its source and link it statically.
# Visual Studio: use its Clang (-T ClangCL); the sources use a few GCC attributes that cl.exe does not know.
# The Makefile's `pc` and `windows` targets build the same files; keep the two in step.
cmake_minimum_required(VERSION 3.16)
project(umihara C)

option(UMIHARA_FETCH_SDL2 "Download SDL2's source and link it statically" OFF)
option(UMIHARA_OLD_GLIBC "Linux: make the program run with glibc 2.34 and later, whatever this system has (for packages)" OFF)
option(UMIHARA_HEADLESS "Also build umihara_headless, the program without a window that the tests use" ON)

if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
  message(FATAL_ERROR "cl.exe cannot compile the sources; add -T ClangCL (Clang for Windows, a component of Visual Studio).")
endif()
if(CMAKE_C_BYTE_ORDER STREQUAL "BIG_ENDIAN")
  message(FATAL_ERROR "Little-endian processors only.")
endif()
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# ---- sources (as in the Makefile) ----
set(SHARED ${CMAKE_CURRENT_SOURCE_DIR}/pc)
file(GLOB GAME CONFIGURE_DEPENDS c/*.c)
file(GLOB HOST CONFIGURE_DEPENDS pc/*.c)
file(GLOB FRONT CONFIGURE_DEPENDS pc/window.c pc/menu.c pc/settings.c pc/ui*.c)
file(GLOB THIRD CONFIGURE_DEPENDS pc/3rd/*/*.c)
list(REMOVE_ITEM HOST ${FRONT} ${CMAKE_CURRENT_SOURCE_DIR}/pc/headless.c)
list(APPEND THIRD ${SHARED}/lakesnes/statehandler.c)

# ---- how to compile them ----
add_compile_definitions(UMIHARA_PROGRAM)
if(MINGW)   # printf knows %zu, which msvcrt.dll does not
  add_compile_definitions(__USE_MINGW_ANSI_STDIO=1)
endif()
# signed overflow wraps and memory is read through pointers of several types, as in the original
if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
  add_compile_options(/clang:-fno-strict-aliasing /clang:-fwrapv -Wno-everything)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
  add_compile_options(-fno-strict-aliasing -fwrapv)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "Clang")   # pointers to RAM16() words whose addresses are known to be even; numbers that wrap on purpose
  add_compile_options(-Wno-align-mismatch -Wno-constant-conversion)
endif()
# after the options: CMake gives them only to targets that come later
add_library(game OBJECT ${GAME} ${HOST} ${THIRD})
target_include_directories(game PRIVATE ${SHARED}/snes ${SHARED}/lakesnes)
if(UNIX)
  target_link_libraries(game PUBLIC m)
endif()
set_source_files_properties(${THIRD} PROPERTIES COMPILE_OPTIONS "-w")

# ---- SDL2 ----
if(UMIHARA_FETCH_SDL2)
  include(FetchContent)
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_TEST OFF CACHE BOOL "" FORCE)
  set(SDL2_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
  if(UMIHARA_OLD_GLIBC)                         # new in glibc 2.38; SDL has its own
    foreach(name STRLCPY STRLCAT WCSLCPY WCSLCAT)
      set(HAVE_${name} OFF CACHE INTERNAL "")
    endforeach()
  endif()
  FetchContent_Declare(SDL2 URL https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz
    URL_HASH SHA256=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165)
  FetchContent_MakeAvailable(SDL2)
  set(SDL2_TARGET SDL2::SDL2-static)
else()
  find_package(SDL2 REQUIRED)
  if(WIN32 AND TARGET SDL2::SDL2-static)
    set(SDL2_TARGET SDL2::SDL2-static)          # one .exe, no SDL2.dll beside it
  elseif(TARGET SDL2::SDL2)
    set(SDL2_TARGET SDL2::SDL2)
  else()                                        # packages from before CMake targets
    add_library(sdl2_plain INTERFACE)
    target_include_directories(sdl2_plain INTERFACE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(sdl2_plain INTERFACE ${SDL2_LIBRARIES})
    set(SDL2_TARGET sdl2_plain)
  endif()
endif()

# ---- programs ----
add_executable(umihara WIN32 ${FRONT})
target_include_directories(umihara PRIVATE ${SHARED}/snes ${SHARED}/lakesnes)
target_link_libraries(umihara PRIVATE game ${SDL2_TARGET})
set(PROGRAMS umihara)
if(UMIHARA_HEADLESS)
  add_executable(umihara_headless pc/headless.c)
  target_include_directories(umihara_headless PRIVATE ${SHARED}/snes ${SHARED}/lakesnes)
  target_link_libraries(umihara_headless PRIVATE game)
  list(APPEND PROGRAMS umihara_headless)
endif()
if(WIN32)
  target_link_libraries(umihara PRIVATE comdlg32)
  foreach(program ${PROGRAMS})
    if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
      target_sources(${program} PRIVATE packaging/windows/umihara.manifest)
      target_link_options(${program} PRIVATE $<$<STREQUAL:${program},umihara>:/ENTRY:mainCRTStartup>)
    else()
      enable_language(RC)
      target_sources(${program} PRIVATE packaging/windows/umihara.rc)
      target_link_options(${program} PRIVATE -static $<$<CONFIG:Release>:-s>)
    endif()
  endforeach()
endif()
if(UMIHARA_OLD_GLIBC)
  foreach(program ${PROGRAMS})
    target_sources(${program} PRIVATE packaging/linux/old_glibc.c)
    foreach(name fmod fmodf hypot hypotf acosf asinf atan2f log10f sqrtf __isoc23_strtol __isoc23_strtoul __isoc23_strtoll __isoc23_strtoull
                 __isoc23_vsscanf __isoc23_sscanf __isoc23_fscanf)
      target_link_options(${program} PRIVATE -Wl,--wrap=${name})
    endforeach()
  endforeach()
  set_source_files_properties(packaging/linux/old_glibc.c PROPERTIES COMPILE_OPTIONS "-U_FORTIFY_SOURCE;-fno-builtin")
endif()
