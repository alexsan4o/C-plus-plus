//
// Общие вспомогательные функции для docBroot и mdbBroot.
//
// Намеренно не используется std::filesystem: на Windows Server 2003 его реализация
// обращается к GetFileInformationByHandleEx, которой в этой системе нет, и программа
// падает уже на старте. Здесь всё сделано на Win32 API, который есть и в 2003.
//
#pragma once

#include <string>
#include <vector>

#ifndef BROOTFORCE_CONSOLE_H
#define BROOTFORCE_CONSOLE_H

namespace bf {

// Настраивает консоль Windows на UTF-8, чтобы корректно печатались кириллица и пароли.
void initConsole();

// Каталог, в котором лежит исполняемый файл.
std::string executableDir();

// Путь к файлу рядом с exe (для сообщений об ошибках).
std::string dataFileNearExe(const std::string &fileName);

// Ищет файл рядом с exe, затем в текущем каталоге и на уровень выше каждого из них
// (так файл находится и при запуске из cmake-build-debug, и из корня проекта).
// Возвращает пустую строку, если файл не найден.
std::string findDataFile(const std::string &fileName);

// Дата/время сборки — чтобы было видно, запущен свежий exe или старый.
std::string buildStamp();

// Печать строки в UTF-8.
void printUtf8(const std::string &text);
void printlnUtf8(const std::string &text);

// Ожидание Enter перед закрытием консоли (в неинтерактивном режиме не ждёт).
// quiet = true — без подсказки (когда после вывода и так всё понятно).
void pauseBeforeExit(bool quiet = false);

} // namespace bf

#endif // BROOTFORCE_CONSOLE_H
