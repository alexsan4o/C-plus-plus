//
// Created by alexandr_eblan on 26.11.2026.
//

#include "brootWithRandPass.h"

// static void TypeTextToWindow(HWND hWnd, const std::string& text) {
//     SetForegroundWindow(hWnd);
//     SetFocus(hWnd);
//     for (const wchar_t c : text) {
//         SendMessage(hWnd, WM_CHAR, c, 0);
//     }
// }

int brootWithUniqPswd(const std::vector<char>& alphabet) {
    const int minLen = 0, maxLen = 15;
    if (alphabet.empty()) {
        throw std::invalid_argument("Некорректные параметры генератора");
    }

    // Инициализируются один раз при первом вызове функции
    static std::mt19937 gen(std::random_device{}());
    static std::unordered_set<std::string> usedPasswords;

    std::uniform_int_distribution<int> lengthDist(minLen, maxLen);
    std::uniform_int_distribution<size_t> charDist(0, alphabet.size() - 1);

    const int maxAttempts = 100000;

    HWND hPwdDialog = FindWindowW(nullptr, L"Пароль");
    if (!hPwdDialog) {
        std::wcout << L"Окно не найдено!!";
        return 1;
    }

    HWND hEdit = FindWindowExW(hPwdDialog, nullptr, L"RichEdit20W", nullptr);
    if (!hEdit) {
        hEdit = FindWindowExW(hPwdDialog, nullptr, L"EDTBX", nullptr);
    }

    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        int length = lengthDist(gen);
        std::string password;
        password.reserve(length);

        for (int i = 0; i < length; ++i) {
            password.push_back(alphabet[charDist(gen)]);
        }

        // Проверяем уникальность и сохраняем пароль в историю
        if (usedPasswords.insert(password).second) {
            if (hEdit) {
                try {
                    SendMessageW(hEdit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(password.c_str()));
                }
                catch (const std::exception& e) {
                    std::cout << e.what() << std::endl;
                    TypeTextToWindow(hPwdDialog, password);
                }
                PostMessageW(hEdit, WM_KEYDOWN, VK_RETURN, 0);
                PostMessageW(hEdit, WM_KEYUP, VK_RETURN, 0);
            } else {
                TypeTextToWindow(hPwdDialog, password);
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
                    std::wcout << "Password: " << password.c_str() << std::endl;
                    return 0;
                }
            }
            std::wcout << L"TimeOut" << std::endl;
        }
    }

    throw std::runtime_error("Не удалось сгенерировать уникальный пароль: лимит попыток исчерпан");
    return -1;
}
