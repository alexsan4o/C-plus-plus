//
// Общие вспомогательные функции для docBroot и mdbBroot.
//
#pragma once

#include <filesystem>
#include <string>

#ifndef BROOTFORCE_CONSOLE_H
#define BROOTFORCE_CONSOLE_H

namespace bf {

// Настраивает консоль Windows на UTF-8, чтобы корректно печатались кириллица и пароли.
void initConsole();

// Каталог, в котором лежит исполняемый файл (а не текущий каталог процесса).
std::filesystem::path executableDir();

// Ищет файл рядом с exe, затем в текущем каталоге и в их родительских каталогах
// (так файл находится и при запуске из cmake-build-debug, и из корня проекта).
// Возвращает пустой путь, если файл не найден.
std::filesystem::path findDataFile(const std::string &fileName);

// Путь к файлу рядом с exe (для сообщений об ошибках).
std::filesystem::path dataFileNearExe(const std::string &fileName);

// Печать строки в UTF-8.
void printUtf8(const std::string &text);
void printlnUtf8(const std::string &text);

// Дата/время сборки — чтобы было видно, запущен свежий exe или старый.
std::string buildStamp();

// Ожидание Enter перед закрытием консоли (в неинтерактивном режиме не ждёт).
// quiet = true — без подсказки (когда после вывода и так всё понятно).
void pauseBeforeExit(bool quiet = false);

} // namespace bf

#endif // BROOTFORCE_CONSOLE_H
