cmake_minimum_required(VERSION 3.16)
# Признак Windows-сборки определяем ДО project(): toolchain-файл задаёт
# CMAKE_SYSTEM_NAME раньше, а MINGW на Linux-хосте не выставляется вообще.
#
# check_cxx_source_compiles здесь использовать нельзя: при кросс-компиляции он компилирует
# и линкует программу под Windows, запустить её на Linux невозможно — проверка всегда
# падает, и docBroot молча пропускается.
if(CMAKE_SYSTEM_NAME STREQUAL "Windows" OR MINGW OR WIN32)
    set(BROOTFORCE_HAVE_WINDOWS TRUE)
else()
    set(BROOTFORCE_HAVE_WINDOWS FALSE)
endif()

# Если toolchain-файл не передан, но MinGW32 установлен, можно собрать .exe и без него:
#   cmake -S . -B build32 -DBROOTFORCE_TRY_MINGW32=ON
# В CLion проще сразу указать -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake.
option(BROOTFORCE_TRY_MINGW32 "Подобрать i686-w64-mingw32-g++ из PATH для сборки .exe" OFF)

if(NOT BROOTFORCE_HAVE_WINDOWS AND BROOTFORCE_TRY_MINGW32)
    find_program(BROOTFORCE_MINGW32_CXX NAMES i686-w64-mingw32-g++)
    find_program(BROOTFORCE_MINGW32_C NAMES i686-w64-mingw32-gcc)
    if(BROOTFORCE_MINGW32_CXX AND BROOTFORCE_MINGW32_C)
        set(CMAKE_SYSTEM_NAME Windows)
        set(CMAKE_CXX_COMPILER "${BROOTFORCE_MINGW32_CXX}")
        set(CMAKE_C_COMPILER "${BROOTFORCE_MINGW32_C}")
        set(BROOTFORCE_HAVE_WINDOWS TRUE)
        message(STATUS "brootForce: найден MinGW32: ${BROOTFORCE_MINGW32_CXX}")
    else()
        message(WARNING "brootForce: i686-w64-mingw32-g++ не найден в PATH — .exe собрать не получится")
    endif()
endif()

