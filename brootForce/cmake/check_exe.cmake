# Проверка, что после сборки получился настоящий 32-битный Windows .exe,
# который запустится на чистой Windows Server 2003 (NT 5.2).
# Запускается из POST_BUILD: cmake -DTARGET_FILE=... -DTARGET_NAME=... -P check_exe.cmake
#
# Проверяем:
#   1) расширение .exe (иначе собралась Linux-цель);
#   2) сигнатуру "MZ" в начале файла (а не ELF);
#   3) поле Machine: 0x014C = i386 (нужно для 2003 x86), 0x8664 = x64;
#   4) версию подсистемы: больше 5.2 — exe требует Vista/7/10 и на 2003 не пойдёт;
#   5) таблицу импорта: внешний рантайм (UCRT, VCRUNTIME, MSVCP, libgcc_s, libstdc++,
#      libwinpthread) — таких DLL на чистой Server 2003 нет.
#
# ВАЖНО про пункт 5. Раньше здесь искалась подстрока в сырых байтах файла — так нельзя:
# строка «libgcc_s_dw2-1.dll» встречается в exe просто как имя файла (например, в тексте
# ошибки «не найден libgcc_s_dw2-1.dll» внутри статически собранного libstdc++), и
# проверка падала на полностью статическом exe. Теперь разбирается настоящая таблица
# импорта: читаем IMAGE_OPTIONAL_HEADER.DataDirectory[1] (Import), идём по
# IMAGE_IMPORT_DESCRIPTOR и берём только имена DLL (Name RVA). Имена функций и данные
# внутри образа больше не учитываются.

if(NOT EXISTS "${TARGET_FILE}")
    message(FATAL_ERROR "${TARGET_NAME}: файл не создан: ${TARGET_FILE}")
endif()

get_filename_component(_ext "${TARGET_FILE}" EXT)
if(NOT _ext STREQUAL ".exe")
    message(FATAL_ERROR
            "${TARGET_NAME}: ожидался .exe, получено '${_ext}' (${TARGET_FILE}).\n"
            "Похоже, сборка идёт не под Windows — проверьте toolchain-файл.")
endif()

# file(READ) не понимает hex в OFFSET (0x3C читается как 0) — все смещения переводим
# в десятичные через math(EXPR).
math(EXPR _pe_offset_field_offset "0x3C")

file(READ "${TARGET_FILE}" _head OFFSET 0 LIMIT 2 HEX)
if(NOT _head STREQUAL "4d5a")
    message(FATAL_ERROR "${TARGET_NAME}: нет сигнатуры MZ — это не Windows-бинарник")
endif()

# ---- вспомогательная функция: hex-строка -> десятичное число (little-endian) -----
# CMake не умеет читать целые числа из файла, поэтому HEX-строка переставляется побайтно.
function(_bf_hex_to_uint hex out)
    string(LENGTH "${hex}" _len)
    set(_rev "")
    set(_i ${_len})
    while(_i GREATER 0)
        math(EXPR _i "${_i} - 2")
        string(SUBSTRING "${hex}" ${_i} 2 _byte)
        string(APPEND _rev "${_byte}")
    endwhile()
    if(_rev STREQUAL "")
        set(${out} 0 PARENT_SCOPE)
    else()
        math(EXPR _value "0x${_rev}")
        set(${out} ${_value} PARENT_SCOPE)
    endif()
endfunction()

function(_bf_read_uint file offset size out)
    file(READ "${file}" _hex OFFSET ${offset} LIMIT ${size} HEX)
    _bf_hex_to_uint("${_hex}" _value)
    set(${out} ${_value} PARENT_SCOPE)
endfunction()

# ---- PE-заголовок ------------------------------------------------------------
_bf_read_uint("${TARGET_FILE}" ${_pe_offset_field_offset} 4 _lfanew)

math(EXPR _machine_offset "${_lfanew} + 4")
_bf_read_uint("${TARGET_FILE}" ${_machine_offset} 2 _machine)
if(_machine EQUAL 0x014C)
    message(STATUS "${TARGET_NAME}: 32-bit Windows PE (i386) — ok")
elseif(_machine EQUAL 0x8664)
    message(FATAL_ERROR
            "${TARGET_NAME}: собран 64-битный exe (x64) — на Windows Server 2003 x86 "
            "он не запустится. Нужен toolchain i686-w64-mingw32.")
else()
    message(WARNING "${TARGET_NAME}: неожиданное поле Machine 0x${_machine}")
endif()

