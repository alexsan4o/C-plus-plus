//
// Общие вспомогательные функции для docBroot и mdbBroot.
//

#include "console.h"

#include <iostream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace bf {

void initConsole() {
#ifdef _WIN32
    // 65001 — UTF-8. Нужно, чтобы кириллица и пароли печатались без «кракозябр».
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    // Включаем UTF-8 для std::cout/std::cerr независимо от локали системы.
    std::ios::sync_with_stdio(true);
#endif
}

std::filesystem::path executableDir() {
    std::error_code ec;

#ifdef _WIN32
    wchar_t buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        return std::filesystem::path(buffer).parent_path();
    }
#endif

    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec) {
        return self.parent_path();
    }

    return std::filesystem::current_path(ec);
}

std::filesystem::path dataFileNearExe(const std::string &fileName) {
    return executableDir() / std::filesystem::path(fileName);
}

std::filesystem::path findDataFile(const std::string &fileName) {
    std::error_code ec;

    const std::filesystem::path nearExe = dataFileNearExe(fileName);
    if (std::filesystem::exists(nearExe, ec)) {
        return nearExe;
    }

    const std::filesystem::path inCwd = std::filesystem::current_path(ec) / fileName;
    if (!ec && std::filesystem::exists(inCwd, ec)) {
        return inCwd;
    }

    return {};
}

void printUtf8(const std::string &text) {
    std::cout << text;
    std::cout.flush();
}

void printlnUtf8(const std::string &text) {
    std::cout << text << '\n';
    std::cout.flush();
}

void pauseBeforeExit(bool quiet) {
    // Если stdin — не терминал (запуск из скрипта, перенаправление), не ждём ввода:
    // иначе программа «зависает» и мешает проверке в CI.
#ifdef _WIN32
    if (!quiet) {
        std::cout << "\nНажмите Enter, чтобы закрыть окно...";
        std::cout.flush();
    }
    if (std::cin.eof() || !std::cin.good()) {
        return;
    }
    std::string ignored;
    std::getline(std::cin, ignored);
    if (!quiet) {
        std::cout << '\n';
    }
#else
    (void)quiet;
#endif
}

} // namespace bf
