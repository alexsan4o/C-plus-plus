//
// Общие вспомогательные функции для docBroot и mdbBroot.
//
// Намеренно не используется std::filesystem: на Windows Server 2003 его реализация
// обращается к GetFileInformationByHandleEx, которой в этой системе нет, и программа
// падает уже на старте. Здесь всё сделано на Win32 API, который есть и в 2003.
//
// КОДИРОВКИ. Внутри программы все строки — UTF-8, включая аргументы командной строки
// и ввод с клавиатуры. Раньше текст печатался UTF-8 байтами после SetConsoleOutputCP(65001),
// но на Windows Server 2003 кодовой страницы 65001 нет: вызов не срабатывает, консоль
// остаётся в OEM (866), и вместо русского текста получалось «╨▓╨╛╤Б╤Б╤В╨░╨╜╨╛╨▓╨╗╨╡╨╜╨╕╨╡».
// Теперь:
//   * печать — через WriteConsoleW (Unicode напрямую, буквы рисует шрифт консоли,
//     кодовая страница на вывод не влияет);
//   * ввод с клавиатуры — через ReadConsoleW;
//   * пути к файлам открываются через _wfopen, поэтому кириллица в пути не зависит
//     от ANSI-кодовой страницы системы.
//
#pragma once

#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#ifndef BROOTFORCE_CONSOLE_H
#define BROOTFORCE_CONSOLE_H

namespace bf {

// Настраивает консоль: определяет, подключена ли она к процессу, и подбирает шрифт
// с кириллицей. Вызывается первой строкой main().
void initConsole();

// Каталог, в котором лежит исполняемый файл.
std::string executableDir();

// Путь к файлу рядом с exe (для сообщений об ошибках).
std::string dataFileNearExe(const std::string &fileName);

// Ищет файл рядом с exe, затем в текущем каталоге и на уровень выше каждого из них
// (так файл находится и при запуске из cmake-build-debug, и из корня проекта).
// Возвращает пустую строку, если файл не найден.
std::string findDataFile(const std::string &fileName);

// Читает файл целиком. Путь — в UTF-8; на Windows он переводится в UTF-16 и файл
// открывается через _wfopen, поэтому кириллица в пути работает при любой ANSI-кодировке.
bool readFileBytes(const std::string &utf8Path,
                   std::vector<std::uint8_t> &bytes,
                   std::string &error);

// Читает не более maxBytes с начала файла (сигнатура, заголовок). Если файл короче,
// возвращает сколько удалось прочитать — вызывающий сам решает, это ошибка или нет.
bool readFileHead(const std::string &utf8Path,
                  std::size_t maxBytes,
                  std::vector<std::uint8_t> &bytes,
                  std::string &error);

// Читает строку с консоли и возвращает её в UTF-8 (без завершающего перевода строки).
// На Windows используется ReadConsoleW, поэтому кириллица с клавиатуры не зависит
// от кодовой страницы консоли. При перенаправлённом вводе читается stdin.
std::string readLineUtf8();

// Аргументы командной строки в UTF-8. На Windows argv приходит в ANSI-кодировке,
// а кириллический путь в ней может быть испорчен, поэтому берётся GetCommandLineW.
std::vector<std::string> commandLineArgs(int argc, char **argv);

// UTF-8 -> UTF-16 (в этой кодировке Word ждёт пароль и работают Unicode-функции Win32).
std::wstring toUtf16(const std::string &utf8);

// UTF-16 -> UTF-8.
std::string fromUtf16(const std::wstring &wide);

// Приводит текст «из внешнего мира» к UTF-8: если это уже корректный UTF-8, возвращает
// как есть; иначе считает текст ANSI/CP1251 — так читается файл, сохранённый «Блокнотом»
// на русской Windows.
std::string healUtf8(const std::string &text);

// Через что реально идёт вывод: «WriteConsoleW (Unicode)» или «stdout …».
// Показывается в docBroot --encoding, чтобы отличить проблему программы от шрифта консоли.
std::string consoleOutputMode();

// Дата/время сборки — чтобы было видно, запущен свежий exe или старый.
std::string buildStamp();

// Печать строки в UTF-8 (внутри конвертируется в Unicode для WriteConsoleW).
void printUtf8(const std::string &text);
void printlnUtf8(const std::string &text);

// Ожидание Enter перед закрытием консоли (в неинтерактивном режиме не ждёт).
// quiet = true — без подсказки (когда после вывода и так всё понятно).
void pauseBeforeExit(bool quiet = false);

// Поток, который печатает через writeConsole(): самопроверки и раньше писали в
// std::ostream, но на Windows такой поток выводил UTF-8 байтами мимо консоли,
// из-за чего их сообщения тоже превращались в «╨▓╨╛╤Б╤Б…».
std::ostream &consoleStream();

} // namespace bf

#endif // BROOTFORCE_CONSOLE_H
