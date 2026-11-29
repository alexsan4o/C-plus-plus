//
// Created by alexandr_eblan on 26.11.2026.
//
// Работа с окном ввода пароля Microsoft Word.
//
#pragma once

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
    Accepted,   // Word закрыл диалог и не показал ошибку — пароль подошёл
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

// Печатает результат попытки.
const char *describe(TryResult result);

// Похож ли путь на документ Word (по расширению). Используется и в самопроверке.
bool looksLikeWordDocument(const std::string &pathUtf8);

} // namespace bf::doc

#endif // BROOTFORCE_WORDDIALOG_H