project(brootForce LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- Диагностика платформы ---------------------------------------------------
# Расширение .exe добавляет только Windows-платформа CMake. Если собрать проект
# обычным Linux-компилятором, получится ELF-файл БЕЗ расширения (и он не запустится
# на Windows). Чтобы это было видно сразу, печатаем ключевые параметры.
message(STATUS "brootForce: цель сборки = '${CMAKE_SYSTEM_NAME}'")
message(STATUS "brootForce: компилятор  = ${CMAKE_CXX_COMPILER}")
message(STATUS "brootForce: расширение  = '${CMAKE_EXECUTABLE_SUFFIX}'")

if(NOT BROOTFORCE_HAVE_WINDOWS)
    message(WARNING
            "brootForce: цель сборки — не Windows, поэтому docBroot/mdbBroot получатся "
            "Linux-бинарниками без расширения .exe.\n"
            "Для Windows-сборки нужен toolchain-файл:\n"
            "  cmake -S . -B build32 -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake\n"
            "В CLion: Settings -> Build, Execution, Deployment -> CMake -> CMake options:\n"
            "  -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake\n"
            "Если toolchain указан, а сообщение осталось — удалите каталог сборки: "
            "платформа и компилятор кэшируются в CMakeCache.txt.")
endif()

# ---------------------------------------------------------------------------
# mdbBroot — восстановление пароля базы Access (.mdb, Jet 3/Jet 4).
# ---------------------------------------------------------------------------
add_executable(mdbBroot
        mdbBroot/main.cpp
        mdbBroot/brootMDBFile.cpp
        mdbBroot/brootMDBFile.h
        common/console.cpp
        common/console.h
)
target_include_directories(mdbBroot PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/mdbBroot
        ${CMAKE_CURRENT_SOURCE_DIR}/common)

# ---------------------------------------------------------------------------
# docBroot — подбор пароля к документу Word (.doc).
#   * по хэшу из файла (docPasswordHash.cpp) — работает на любой платформе;
#   * через окно Word (wordDialog.cpp) — только на Windows (Win32 API).
# ---------------------------------------------------------------------------
add_executable(docBroot
        docBroot/main.cpp
        docBroot/wordDialog.cpp
        docBroot/wordDialog.h
        docBroot/brootWithBase.cpp
        docBroot/brootWithBase.h
        docBroot/brootWithRandPass.cpp
        docBroot/brootWithRandPass.h
        docBroot/brootForceWithMask.cpp
        docBroot/brootForceWithMask.h
        docBroot/docPasswordHash.cpp
        docBroot/docPasswordHash.h
        common/cfb.cpp
        common/cfb.h
        common/hashes.cpp
        common/hashes.h
        common/console.cpp
        common/console.h
)
target_include_directories(docBroot PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/docBroot
        ${CMAKE_CURRENT_SOURCE_DIR}/common)

target_compile_definitions(mdbBroot PRIVATE WIN32_LEAN_AND_MEAN)

if(BROOTFORCE_HAVE_WINDOWS)
    target_compile_definitions(docBroot PRIVATE WIN32_LEAN_AND_MEAN UNICODE _UNICODE)

    # Код должен запускаться и на Windows XP/Server 2003 (лабораторная VM).
    # 0x0502 = Server 2003 / XP x64, 0x0501 = XP.
    if(NOT DEFINED BROOTFORCE_WINVER)
        set(BROOTFORCE_WINVER 0x0502 CACHE STRING
                "Целевая версия Windows: 0x0502 = Server 2003/XP x64, 0x0501 = XP")
    endif()

    foreach(target docBroot mdbBroot)
        target_compile_definitions(${target} PRIVATE
                _WIN32_WINNT=${BROOTFORCE_WINVER}
                WINVER=${BROOTFORCE_WINVER}
        )

        # --- Статическая линковка рантайма MinGW -------------------------------
        # Без неё exe требует libgcc_s_dw2-1.dll (32-битный MinGW), libstdc++-6.dll
        # и libwinpthread-1.dll, которых на чистой Windows/Server 2003 нет, и программа
        # падает с «Не удалось запустить приложение... libgcc_s_dw2-1.dll не найден».
        #
        # Проверяем не переменную MINGW (при кросс-компиляции с Linux она не выставляется),
        # а компилятор: имя i686-w64-mingw32-g++ или каталог .../mingw32/...
        set(BROOTFORCE_IS_MINGW FALSE)
        if(MINGW OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            if(CMAKE_CXX_COMPILER MATCHES "mingw" OR MINGW)
                set(BROOTFORCE_IS_MINGW TRUE)
            endif()
        endif()

        if(BROOTFORCE_IS_MINGW)
            message(STATUS "${target}: MinGW — линкую рантайм статически, цель: Windows >= 5.2 (Server 2003)")
            target_link_options(${target} PRIVATE
                    -static
                    -static-libgcc
                    -static-libstdc++)

            # Если установленный MinGW собран без статического libgcc,
            # CMake сам найдёт нужную DLL и положит её рядом с exe.
            if(NOT BROOTFORCE_STATIC_RUNTIME_OK)
                if(EXISTS "${CMAKE_CXX_COMPILER}")
                    get_filename_component(_mingw_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
                    foreach(_dll libgcc_s_dw2-1.dll libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
                        if(EXISTS "${_mingw_bin_dir}/${_dll}")
                            add_custom_command(TARGET ${target} POST_BUILD
                                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                                    "${_mingw_bin_dir}/${_dll}"
                                    "$<TARGET_FILE_DIR:${target}>/${_dll}")
                            message(STATUS "${target}: копирую ${_dll} рядом с exe (страховка)")
                        endif()
                    endforeach()
                endif()
            endif()
        elseif(MSVC)
            set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        endif()
    endforeach()

    message(STATUS "brootForce: собираю .exe под Windows >= 5.2 (Server 2003 / XP x64)")

    # Словарь должен лежать рядом с docBroot.exe, а не только в исходниках.
    add_custom_command(TARGET docBroot POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/basic_weak_passwords.txt"
            "$<TARGET_FILE_DIR:docBroot>/basic_weak_passwords.txt"
            COMMENT "Копирую basic_weak_passwords.txt рядом с docBroot.exe")
endif()
