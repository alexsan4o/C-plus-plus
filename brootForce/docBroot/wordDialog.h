//
// Created by alexandr_eblan on 26.11.2026.
//
// Работа с окном ввода пароля Microsoft Word.
//
#pragma once

#include <cstddef>
#include <ostream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
// Заглушка для сборки вне Windows: подбор через окно Word там недоступен,
// но подбор по хэшу из файла работает на любой платформе.
using HWND = void *;
#endif

#ifndef BROOTFORCE_WORDDIALOG_H
#define BROOTFORCE_WORDDIALOG_H

namespace bf::doc {

// Результат одной попытки подбора пароля.
enum class TryResult {
    Accepted,   // Word открыл документ (в заголовке окна появилось его имя)
    Wrong,      // Word сообщил о неверном пароле (или снова его запросил)
    NoDialog,   // окно ввода пароля не найдено
    Timeout     // Word не отреагировал за отведённое время
};

// Отправляет текст в окно (фолбэк, если поле ввода не найдено).
void TypeTextToWindow(HWND hWnd, const std::wstring &text);

// Находит окно запроса пароля Word.
HWND findPasswordDialog();

// Запоминает окно Word и документ, к которому относится открытый диалог «Пароль».
// Вызывать один раз, пока диалог ещё на экране: позже восстановить связь нельзя.
// Нужно для reopenPasswordDialog(): после неверного пароля Word может закрыть не только
// диалог, но и сам документ — тогда открывать заново надо именно его.
void rememberPasswordDialog();

// Путь к запомненному документу (UTF-8). Пусто, если определить не удалось —
// тогда reopenPasswordDialog() переоткроет последний документ через список File MRU.
std::string rememberedDocumentPath();

// Открывает документ заново и возвращает окно «Пароль» на экран.
// Нужно потому, что Word не всегда показывает диалог повторно: после неверного пароля
// (или после того, как окно закрыли) он просто закрывает документ, и перебирать
// пароли становится некуда. Ожидает появления диалога до timeoutMs.
// Возвращает найденное окно или nullptr, если переоткрыть не удалось.
HWND reopenPasswordDialog(int timeoutMs = 15000);

// Пробует один пароль в найденном окне и определяет результат.
TryResult tryPassword(const std::string &password);

// Текст последнего сообщения Word об ошибке (UTF-8) — пусто, если сообщения не было.
// Печатается в журнале: на VM по нему видно, что именно ответил Word, в том числе
// «Word остановил попытки ввода неверных паролей».
std::string lastErrorText();

// Включает/выключает подробный журнал попыток (первые попытки печатаются всегда,
// чтобы в консоли было видно, что программа действительно вводит пароли).
void setVerbose(bool enabled);
bool verbose();

// Печатает результат попытки.
const char *describe(TryResult result);

// Самопроверка решения «пароль принят»: проверяет, что закрытие диалога «Пароль»
// само по себе НЕ считается успехом (именно из-за этого перебор прекращался после
// первого неверного пароля). В Linux-сборке — заглушка, в Windows-сборке работают
// проверки и печатают результат; вызывается из --selftest (в CI это Windows-раннер).
bool runWindowSelfTest(std::ostream &out);

// Строка журнала об одной попытке: «попытка 12: «qwerty» — неверный пароль (…текст Word…)».
// Печатает не каждую попытку, чтобы консоль не «залипала»: первые пять, каждую сотую
// и всё, что не «неверный пароль».
void logAttempt(std::size_t attempt, const std::string &password, TryResult result);

// Похож ли путь на документ Word (по расширению). Используется и в самопроверке.
bool looksLikeWordDocument(const std::string &pathUtf8);

} // namespace bf::doc

#endif // BROOTFORCE_WORDDIALOG_H
