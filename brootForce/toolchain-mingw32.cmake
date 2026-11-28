# Toolchain: кросс-компиляция Linux -> Windows 32-bit (i686).
#
# Цель — Windows Server 2003 (NT 5.2). Именно 32-битная: на 2003 x86 64-битный exe
# не запустится. MinGW-w64 по умолчанию целится в Vista+, поэтому версия ОС и
# PE-заголовок задаются явно.
#
# Использование:
#   cmake --preset windows32
#   cmake -S . -B build32 -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake
#
# Если MinGW32 лежит не в /usr/bin, компиляторы можно передать явно:
#   -DCMAKE_C_COMPILER=/path/to/i686-w64-mingw32-gcc
#   -DCMAKE_CXX_COMPILER=/path/to/i686-w64-mingw32-g++

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_VERSION 5.02)   # Windows Server 2003 / XP x64
set(CMAKE_SYSTEM_PROCESSOR i686)

# Пробные проверки CMake при кросс-компиляции не должны линковать exe:
# иначе они «падают» просто потому, что Windows-бинарник нельзя запустить на Linux.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# --- Поиск компиляторов ------------------------------------------------------
# Если путь не передан снаружи, ищем i686-w64-mingw32-* в PATH и в типовых местах.
if(NOT DEFINED CMAKE_C_COMPILER OR NOT DEFINED CMAKE_CXX_COMPILER)
    find_program(BROOTFORCE_MINGW_C  NAMES i686-w64-mingw32-gcc  i686-w64-mingw32-gcc.exe)
    find_program(BROOTFORCE_MINGW_CXX NAMES i686-w64-mingw32-g++ i686-w64-mingw32-g++.exe)

    if(BROOTFORCE_MINGW_C AND BROOTFORCE_MINGW_CXX)
        if(NOT DEFINED CMAKE_C_COMPILER)
            set(CMAKE_C_COMPILER "${BROOTFORCE_MINGW_C}")
        endif()
        if(NOT DEFINED CMAKE_CXX_COMPILER)
            set(CMAKE_CXX_COMPILER "${BROOTFORCE_MINGW_CXX}")
        endif()
    else()
        message(FATAL_ERROR
                "Не найден 32-битный MinGW (i686-w64-mingw32-g++).\n"
                "Проект собирается только под Windows, поэтому без него .exe не получить.\n"
                "Установите тулчейн:\n"
                "  Debian/Ubuntu: sudo apt install g++-mingw-w64-i686\n"
                "  Arch:          sudo pacman -S mingw-w64-gcc\n"
                "  Fedora:        sudo dnf install mingw32-gcc-c++\n"
                "Затем повторите: cmake --preset windows32")
    endif()
endif()

find_program(BROOTFORCE_MINGW_RC NAMES i686-w64-mingw32-windres i686-w64-mingw32-windres.exe)
if(BROOTFORCE_MINGW_RC)
    set(CMAKE_RC_COMPILER "${BROOTFORCE_MINGW_RC}")
endif()

# --- Флаги ------------------------------------------------------------------
# Статический рантайм: рядом с exe не нужны libgcc_s_dw2-1.dll / libstdc++-6.dll /
# libwinpthread-1.dll (на чистой Server 2003 их нет).
set(CMAKE_EXE_LINKER_FLAGS_INIT
        "-static -static-libgcc -static-libstdc++ -Wl,--major-subsystem-version,5,--minor-subsystem-version,2")

# Версия Windows задаётся и здесь (дублирует target_compile_definitions в CMakeLists.txt):
# часть проверок CMake идёт мимо target_*. -march не форсируем: i686-w64-mingw32-* и так
# 32-битный, а лишний флаг ломает сборку при подмене компилятора.
set(CMAKE_CXX_FLAGS_INIT "-D_WIN32_WINNT=0x0502 -DWINVER=0x0502")

set(CMAKE_FIND_ROOT_PATH /usr/i686-w64-mingw32 /usr/i686-w64-mingw32/sys-root/mingw)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
