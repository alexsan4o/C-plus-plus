//
// Общие вспомогательные функции для docBroot и mdbBroot.
//
// Без std::filesystem: на Windows Server 2003 он требует отсутствующих в системе функций.
// Пути — обычные std::string (в UTF-8), файловая система — через Win32 API.
//
// Кодировки: см. комментарий в console.h. Коротко — вывод идёт через WriteConsoleW,
// поэтому кодовые страницы консоли на текст больше не влияют.
//

#include "console.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h> // CommandLineToArgvW: без него argv приходит в ANSI-кодировке
#else
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// Защита от «тихой» поломки кодировки: если файл собирается не с -fexec-charset=UTF-8
// (или компилятор читает исходник в другой кодировке), русский текст превратится в мусор,
// но программа при этом запустится и «сработает». Этот assert ломает сборку сразу.
static_assert(sizeof("я") == 3, "исходники должны компилироваться с -fexec-charset=UTF-8");

// Ширина wchar_t в системе: 2 байта (Windows, MinGW) или 4 байта (Linux).
// От неё зависит, как кодировать символы вне BMP — см. toUtf16/fromUtf16.
constexpr bool kWideCharIs16Bit = sizeof(wchar_t) == 2;

namespace bf {
namespace {

#ifdef _WIN32

// Проверка существования файла/каталога без std::filesystem.
bool pathExists(const std::string &path) {
    const std::wstring wide = toUtf16(path);
    const DWORD attributes = GetFileAttributesW(wide.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES;
}

// Признак того, что последний вывод действительно ушёл через WriteConsoleW.
// Нужен для диагностики (--encoding): если в консоли «кракозябры», а вывод был
// минуя WriteConsoleW, виноват перенаправленный stdout, а не программа.
bool g_usedWriteConsoleW = false;

// Вывод в консоль настоящими Unicode-символами. WriteConsoleW не зависит от текущей
// кодовой страницы: на Server 2003 кодовой страницы 65001 (UTF-8) нет вообще, поэтому
// прежний способ «SetConsoleOutputCP(65001) + UTF-8 байты» и давал «╨▓╨╛╤Б╤Б…».
void writeConsole(const std::string &text) {
    const HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    const bool console = hOut != nullptr && hOut != INVALID_HANDLE_VALUE &&
                         GetConsoleMode(hOut, &mode) != 0;

    if (console) {
        g_usedWriteConsoleW = true;
        const std::wstring wide = toUtf16(text);
        const wchar_t *chunk = wide.c_str();
        std::size_t remaining = wide.size();
        while (remaining > 0) {
            DWORD written = 0;
            if (!WriteConsoleW(hOut, chunk, static_cast<DWORD>(remaining), &written, nullptr) ||
                written == 0) {
                break; // консоль закрыли или это не консоль — дальше писать некуда
            }
            chunk += written;
            remaining -= written;
        }
        return;
    }

    // Вывод перенаправлен в файл или канал: пишем UTF-8 байтами, чтобы файл можно было
    // открыть любым современным редактором.
    std::cout.write(text.data(), static_cast<std::streamsize>(text.size()));
    std::cout.flush();
}

#else

bool pathExists(const std::string &path) {
    struct stat info {};
    return ::stat(path.c_str(), &info) == 0;
}

void writeConsole(const std::string &text) {
    std::cout.write(text.data(), static_cast<std::streamsize>(text.size()));
    std::cout.flush();
}

#endif

std::string parentDir(const std::string &path) {
    if (path.empty()) {
        return {};
    }
    const std::size_t pos = path.find_last_of("/\\");
    if (pos == std::string::npos) {
        return {};
    }
    if (pos == 0) {
        return path.substr(0, 1); // корень "/" или "\"
    }
    return path.substr(0, pos);
}

std::string joinPath(const std::string &dir, const std::string &name) {
    if (dir.empty()) {
        return name;
    }
    const char last = dir.back();
    if (last == '/' || last == '\\') {
        return dir + name;
    }
    return dir + "/" + name;
}

// Строгая проверка UTF-8: отвергает переполненные формы, суррогаты и обрывки —
// именно по ней отличается «нормальный UTF-8» от «cp1251, прочитанной как байты».
bool isValidUtf8(const std::string &text) {
    std::size_t i = 0;
    while (i < text.size()) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::size_t extra = 0;
        std::uint32_t cp = 0;

        if (c < 0x80) {
            ++i;
            continue;
        }
        if ((c & 0xE0) == 0xC0) {
            extra = 1;
            cp = c & 0x1Fu;
        } else if ((c & 0xF0) == 0xE0) {
            extra = 2;
            cp = c & 0x0Fu;
        } else if ((c & 0xF8) == 0xF0) {
            extra = 3;
            cp = c & 0x07u;
        } else {
            return false; // 0x80..0xBF в начале или 0xF8..0xFF — уже не UTF-8
        }

        if (i + extra >= text.size()) {
            return false;
        }
        for (std::size_t k = 1; k <= extra; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (next & 0x3Fu);
        }

        const std::uint32_t minimum = extra == 1 ? 0x80u : (extra == 2 ? 0x800u : 0x10000u);
        if (cp < minimum || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
            return false;
        }

        i += extra + 1;
    }
    return true;
}

void appendUtf8(std::string &out, std::uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// Поток-обёртка: всё, что в него пишут, уходит в writeConsole и на Windows попадает
// в консоль как Unicode, а не как UTF-8 байты.
class ConsoleStreamBuf : public std::streambuf {
public:
    ConsoleStreamBuf() { buffer_.reserve(256); }

protected:
    int_type overflow(int_type ch) override {
        if (ch != traits_type::eof()) {
            buffer_.push_back(static_cast<char>(ch));
            if (ch == '\n') {
                flushLine();
            }
        }
        return traits_type::not_eof(ch);
    }

    std::streamsize xsputn(const char *data, std::streamsize count) override {
        for (std::streamsize i = 0; i < count; ++i) {
            buffer_.push_back(data[i]);
            if (data[i] == '\n') {
                flushLine();
            }
        }
        return count;
    }

    int sync() override {
        if (!buffer_.empty()) {
            flushLine();
        }
        return 0;
    }

private:
    void flushLine() {
        writeConsole(buffer_);
        buffer_.clear();
    }

    std::string buffer_;
};

} // namespace

std::ostream &consoleStream() {
    static ConsoleStreamBuf buffer;
    static std::ostream stream(&buffer);
    return stream;
}

// ---------------------------------------------------------------- преобразования

std::wstring toUtf16(const std::string &utf8) {
    std::wstring out;
    out.reserve(utf8.size());

    std::size_t i = 0;
    while (i < utf8.size()) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        std::uint32_t cp = 0;
        std::size_t extra = 0;

        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1Fu;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0Fu;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07u;
            extra = 3;
        } else {
            cp = 0xFFFD;
        }

