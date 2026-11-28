//
// Created by alexandr_eblan on 26.11.2026.
//
// Работа с окном ввода пароля Microsoft Word.
//
// Что исправлено по сравнению с исходной версией:
//   1. успехом считалось простое исчезновение окна «Пароль» — теперь окно ошибки
//      ищется в нескольких вариантах, а перед объявлением успеха происходит повторная
//      проверка (окно ошибки / повторный запрос пароля);
//   2. неверный пароль больше не возвращается как найденный;
//   3. пароль отправляется в UTF-16LE (раньше байты строки отправлялись как wchar_t —
//      для паролей с не-ASCII символами это давало мусор);
//   4. если поле ввода не найдено, Enter отправляется в окно диалога, а не в nullptr.
//
// Вне Windows окон Word нет, поэтому эта часть заменена заглушками: подбор через Word
// там недоступен, но подбор по хэшу из файла (docPasswordHash.cpp) работает везде.
//

#include "wordDialog.h"

#if defined(_WIN32)

#include <chrono>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace bf::doc {

std::wstring toWide(const std::string &text);

namespace {

// Сколько ждать реакции Word на введённый пароль.
constexpr auto kWaitAfterSubmit = std::chrono::milliseconds(3000);
// Период опроса состояния окон.
constexpr auto kPollInterval = std::chrono::milliseconds(50);
// Сколько дать Word на появление окна ошибки после закрытия диалога.
constexpr auto kErrorBoxGrace = std::chrono::milliseconds(250);
// Word может гасить окно ошибки дольше, чем закрывается диалог, поэтому после успеха
// выжидаем дополнительно и проверяем ещё раз.
constexpr auto kAcceptedConfirm = std::chrono::milliseconds(300);

// Заголовки окон, в которых Word сообщает о неверном пароле.
const wchar_t *const kErrorCaptions[] = {
    L"Microsoft Office Word",
    L"Microsoft Word",
};

HWND findErrorBox(HWND passwordDialog) {
    for (const wchar_t *caption : kErrorCaptions) {
        if (const HWND hError = FindWindowW(L"#32770", caption)) {
            return hError;
        }
    }

    // В некоторых версиях сообщение о неверном пароле — дочерний диалог окна «Пароль».
    if (passwordDialog && IsWindow(passwordDialog)) {
        return FindWindowExW(passwordDialog, nullptr, L"#32770", nullptr);
    }

    return nullptr;
}

// Закрывает окно с сообщением о неверном пароле.
void closeErrorBox(HWND hErrorBox) {
    HWND hOk = FindWindowExW(hErrorBox, nullptr, L"Button", L"OK");
    if (!hOk) {
        hOk = FindWindowExW(hErrorBox, nullptr, L"Button", nullptr);
    }
    if (hOk) {
        SendMessageW(hOk, BM_CLICK, 0, 0);
    }
}

// Поле ввода пароля: в разных версиях Word это RichEdit20W или EDTBX.
HWND findPasswordEdit(HWND passwordDialog) {
    if (HWND hEdit = FindWindowExW(passwordDialog, nullptr, L"RichEdit20W", nullptr)) {
        return hEdit;
    }
    return FindWindowExW(passwordDialog, nullptr, L"EDTBX", nullptr);
}

void submitPassword(HWND passwordDialog, const std::string &password) {
    const std::wstring widePassword = toWide(password);

    if (HWND hEdit = findPasswordEdit(passwordDialog)) {
        SendMessageW(hEdit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(widePassword.c_str()));
        PostMessageW(hEdit, WM_KEYDOWN, VK_RETURN, 0);
        PostMessageW(hEdit, WM_KEYUP, VK_RETURN, 0);
        return;
    }

    // Поле ввода не найдено — печатаем символы в само окно диалога
    // и отправляем Enter туда же (раньше Enter уходил в nullptr).
    TypeTextToWindow(passwordDialog, widePassword);
    PostMessageW(passwordDialog, WM_KEYDOWN, VK_RETURN, 0);
    PostMessageW(passwordDialog, WM_KEYUP, VK_RETURN, 0);
}

} // namespace

