//
// Created by alexandr_eblan on 26.11.2026.
//

#include "brootForceWithMask.h"

std::string formatBase(std::string base) {
    if (base.empty()) return base;
    base[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(base[0])));
    for (size_t i = 1; i < base.size(); ++i) {
        base[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(base[i])));
    }
    return base;
}

int generateMaskedPassword(const std::string& rawSurname) {
    if (rawSurname.empty()) {
        throw std::invalid_argument("Фамилия не может быть пустой");
        return -1;
    }

    static std::mt19937 gen(std::random_device{}());
    static std::unordered_set<std::string> usedPasswords;

    // Генерируем число от 0 до 9999 для 4-значного суффикса
    std::uniform_int_distribution<int> numDist(0, 9999);
    std::string prefix = formatBase(rawSurname);

    // Всего существует ровно 10 000 уникальных комбинаций
    const int maxAttempts = 50000;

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
        int suffixNum = numDist(gen);

        // Форматируем число с ведущими нулями (например, 42 -> "0042")
        char digits[5];
        std::snprintf(digits, sizeof(digits), "%04d", suffixNum);

        std::string password = prefix + digits;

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
    throw std::runtime_error("Все 10 000 возможных комбинаций уже сгенерированы");
    return 2;
}