        if (i + extra >= utf8.size()) {
            cp = 0xFFFD;
            extra = 0;
        } else {
            for (std::size_t k = 1; k <= extra; ++k) {
                cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3Fu);
            }
        }

        if (cp < 0x10000 || !kWideCharIs16Bit) {
            // wchar_t на этой платформе вмещает символ целиком.
            out.push_back(static_cast<wchar_t>(cp));
        } else {
            // wchar_t двухбайтный (Windows): символы вне BMP — суррогатной парой UTF-16.
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        }

        i += extra + 1;
    }

    return out;
}

std::string fromUtf16(const std::wstring &wide) {
    std::string out;
    out.reserve(wide.size());

    for (std::size_t i = 0; i < wide.size(); ++i) {
        std::uint32_t cp = static_cast<std::uint32_t>(wide[i]);
        if (kWideCharIs16Bit && cp >= 0xD800 && cp <= 0xDBFF && i + 1 < wide.size()) {
            const std::uint32_t low = static_cast<std::uint32_t>(wide[i + 1]);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                ++i;
            }
        }
        appendUtf8(out, cp);
    }

    return out;
}

std::string healUtf8(const std::string &text) {
    if (text.empty() || isValidUtf8(text)) {
        return text;
    }

    // Не UTF-8 — значит файл сохранён в однобайтовой кодировке. На русской Windows это
    // CP1251 («Блокнот» пишет именно её). Перекодировщик свой, а не MultiByteToWideChar
    // с CP_ACP: результат не зависит от кодовой страницы системы (на Server 2003 она
    // вполне может быть 866) и одинаков на всех платформах.
    static const std::uint16_t kCp1251High[64] = {
        0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
        0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
        0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427,
        0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
        0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437,
        0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
        0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
        0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F};
    // 0x80..0xBF: знаки препинания, Ё/ё, украинские и сербские буквы.
    static const std::uint16_t kCp1251LowHigh[64] = {
        0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021,
        0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
        0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0xFFFD, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
        0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7,
        0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
        0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7,
        0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457};

    std::string out;
    out.reserve(text.size() * 2);
    for (const char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x80) {
            out.push_back(static_cast<char>(byte));
        } else if (byte < 0xC0) {
            appendUtf8(out, kCp1251LowHigh[byte - 0x80]);
        } else {
            appendUtf8(out, kCp1251High[byte - 0xC0]);
        }
    }
    return out;
}