std::wstring toWide(const std::string &text) {
    // Пароли в этом проекте — ASCII/UTF-8; для UTF-8 выполняем полноценное преобразование.
    std::wstring out;
    out.reserve(text.size());

    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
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

        if (i + extra >= text.size()) {
            cp = 0xFFFD;
            extra = 0;
        } else {
            for (std::size_t k = 1; k <= extra; ++k) {
                cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
            }
        }

        if (cp < 0x10000) {
            out.push_back(static_cast<wchar_t>(cp));
        } else {
            cp -= 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
        }

        i += extra + 1;
    }

    return out;
}

void TypeTextToWindow(HWND hWnd, const std::wstring &text) {
    SetForegroundWindow(hWnd);
    SetFocus(hWnd);
    for (const wchar_t c : text) {
        SendMessageW(hWnd, WM_CHAR, static_cast<WPARAM>(c), 0);
    }
}

HWND findPasswordDialog() {
    // Диалог запроса пароля на документ Word называется «Пароль».
    return FindWindowW(nullptr, L"Пароль");
}

TryResult tryPassword(const std::string &password) {
    const HWND hDialog = findPasswordDialog();
    if (!hDialog) {
        return TryResult::NoDialog;
    }

    submitPassword(hDialog, password);

    const auto deadline = std::chrono::steady_clock::now() + kWaitAfterSubmit;
    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(kPollInterval);

        if (const HWND hError = findErrorBox(hDialog)) {
            closeErrorBox(hError);
            return TryResult::Wrong;
        }

        if (!IsWindow(hDialog)) {
            // Диалог закрылся. Перед объявлением успеха даём Word время показать ошибку
            // и проверяем, не запрашивает ли он пароль снова.
            std::this_thread::sleep_for(kErrorBoxGrace);

            if (const HWND hLateError = findErrorBox(hDialog)) {
                closeErrorBox(hLateError);
                return TryResult::Wrong;
            }

            if (findPasswordDialog()) {
                return TryResult::Wrong; // Word снова просит пароль — предыдущий не подошёл
            }

            // Финальное подтверждение: окно ошибки могло появиться с задержкой.
            std::this_thread::sleep_for(kAcceptedConfirm);
            if (const HWND hDelayedError = findErrorBox(nullptr)) {
                closeErrorBox(hDelayedError);
                return TryResult::Wrong;
            }
            if (findPasswordDialog()) {
                return TryResult::Wrong;
            }

            return TryResult::Accepted;
        }
    }

    return TryResult::Timeout;
}

const char *describe(TryResult result) {
    switch (result) {
    case TryResult::Accepted:
        return "пароль принят";
    case TryResult::Wrong:
        return "неверный пароль";
    case TryResult::NoDialog:
        return "окно ввода пароля не найдено";
    case TryResult::Timeout:
        return "Word не ответил за отведённое время";
    }
    return "неизвестный результат";
}

} // namespace bf::doc

#else // ---------------------------------------------------------------- не-Windows

namespace bf::doc {

std::wstring toWide(const std::string &text) {
    std::wstring out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

void TypeTextToWindow(HWND, const std::wstring &) {}

HWND findPasswordDialog() {
    return nullptr;
}

TryResult tryPassword(const std::string &) {
    return TryResult::NoDialog;
}

const char *describe(TryResult result) {
    switch (result) {
    case TryResult::Accepted:
        return "пароль принят";
    case TryResult::Wrong:
        return "неверный пароль";
    case TryResult::NoDialog:
        return "окно ввода пароля не найдено";
    case TryResult::Timeout:
        return "Word не ответил за отведённое время";
    }
    return "неизвестный результат";
}

} // namespace bf::doc

#endif // _WIN32
