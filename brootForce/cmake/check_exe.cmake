# Проверка, что после сборки получился настоящий 32-битный Windows .exe.
# Запускается из POST_BUILD: cmake -DTARGET_FILE=... -DTARGET_NAME=... -P check_exe.cmake
#
# Проверяем:
#   1) расширение .exe (иначе собралась Linux-цель);
#   2) сигнатуру "MZ" в начале файла (а не ELF);
#   3) поле Machine в PE-заголовке: 0x014C = i386 (нужно для Server 2003 x86),
#      0x8664 = x64 (не запустится на 32-битной 2003);
#   4) версию подсистемы: больше 5.2 — значит exe требует Vista/7/10 и на 2003
#      не запустится («не является приложением Win32»);
#   5) таблицу импорта: api-ms-win-crt-*.dll (UCRT) или VCRUNTIME/MSVCP — это внешний
#      рантайм, которого на чистой Server 2003 нет. Рантайм должен быть вшит в exe.

if(NOT EXISTS "${TARGET_FILE}")
    message(FATAL_ERROR "${TARGET_NAME}: файл не создан: ${TARGET_FILE}")
endif()

get_filename_component(_ext "${TARGET_FILE}" EXT)
if(NOT _ext STREQUAL ".exe")
    message(FATAL_ERROR
            "${TARGET_NAME}: ожидался .exe, получено '${_ext}' (${TARGET_FILE}).\n"
            "Похоже, сборка идёт не под Windows — проверьте toolchain-файл.")
endif()

# ВАЖНО: file(READ) не понимает hex в OFFSET (0x3C читается как 0),
# поэтому все смещения сначала переводим в десятичные через math(EXPR).
math(EXPR _pe_offset_field_offset "0x3C")

file(READ "${TARGET_FILE}" _head OFFSET 0 LIMIT 2 HEX)
if(NOT _head STREQUAL "4d5a")
    message(FATAL_ERROR "${TARGET_NAME}: нет сигнатуры MZ — это не Windows-бинарник")
endif()

# Смещение PE-заголовка лежит по 0x3C, поле Machine — сразу за "PE\0\0".
file(READ "${TARGET_FILE}" _lfanew_hex OFFSET ${_pe_offset_field_offset} LIMIT 4 HEX)
# Читаем little-endian вручную: HEX-строка идёт побайтно.
string(SUBSTRING "${_lfanew_hex}" 6 2 _b3)
string(SUBSTRING "${_lfanew_hex}" 4 2 _b2)
string(SUBSTRING "${_lfanew_hex}" 2 2 _b1)
string(SUBSTRING "${_lfanew_hex}" 0 2 _b0)
set(_lfanew_hex "${_b3}${_b2}${_b1}${_b0}")
math(EXPR _lfanew "0x${_lfanew_hex}")

math(EXPR _machine_offset "${_lfanew} + 4")
file(READ "${TARGET_FILE}" _machine_hex OFFSET ${_machine_offset} LIMIT 2 HEX)
if(_machine_hex STREQUAL "4c01")
    message(STATUS "${TARGET_NAME}: 32-bit Windows PE (i386) — ok")
elseif(_machine_hex STREQUAL "6486")
    message(FATAL_ERROR
            "${TARGET_NAME}: собран 64-битный exe (x64) — на Windows Server 2003 x86 "
            "он не запустится. Нужен toolchain i686-w64-mingw32.")
else()
    message(WARNING "${TARGET_NAME}: неожиданное поле Machine 0x${_machine_hex}")
endif()

# --- Версия подсистемы -------------------------------------------------------
# Optional-заголовок: Magic (2) @0, AddressOfEntryPoint (4) @16, ImageBase (4) @28,
# MajorSubsystemVersion (2) @48, MinorSubsystemVersion (2) @50 — смещения от начала
# Optional-заголовка, который идёт сразу за 20-байтным FileHeader.
math(EXPR _subsystem_version_offset "${_lfanew} + 24 + 48")
file(READ "${TARGET_FILE}" _subsys_hex OFFSET ${_subsystem_version_offset} LIMIT 4 HEX)
string(SUBSTRING "${_subsys_hex}" 2 2 _sv_major_hex)
string(SUBSTRING "${_subsys_hex}" 0 2 _sv_major_lo)
string(SUBSTRING "${_subsys_hex}" 6 2 _sv_minor_hex)
string(SUBSTRING "${_subsys_hex}" 4 2 _sv_minor_lo)
math(EXPR _subsys_major "0x${_sv_major_hex}${_sv_major_lo}")
math(EXPR _subsys_minor "0x${_sv_minor_hex}${_sv_minor_lo}")
if(_subsys_major GREATER 5)
    message(FATAL_ERROR
            "${TARGET_NAME}: exe требует Windows ${_subsys_major}.${_subsys_minor} "
            "(в заголовке PE), а на Windows Server 2003 (NT 5.2) он не запустится.\n"
            "Нужен линкер с флагом -Wl,--major-subsystem-version,5,--minor-subsystem-version,2 "
            "и MinGW-w64, собранный под msvcrt (не UCRT).")
endif()
message(STATUS "${TARGET_NAME}: подсистема Windows ${_subsys_major}.${_subsys_minor} — ok")

# --- Рантайм не должен быть внешним -----------------------------------------
# Ищем в файле имена DLL, которые линкер записал в таблицу импорта.
# ВАЖНО: искать надо через string(FIND, ...), а не MATCHES — в именах есть «+»
# и «-», и как регулярное выражение «libstdc++» не компилируется.
# Файл читается БЕЗ HEX, чтобы искать обычный текст, а не его шестнадцатеричное
# представление (иначе 'api-ms-win-crt' никогда не совпадёт).
file(READ "${TARGET_FILE}" _exe_text)
foreach(_bad "api-ms-win-crt" "vcruntime" "msvcp" "ucrtbase" "libgcc_s" "libstdc++" "libwinpthread")
    string(FIND "${_exe_text}" "${_bad}" _found_at)
    if(_found_at GREATER -1)
        message(FATAL_ERROR
                "${TARGET_NAME}: exe зависит от внешнего рантайма '${_bad}' — на чистой "
                "Windows Server 2003 таких DLL нет, программа не запустится.\n"
                "Рантайм должен быть вшит в exe (-static -static-libgcc -static-libstdc++) "
                "и тулчейн должен быть собран под msvcrt, а не UCRT.")
    endif()
endforeach()
message(STATUS "${TARGET_NAME}: внешнего рантайма нет — рантайм вшит в exe")
