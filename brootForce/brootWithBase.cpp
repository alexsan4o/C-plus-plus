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

    for (int i = 0; i < 30; ++i) {
        Sleep(100);
        HWND hErrorBox = FindWindowW(L"#32770", L"Microsoft Office Word");
        if (hErrorBox) {
            std::wcout << L"Result: Wrong Password" << std::endl;
            HWND hOkBtn = FindWindowExW(hErrorBox, nullptr, L"Button", L"OK");
            if (hOkBtn) SendMessageW(hOkBtn, BM_CLICK, 0, 0);
            continue;
        }
        if (!IsWindow(hPwdDialog)) {
            std::wcout << "Password: " << pass.c_str() << std::endl;
            return 0;
        }
    }
    std::wcout << L"TimeOut" << std::endl;
    std::wcout << L"Password do not include into the Base Password list" << std::endl;
    return -1;
}
