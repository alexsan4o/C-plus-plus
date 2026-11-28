# Проверка, что после сборки получился настоящий 32-битный Windows .exe.
# Запускается из POST_BUILD: cmake -DTARGET_FILE=... -DTARGET_NAME=... -P check_exe.cmake
#
# Проверяем:
#   1) расширение .exe (иначе собралась Linux-цель);
#   2) сигнатуру "MZ" в начале файла (а не ELF);
#   3) поле Machine в PE-заголовке: 0x014C = i386 (нужно для Server 2003 x86),
#      0x8664 = x64 (не запустится на 32-битной 2003).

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
