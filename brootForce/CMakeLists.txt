cmake_minimum_required(VERSION 3.16)
# ---------------------------------------------------------------------------
# Проект собирается ТОЛЬКО как Windows .exe (запуск планируется на Server 2003).
# Компилировать можно на Linux, но компилятором MinGW и только 32-битным:
#   1) cmake --preset windows32
#   2) cmake -S . -B build32 -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake
# Нативная Linux-сборка запрещена намеренно: иначе легко получить ELF-файл без
# расширения, который на Windows не запускается.
# ---------------------------------------------------------------------------
#
project(brootForce LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Проверка платформы — ПОСЛЕ project(): только там toolchain-файл уже применился
# и CMAKE_SYSTEM_NAME/CMAKE_EXECUTABLE_SUFFIX имеют настоящие значения.
# (Если проверять до project(), preset с toolchain-файлом ложно «падал».)
if(CMAKE_SYSTEM_NAME STREQUAL "Windows" OR MINGW OR WIN32)
    set(BROOTFORCE_HAVE_WINDOWS TRUE)
else()
    set(BROOTFORCE_HAVE_WINDOWS FALSE)
endif()

# Опция -DBROOTFORCE_ALLOW_LINUX_BUILD=ON оставляет возможность собрать Linux-бинарник
# (нужно только для самопроверок на хосте, .exe при этом не получится).
option(BROOTFORCE_ALLOW_LINUX_BUILD "Разрешить нативную Linux-сборку (без .exe)" OFF)

if(NOT BROOTFORCE_HAVE_WINDOWS AND NOT BROOTFORCE_ALLOW_LINUX_BUILD)
    message(FATAL_ERROR
            "brootForce собирается только как Windows .exe, текущая цель сборки — "
            "'${CMAKE_SYSTEM_NAME}' (${CMAKE_CXX_COMPILER}).\n"
            "\n"
            "Сборка под Windows Server 2003 (32-bit):\n"
            "  sudo apt install g++-mingw-w64-i686      # если тулчейна нет\n"
            "  cmake --preset windows32\n"
            "  cmake --build --preset windows32\n"
            "  -> build32/docBroot.exe, build32/mdbBroot.exe\n"
            "\n"
            "Вручную то же самое:\n"
            "  cmake -S . -B build32 -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake\n"
            "\n"
            "В CLion: Settings -> Build, Execution, Deployment -> CMake -> CMake options:\n"
            "  -DCMAKE_TOOLCHAIN_FILE=toolchain-mingw32.cmake\n"
            "(обязательно удалите каталог сборки: платформа кэшируется в CMakeCache.txt).\n"
            "\n"
            "Собрать Linux-бинарник (без .exe) можно явно: -DBROOTFORCE_ALLOW_LINUX_BUILD=ON")
endif()

if(NOT BROOTFORCE_HAVE_WINDOWS)
    message(WARNING "brootForce: BROOTFORCE_ALLOW_LINUX_BUILD=ON — получится Linux-бинарник, не .exe")
endif()


# --- Диагностика платформы ---------------------------------------------------
message(STATUS "brootForce: цель сборки = '${CMAKE_SYSTEM_NAME}'")
message(STATUS "brootForce: компилятор  = ${CMAKE_CXX_COMPILER}")
message(STATUS "brootForce: расширение  = '${CMAKE_EXECUTABLE_SUFFIX}'")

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

        # --- Системные библиотеки --------------------------------------------
        # MinGW их сам не подключает, а без них exe падал бы на линковке — и это
        # выяснилось бы только при сборке под Windows.
        #   shell32 — CommandLineToArgvW (bf::commandLineArgs), ShellExecuteW,
        #             SHGetFolderPathW (переоткрытие документа в docBroot).
        # psapi намеренно НЕ линкуется: в свежих MinGW он тянет K32*-функции из нового
        # kernel32, которых в Windows Server 2003 нет (exe вообще не запустился бы).
        # Список процессов и модулей берётся через Toolhelp (kernel32).
        #   advapi32 — RegOpenKeyExW/RegQueryValueExW (список недавних документов Word).
        target_link_libraries(${target} PRIVATE shell32 advapi32)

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

    # --- Жёсткая проверка результата -----------------------------------------
    # check_exe.cmake проверяет: расширение .exe, сигнатуру PE, i386 (не x64),
    # версию подсистемы не выше 5.2 и отсутствие внешнего рантайма в таблице импорта.
    # При ошибке файл УДАЛЯЕТСЯ: иначе в каталоге сборки оставался бы заведомо негодный
    # exe, и его можно было бы случайно скопировать на VM (ровно так уже было).
    foreach(target docBroot mdbBroot)
        add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND}
                -DTARGET_FILE=$<TARGET_FILE:${target}>
                -DTARGET_NAME=${target}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_exe.cmake"
                COMMENT "Проверяю, что ${target} — 32-битный Windows PE под Windows 5.2")
    endforeach()

    # Словарь должен лежать рядом с docBroot.exe, а не только в исходниках.
    add_custom_command(TARGET docBroot POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/basic_weak_passwords.txt"
            "$<TARGET_FILE_DIR:docBroot>/basic_weak_passwords.txt"
            COMMENT "Копирую basic_weak_passwords.txt рядом с docBroot.exe")
endif()
