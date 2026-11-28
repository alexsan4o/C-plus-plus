//
// Общие вспомогательные функции для docBroot и mdbBroot.
//
// Без std::filesystem: на Windows Server 2003 он требует отсутствующих в системе функций.
// Пути — обычные std::string, файловая система — через Win32 API.
//

#include "console.h"

#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <limits.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace bf {
namespace {

#ifdef _WIN32
// Проверка существования файла/каталога без std::filesystem.
bool pathExists(const std::string &path) {
    const DWORD attributes = GetFileAttributesA(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES;
}
#else
bool pathExists(const std::string &path) {
    struct stat info {};
    return ::stat(path.c_str(), &info) == 0;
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

} // namespace

void initConsole() {
#ifdef _WIN32
    // 65001 — UTF-8. Нужно, чтобы кириллица и пароли печатались без «кракозябр».
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    std::ios::sync_with_stdio(true);
#endif
}

std::string executableDir() {
#ifdef _WIN32
    char buffer[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        std::string full(buffer, length);
        const std::string dir = parentDir(full);
        return dir.empty() ? std::string(".") : dir;
    }
    char cwd[MAX_PATH] = {};
    if (GetCurrentDirectoryA(MAX_PATH, cwd) > 0) {
        return std::string(cwd);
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
    char cwd[MAX_PATH] = {};
    if (GetCurrentDirectoryA(MAX_PATH, cwd) > 0) {
        bases.push_back(std::string(cwd));
        const std::string up = parentDir(std::string(cwd));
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

std::string buildStamp() {
    return std::string(__DATE__) + " " + __TIME__;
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
    // иначе программа «зависает» и мешает автоматической проверке.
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