// ---------------------------------------------------------------- консоль и файлы

void initConsole() {
#ifdef _WIN32
    // Кодовые страницы намеренно НЕ трогаем: вывод идёт через WriteConsoleW, а ввод —
    // через ReadConsoleW, поэтому 65001 (которой в Server 2003 нет) больше не нужна.
    // Раньше здесь стоял SetConsoleOutputCP(CP_UTF8): на 2003 вызов ничего не делал,
    // консоль оставалась в cp866, и UTF-8 байты печатались как «╨▓╨╛╤Б╤Б…».
    std::ios::sync_with_stdio(true);
#endif
}

std::string executableDir() {
#ifdef _WIN32
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        const std::string dir = parentDir(fromUtf16(std::wstring(buffer, length)));
        return dir.empty() ? std::string(".") : dir;
    }
    wchar_t cwd[MAX_PATH] = {};
    if (GetCurrentDirectoryW(MAX_PATH, cwd) > 0) {
        return fromUtf16(std::wstring(cwd));
    }
    return ".";
#else
    char buffer[PATH_MAX] = {};
    const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length > 0) {
        const std::string dir = parentDir(std::string(buffer, static_cast<std::size_t>(length)));
        if (!dir.empty()) {
            return dir;
        }
    }
    char cwd[PATH_MAX] = {};
    if (::getcwd(cwd, sizeof(cwd)) != nullptr) {
        return std::string(cwd);
    }
    return ".";
#endif
}

std::string dataFileNearExe(const std::string &fileName) {
    return joinPath(executableDir(), fileName);
}

std::string findDataFile(const std::string &fileName) {
    std::vector<std::string> bases;
    const std::string exeDir = executableDir();
    if (!exeDir.empty()) {
        bases.push_back(exeDir);
        const std::string up = parentDir(exeDir);
        if (!up.empty()) {
            bases.push_back(up);
        }
    }

#ifdef _WIN32
    wchar_t cwd[MAX_PATH] = {};
    if (GetCurrentDirectoryW(MAX_PATH, cwd) > 0) {
        const std::string current = fromUtf16(std::wstring(cwd));
        bases.push_back(current);
        const std::string up = parentDir(current);
        if (!up.empty()) {
            bases.push_back(up);
        }
    }
#else
    char buf[PATH_MAX] = {};
    if (::getcwd(buf, sizeof(buf)) != nullptr) {
        bases.push_back(std::string(buf));
        const std::string up = parentDir(std::string(buf));
        if (!up.empty()) {
            bases.push_back(up);
        }
    }
#endif

    for (const std::string &base : bases) {
        const std::string candidate = joinPath(base, fileName);
        if (pathExists(candidate)) {
            return candidate;
        }
    }

    return {};
}

namespace {

// Открывает файл на чтение. На Windows путь переводится в UTF-16 и используется _wfopen:
// так кириллица в пути работает даже если ANSI-кодовая страница системы не совпадает
// с UTF-8 (а на Server 2003 она и не совпадает).
std::FILE *openForRead(const std::string &path) {
#ifdef _WIN32
    const std::wstring wide = toUtf16(path);
    return ::_wfopen(wide.c_str(), L"rb");
#else
    return std::fopen(path.c_str(), "rb");
#endif
}

} // namespace

bool readFileHead(const std::string &utf8Path,
                  std::size_t maxBytes,
                  std::vector<std::uint8_t> &bytes,
                  std::string &error)
{
    bytes.clear();
    error.clear();

    std::FILE *file = openForRead(utf8Path);
    if (file == nullptr) {
        error = "не удалось открыть файл: " + utf8Path;
        return false;
    }

    bytes.resize(maxBytes);
    const std::size_t read = std::fread(bytes.data(), 1, maxBytes, file);
    std::fclose(file);
    bytes.resize(read);
    return true;
}