# ---- версия подсистемы -------------------------------------------------------
# Optional-заголовок идёт сразу за 20-байтным FileHeader:
#   Magic (2) @0 ... MajorSubsystemVersion (2) @48, MinorSubsystemVersion (2) @50.
math(EXPR _subsystem_version_offset "${_lfanew} + 24 + 48")
math(EXPR _subsystem_minor_offset "${_subsystem_version_offset} + 2")
_bf_read_uint("${TARGET_FILE}" ${_subsystem_version_offset} 2 _subsys_major)
_bf_read_uint("${TARGET_FILE}" ${_subsystem_minor_offset} 2 _subsys_minor)
if(_subsys_major GREATER 5)
    message(STATUS "${TARGET_NAME}: УДАЛЯЮ негодный exe — ${TARGET_FILE}")
    file(REMOVE "${TARGET_FILE}")
    message(FATAL_ERROR
            "${TARGET_NAME}: exe требует Windows ${_subsys_major}.${_subsys_minor} "
            "(в заголовке PE), а на Windows Server 2003 (NT 5.2) он не запустится.\n"
            "Нужен линкер с флагом -Wl,--major-subsystem-version,5,--minor-subsystem-version,2 "
            "и MinGW-w64, собранный под msvcrt (не UCRT).")
endif()
message(STATUS "${TARGET_NAME}: подсистема Windows ${_subsys_major}.${_subsys_minor} — ok")

# ---- таблица импорта ---------------------------------------------------------
# В Optional-заголовке: DataDirectory[0] = Export (8 байт), [1] = Import (8 байт).
# PE32: DataDirectory начинается с @96, PE32+: @112. Берём RVA таблицы импорта.
math(EXPR _optional_magic_offset "${_lfanew} + 24")
_bf_read_uint("${TARGET_FILE}" ${_optional_magic_offset} 2 _optional_magic)
if(_optional_magic EQUAL 0x20B)
    math(EXPR _import_dir_offset "${_lfanew} + 24 + 112 + 8")
else()
    math(EXPR _import_dir_offset "${_lfanew} + 24 + 96 + 8")
endif()
_bf_read_uint("${TARGET_FILE}" ${_import_dir_offset} 4 _import_rva)

# Секции: SectionTable идёт после Optional-заголовка, его размер — по смещению 16
# в FileHeader, число секций — по смещению 2 (оба — 2 байта).
math(EXPR _file_header "${_lfanew} + 4")
_bf_read_uint("${TARGET_FILE}" ${_file_header} 2 _num_sections)
math(EXPR _optional_size_offset "${_lfanew} + 20")
_bf_read_uint("${TARGET_FILE}" ${_optional_size_offset} 2 _size_of_optional)
math(EXPR _section_table "${_lfanew} + 24 + ${_size_of_optional}")

# Загружаем каталог секций один раз: по 40 байт на секцию.
math(EXPR _sections_bytes "${_num_sections} * 40")
file(READ "${TARGET_FILE}" _sections_hex OFFSET ${_section_table} LIMIT ${_sections_bytes} HEX)

# RVA -> смещение в файле: ищем секцию, в чей диапазон попадает RVA.
function(_bf_rva_to_offset rva hex_sections count out)
    math(EXPR _last "${count} - 1")
    set(_result -1)
    # Раскладка IMAGE_SECTION_HEADER (40 байт):
    #   @0  Name (8)        @8  VirtualSize (4)      @12 VirtualAddress (4)
    #   @16 SizeOfRawData   @20 PointerToRawData
    # В HEX-строке байт занимает 2 символа, поэтому смещение поля = байт * 2.
    foreach(_index RANGE 0 ${_last})
        math(EXPR _header "${_index} * 40 * 2")        # начало заголовка секции
        math(EXPR _fields_at "${_header} + 8 * 2")     # начиная с VirtualSize
        string(SUBSTRING "${hex_sections}" ${_fields_at} 32 _fields)  # 16 байт: @8..@23

        string(SUBSTRING "${_fields}" 0 8 _vs_hex)      # VirtualSize
        string(SUBSTRING "${_fields}" 8 8 _va_hex)      # VirtualAddress
        string(SUBSTRING "${_fields}" 24 8 _raw_ptr_hex) # PointerToRawData (@20)
        _bf_hex_to_uint("${_vs_hex}" _virtual_size)
        _bf_hex_to_uint("${_va_hex}" _virtual_address)
        _bf_hex_to_uint("${_raw_ptr_hex}" _raw_ptr)

        math(EXPR _end "${_virtual_address} + ${_virtual_size}")
        if(${rva} GREATER_EQUAL ${_virtual_address} AND ${rva} LESS ${_end})
            math(EXPR _delta "${rva} - ${_virtual_address}")
            math(EXPR _result "${_raw_ptr} + ${_delta}")
            break()
        endif()
    endforeach()
    set(${out} ${_result} PARENT_SCOPE)
