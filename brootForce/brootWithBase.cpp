//
// Created by alexandr_eblan on 26.11.2026.
//

#include "brootWithBase.h"

void TypeTextToWindow(HWND hWnd, const std::string& text) {
    SetForegroundWindow(hWnd);
    SetFocus(hWnd);
    for (const wchar_t c : text) {
        SendMessage(hWnd, WM_CHAR, static_cast<WPARAM>(c), 0);
    }
}

int tryBrootWithBase(const std::string& pass) {
    HWND hPwdDialog = FindWindowW(nullptr, L"Пароль");
    if (!hPwdDialog) {
        std::wcout << L"Окно не найдено!!";
        return 1;
    }

    HWND hEdit = FindWindowExW(hPwdDialog, nullptr, L"RichEdit20W", nullptr);
    if (!hEdit) {
        hEdit = FindWindowExW(hPwdDialog, nullptr, L"EDTBX", nullptr);
    }
    if (hEdit) {
        try {
            SendMessageW(hEdit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(pass.c_str()));
        }
        catch (const std::exception& e) {
            std::cout << e.what() << std::endl;
            TypeTextToWindow(hPwdDialog, pass);
        }
        PostMessageW(hEdit, WM_KEYDOWN, VK_RETURN, 0);
        PostMessageW(hEdit, WM_KEYUP, VK_RETURN, 0);
    } else {
        TypeTextToWindow(hPwdDialog, pass);
        PostMessageW(hEdit, WM_KEYDOWN, VK_RETURN, 0);
        PostMessageW(hEdit, WM_KEYUP, VK_RETURN, 0);
    }

    // Ищем диалог с сообщением о неверном пароле. Он может быть как отдельным
    // окном Word, так и дочерним окном самого диалога ввода пароля.
    const auto findPasswordError = [hPwdDialog]() -> HWND {
        static const wchar_t* const errorCaptions[] = {
            L"Microsoft Office Word",
            L"Microsoft Word"
        };

        for (const wchar_t* caption : errorCaptions) {
            if (const HWND hWordError = FindWindowW(L"#32770", caption)) {
                return hWordError;
            }
        }

        if (hPwdDialog && IsWindow(hPwdDialog)) {
            return FindWindowExW(hPwdDialog, nullptr, L"#32770", nullptr);
        }

        return nullptr;
    };

    constexpr DWORD pollIntervalMs = 100;   // период опроса состояния окон
    constexpr DWORD waitAfterSubmitMs = 3000; // столько ждём реакции на пароль
    constexpr DWORD errorBoxGraceMs = 500;  // время на появление окна ошибки

    const auto closeErrorBox = [](HWND hErrorBox) {
        HWND hOkBtn = FindWindowExW(hErrorBox, nullptr, L"Button", L"OK");
        if (!hOkBtn) {
            hOkBtn = FindWindowExW(hErrorBox, nullptr, L"Button", nullptr);
        }
        if (hOkBtn) {
            SendMessageW(hOkBtn, BM_CLICK, 0, 0);
        }
    };

    const DWORD deadline = GetTickCount() + waitAfterSubmitMs;

    while (GetTickCount() < deadline) {
        Sleep(pollIntervalMs);

        if (const HWND hErrorBox = findPasswordError()) {
            std::wcout << L"Result: Wrong Password" << std::endl;
            closeErrorBox(hErrorBox);
            // Пароль отклонён — сразу сообщаем об ошибке, не дожидаясь таймаута.
            return 1;
        }

        if (!IsWindow(hPwdDialog)) {
            // Окно пароля закрылось. Но перед закрытием Word мог успеть показать
            // окно с ошибкой, поэтому проверяем ещё раз, дав ему немного времени.
            Sleep(errorBoxGraceMs);

            if (const HWND hLateErrorBox = findPasswordError()) {
                std::wcout << L"Result: Wrong Password" << std::endl;
                closeErrorBox(hLateErrorBox);
                return 1;
            }

            // Word снова просит пароль — значит предыдущий не подошёл.
            if (FindWindowW(nullptr, L"Пароль")) {
                std::wcout << L"Result: Wrong Password" << std::endl;
                return 1;
            }

            // Ни окна пароля, ни окна ошибки — пароль принят.
            std::wcout << L"Password: " << pass.c_str() << std::endl;
            return 0;
        }
    }
    std::wcout << L"TimeOut" << std::endl;
    std::wcout << L"Password do not include into the Base Password list" << std::endl;
    return -1;
}