bool readFileBytes(const std::string &utf8Path,
                   std::vector<std::uint8_t> &bytes,
                   std::string &error)
{
    bytes.clear();
    error.clear();

    std::FILE *file = openForRead(utf8Path);
    if (file == nullptr) {
        error = "не удалось открыть файл: " + utf8Path;
        return false;
    }

    if (std::fseek(file, 0, SEEK_END) != 0) {
        std::fclose(file);
        error = "не удалось определить размер файла: " + utf8Path;
        return false;
    }
    const long size = std::ftell(file);
    if (size < 0) {
        std::fclose(file);
        error = "не удалось определить размер файла: " + utf8Path;
        return false;
    }
    std::fseek(file, 0, SEEK_SET);

    bytes.resize(static_cast<std::size_t>(size));
    const std::size_t read = size == 0 ? 0 : std::fread(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);

    if (read != bytes.size()) {
        error = "не удалось прочитать файл целиком: " + utf8Path;
        bytes.clear();
        return false;
    }
    return true;
}

std::string readLineUtf8() {
#ifdef _WIN32
    const HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (hIn != nullptr && hIn != INVALID_HANDLE_VALUE && GetConsoleMode(hIn, &mode) != 0) {
        std::wstring line;
        wchar_t buffer[256];
        for (;;) {
            DWORD read = 0;
            if (!ReadConsoleW(hIn, buffer, sizeof(buffer) / sizeof(buffer[0]), &read, nullptr) ||
                read == 0) {
                break;
            }
            line.append(buffer, read);
            if (line.find(L'\n') != std::wstring::npos) {
                break;
            }
        }
        while (!line.empty() && (line.back() == L'\n' || line.back() == L'\r')) {
            line.pop_back();
        }
        return fromUtf16(line);
    }
#endif
    // Ввод перенаправлен (файл или канал) — читаем обычный stdin.
    std::string line;
    std::getline(std::cin, line);
    return healUtf8(line);
}

std::vector<std::string> commandLineArgs(int argc, char **argv) {
#ifdef _WIN32
    // argv в Windows-программах приходит в ANSI-кодировке, и кириллический путь к файлу
    // в ней теряется безвозвратно. GetCommandLineW даёт исходную строку в UTF-16.
    int count = 0;
    if (LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count)) {
        std::vector<std::string> result;
        result.reserve(static_cast<std::size_t>(count));
        for (int i = 0; i < count; ++i) {
            result.push_back(fromUtf16(args[i]));
        }
        LocalFree(args);
        return result;
    }
#endif
    std::vector<std::string> result;
    result.reserve(static_cast<std::size_t>(argc > 0 ? argc : 0));
    for (int i = 0; i < argc; ++i) {
        result.push_back(argv[i] != nullptr ? std::string(argv[i]) : std::string());
    }
    return result;
}

std::string consoleOutputMode() {
#ifdef _WIN32
    return g_usedWriteConsoleW ? "WriteConsoleW (Unicode)"
                               : "stdout (вывод перенаправлен, UTF-8 байтами)";
#else
    return "stdout (Linux-сборка, UTF-8)";
#endif
}

std::string buildStamp() {
    return std::string(__DATE__) + " " + __TIME__;
}

void printUtf8(const std::string &text) {
    writeConsole(text);
}

void printlnUtf8(const std::string &text) {
    writeConsole(text + "\n");
}

void pauseBeforeExit(bool quiet) {
    // Если stdin — не терминал (запуск из скрипта, перенаправление), не ждём ввода:
    // иначе программа «зависает» и мешает автоматической проверке.
#ifdef _WIN32
    if (!quiet) {
        printUtf8("\nНажмите Enter, чтобы закрыть окно...");
    }
    const HANDLE hIn = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    if (hIn == nullptr || hIn == INVALID_HANDLE_VALUE || GetConsoleMode(hIn, &mode) == 0) {
        return; // ввод перенаправлен — ждать нечего
    }
    readLineUtf8();
    if (!quiet) {
        printUtf8("\n");
    }
#else
    (void)quiet;
#endif
}

} // namespace bf
