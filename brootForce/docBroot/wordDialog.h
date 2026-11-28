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

// Переводит строку в UTF-16LE: символы Word ждёт именно в этой кодировке.
std::wstring toWide(const std::string &text);

// Отправляет текст в окно (фолбэк, если поле ввода не найдено).
void TypeTextToWindow(HWND hWnd, const std::wstring &text);

// Находит окно запроса пароля Word.
HWND findPasswordDialog();

// Пробует один пароль в найденном окне и определяет результат.
TryResult tryPassword(const std::string &password);

// Печатает результат попытки.
const char *describe(TryResult result);

} // namespace bf::doc

#endif // BROOTFORCE_WORDDIALOG_H