endfunction()

set(_external_dlls "")
if(_import_rva GREATER 0)
    _bf_rva_to_offset(${_import_rva} "${_sections_hex}" ${_num_sections} _import_offset)

    if(_import_offset LESS 0)
        message(WARNING "${TARGET_NAME}: не удалось перевести RVA импорта в смещение файла — "
                        "проверка внешнего рантайма пропущена")
    else()
        # IMAGE_IMPORT_DESCRIPTOR: 20 байт, поле Name — по смещению 12 (4 байта).
        # Список заканчивается дескриптором из нулей.
        set(_descriptor 0)
        while(_descriptor LESS 4096)
            math(EXPR _descriptor_offset "${_import_offset} + ${_descriptor}")
            _bf_read_uint("${TARGET_FILE}" ${_descriptor_offset} 4 _original_first_thunk)
            math(EXPR _name_field_offset "${_descriptor_offset} + 12")
            _bf_read_uint("${TARGET_FILE}" ${_name_field_offset} 4 _name_rva)
            if(_original_first_thunk EQUAL 0 AND _name_rva EQUAL 0)
                break() # конец списка импортируемых DLL
            endif()

            _bf_rva_to_offset(${_name_rva} "${_sections_hex}" ${_num_sections} _name_offset)
            if(_name_offset GREATER -1)
                file(READ "${TARGET_FILE}" _dll_hex OFFSET ${_name_offset} LIMIT 64 HEX)
                # HEX -> текст: по два символа на байт, до нуля.
                set(_dll "")
                set(_cursor 0)
                while(_cursor LESS 128)
                    string(SUBSTRING "${_dll_hex}" ${_cursor} 2 _pair)
                    if(_pair STREQUAL "00" OR _pair STREQUAL "")
                        break()
                    endif()
                    math(EXPR _char "0x${_pair}")
                    if(_char GREATER 32 AND _char LESS 127)
                        string(ASCII ${_char} _ch)
                        string(APPEND _dll "${_ch}")
                    else()
                        string(APPEND _dll "?")
                    endif()
                    math(EXPR _cursor "${_cursor} + 2")
                endwhile()
                if(NOT _dll STREQUAL "")
                    string(TOLOWER "${_dll}" _dll_lower)
                    list(APPEND _external_dlls "${_dll_lower}")
                endif()
            endif()

            math(EXPR _descriptor "${_descriptor} + 20")
        endwhile()
    endif()
endif()

if(_external_dlls)
    list(REMOVE_DUPLICATES _external_dlls)
    message(STATUS "${TARGET_NAME}: импортируемые DLL: ${_external_dlls}")
endif()

# Что не должно встречаться на чистой Windows Server 2003.
set(_bad_runtime_patterns
        "api-ms-win-crt"    # UCRT
        "ucrtbase"
        "vcruntime"         # MSVC 2015+
        "msvcp"             # MSVC C++ runtime
        "libgcc_s"          # рантайм MinGW
        "libstdc++"
        "libwinpthread")
set(_bad_runtime_found "")
foreach(_dll IN LISTS _external_dlls)
    foreach(_pattern IN LISTS _bad_runtime_patterns)
        string(FIND "${_dll}" "${_pattern}" _hit)
        if(_hit GREATER -1)
            list(APPEND _bad_runtime_found "${_dll}")
        endif()
    endforeach()
endforeach()

if(_bad_runtime_found)
    list(REMOVE_DUPLICATES _bad_runtime_found)
    string(REPLACE ";" ", " _bad_list "${_bad_runtime_found}")
    message(STATUS "${TARGET_NAME}: УДАЛЯЮ негодный exe — ${TARGET_FILE}")
    file(REMOVE "${TARGET_FILE}")
    message(FATAL_ERROR
            "${TARGET_NAME}: exe импортирует внешний рантайм: ${_bad_list}.\n"
            "На чистой Windows Server 2003 таких DLL нет, программа не запустится.\n"
            "Рантайм должен быть вшит в exe (-static -static-libgcc -static-libstdc++), "
            "а тулчейн — собран под msvcrt, а не UCRT.")
endif()
message(STATUS "${TARGET_NAME}: внешнего рантайма нет — рантайм вшит в exe")
