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

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <thread>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>   // ShellExecuteW, SHGetFolderPathW
#include <shlobj.h>     // SHGetFolderPathW (CSIDL_PERSONAL)
#include <tlhelp32.h>   // CreateToolhelp32Snapshot — процессы WINWORD.EXE

#include "console.h"

namespace bf::doc {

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
    const std::wstring widePassword = toUtf16(password);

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

// --- определение документа, который просит пароль -----------------------------
//
// Задача: после неверного пароля Word иногда не показывает диалог повторно, а просто
// закрывает документ. Чтобы продолжить перебор, документ надо открыть заново — значит,
// нужно знать его путь.
//
// Как ищем:
//   1. окно Word с непустым заголовком (во время диалога «Пароль» активного документа
//      ещё нет, но Word показывает имя файла в заголовке своего окна);
//   2. процессы WINWORD.EXE;
//   3. документы, которые эти процессы держат открытыми (список модулей процесса —
//      Word держит файл документа отображённым в память, поэтому .doc/.docx там виден).
//
// Путь к диалогу «Пароль» не привязан: диалог — отдельное окно без владельца, поэтому
// связь восстанавливается по самому Word и его открытым файлам.

struct DocCandidate {
    std::wstring path;
    bool hasModifiedTime = false;
    std::uint64_t modifiedTime = 0;
};

bool hasDocumentExtension(const std::wstring &path) {
    const std::size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) {
        return false;
    }
    std::wstring ext = path.substr(dot);
    for (wchar_t &ch : ext) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return ext == L".doc" || ext == L".docx" || ext == L".docm" || ext == L".rtf" ||
           ext == L".dot" || ext == L".dotx";
}

bool fileModifiedTime(const std::wstring &path, std::uint64_t &out) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
        return false;
    }
    out = (static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
          data.ftLastWriteTime.dwLowDateTime;
    return true;
}

// Является ли процесс Word-ом. Используется только Toolhelp (kernel32): psapi на
// Server 2003 не годится — сборка MinGW подтягивает через него K32*-функции, которых
// в kernel32 этой системы нет, и exe вообще не запустился бы.
bool isWordProcess(DWORD processId) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }

    bool found = false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID != processId) {
                continue;
            }
            std::wstring name(entry.szExeFile);
            for (wchar_t &ch : name) {
                ch = static_cast<wchar_t>(towlower(ch));
            }
            found = name == L"winword.exe" || name.find(L"winword") != std::wstring::npos;
            break;
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}

// Заголовок окна Word: Word 2003 показывает «<Имя документа> - Microsoft Word»,
// Word 2007+ — то же, но имя документа часто без расширения файла.
struct WindowSearch {
    std::wstring title;
    DWORD processId = 0;
};

BOOL CALLBACK collectWordWindow(HWND hWnd, LPARAM param) {
    auto *search = reinterpret_cast<WindowSearch *>(param);

    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    if (pid == 0) {
        return TRUE;
    }

    // Диалоги принадлежат тому же WINWORD.EXE — отсекаем их по владельцу.
    if (GetWindow(hWnd, GW_OWNER) != nullptr) {
        return TRUE;
    }

    const int length = GetWindowTextLengthW(hWnd);
    if (length <= 0) {
        return TRUE;
    }
    std::wstring title(static_cast<std::size_t>(length), L'\0');
    GetWindowTextW(hWnd, &title[0], length + 1);

    // Заголовок без имени документа («Microsoft Word») не подходит.
    if (title.size() <= std::wstring(L"Microsoft Word").size()) {
        return TRUE;
    }

    // Это Word? Проверяем по имени процесса (Toolhelp, только kernel32 —
    // psapi на Server 2003 тянет K32*-функции из нового kernel32, которых там нет).
    if (!isWordProcess(pid)) {
        return TRUE;
    }

    search->title = title;
    search->processId = pid;
    return FALSE; // нашли — дальше не перебираем
}

std::wstring wordWindowTitle() {
    WindowSearch search;
    EnumWindows(collectWordWindow, reinterpret_cast<LPARAM>(&search));
    return search.title;
}

std::vector<DocCandidate> openDocumentsOfWord() {
    std::vector<DocCandidate> candidates;

    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return candidates;
    }

    std::vector<DWORD> wordProcesses;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            std::wstring name(entry.szExeFile);
            for (wchar_t &ch : name) {
                ch = static_cast<wchar_t>(towlower(ch));
            }
            if (name.find(L"winword") != std::wstring::npos) {
                wordProcesses.push_back(entry.th32ProcessID);
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);

    for (const DWORD processId : wordProcesses) {
        // Снимок модулей процесса: Word держит открытый документ отображённым в память,
        // поэтому .doc/.docx виден в списке модулей. Всё это — функции kernel32,
        // доступные в Windows Server 2003.
        const HANDLE modules = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, processId);
        if (modules == INVALID_HANDLE_VALUE) {
            continue;
        }

        MODULEENTRY32W module{};
        module.dwSize = sizeof(module);
        if (Module32FirstW(modules, &module)) {
            do {
                std::wstring path(module.szExePath);
                if (!hasDocumentExtension(path)) {
                    continue;
                }
                DocCandidate candidate;
                candidate.path = path;
                candidate.hasModifiedTime = fileModifiedTime(path, candidate.modifiedTime);
                candidates.push_back(candidate);
            } while (Module32NextW(modules, &module));
        }
        CloseHandle(modules);
    }

    // Один и тот же документ может встретиться несколько раз — убираем повторы.
    std::sort(candidates.begin(), candidates.end(),
              [](const DocCandidate &a, const DocCandidate &b) { return a.path < b.path; });
    candidates.erase(std::unique(candidates.begin(), candidates.end(),
                                 [](const DocCandidate &a, const DocCandidate &b) {
                                     return a.path == b.path;
                                 }),
                     candidates.end());

    return candidates;
}

// Последний документ из списка недавних файлов Word (HKCU\Software\Microsoft\Office\
// <версия>\Word\File MRU). Нужен, когда документ ещё не открыт: пока Word показывает
// диалог «Пароль», файла нет ни в модулях процесса, ни в заголовке окна, но он
// почти наверняка первый в списке недавних — пользователь только что его открыл.
std::wstring lastRecentDocument() {
    for (const wchar_t *version : {L"11.0", L"12.0", L"14.0", L"15.0", L"16.0"}) {
        const std::wstring keyPath = std::wstring(L"Software\\Microsoft\\Office\\") + version +
                                     L"\\Word\\File MRU";

        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, keyPath.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
            continue;
        }

        // Элементы нумерованные (Item 1, Item 2, ...), значение — строка вида
        // «[F00000000][T01D9...][O00000000]*C:\путь\файл.doc».
        for (DWORD index = 1; index <= 20; ++index) {
            const std::wstring valueName = L"Item " + std::to_wstring(index);
            wchar_t buffer[2048] = {};
            DWORD size = sizeof(buffer);
            DWORD type = 0;
            if (RegQueryValueExW(key, valueName.c_str(), nullptr, &type,
                                 reinterpret_cast<LPBYTE>(buffer), &size) != ERROR_SUCCESS) {
                break;
            }
            if (type != REG_SZ) {
                continue;
            }

            std::wstring value(buffer);
            const std::size_t star = value.rfind(L'*');
            if (star == std::wstring::npos || star + 1 >= value.size()) {
                continue;
            }
            const std::wstring path = value.substr(star + 1);
            if (!hasDocumentExtension(path)) {
                continue;
            }
            if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
                continue; // файл удалён или дискета не вставлена
            }
            RegCloseKey(key);
            return path;
        }
        RegCloseKey(key);
    }
    return std::wstring();
}

// Ищет файл с таким именем рядом с exe, в текущем каталоге и в «Моих документах».
std::wstring resolveByName(const std::wstring &fileName) {
    std::vector<std::wstring> bases;

    wchar_t buffer[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, buffer, MAX_PATH) > 0) {
        std::wstring dir(buffer);
        const std::size_t pos = dir.find_last_of(L"\\/");
        if (pos != std::wstring::npos) {
            dir.erase(pos);
            bases.push_back(dir);
        }
    }
    if (GetCurrentDirectoryW(MAX_PATH, buffer) > 0) {
        bases.push_back(buffer);
    }
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, buffer))) {
        bases.push_back(buffer);
    }

    for (const std::wstring &base : bases) {
        const std::wstring candidate = base + L"\\" + fileName;
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return candidate;
        }
    }
    return std::wstring();
}

// Просит Word открыть документ. ShellExecuteW — самый переносимый способ: он работает
// и с Word 2003, и с более новыми версиями, и не требует знать путь к WINWORD.EXE.
bool openDocumentWithWord(const std::wstring &path) {
    const HINSTANCE result =
        ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(result) > 32;
}

// Документ, к которому относится открытый диалог «Пароль».
std::wstring g_documentPath;
// Что запомнили: путь или только имя файла из заголовка.
bool g_haveDocumentPath = false;

} // namespace

bool looksLikeWordDocument(const std::string &pathUtf8) {
    const std::size_t dot = pathUtf8.find_last_of('.');
    if (dot == std::string::npos) {
        return false;
    }
    std::string ext = pathUtf8.substr(dot);
    for (char &ch : ext) {
        ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    }
    return ext == ".doc" || ext == ".docx" || ext == ".docm" || ext == ".rtf" ||
           ext == ".dot" || ext == ".dotx";
}

void rememberPasswordDialog() {
    g_documentPath.clear();
    g_haveDocumentPath = false;

    // 1. Документ, открытый в Word прямо сейчас (виден в списке модулей процесса).
    const std::vector<DocCandidate> candidates = openDocumentsOfWord();
    if (!candidates.empty()) {
        const DocCandidate *chosen = &candidates.front();
        for (const DocCandidate &candidate : candidates) {
            if (!candidate.hasModifiedTime) {
                continue;
            }
            if (!chosen->hasModifiedTime || candidate.modifiedTime > chosen->modifiedTime) {
                chosen = &candidate; // самый свежий по времени изменения
            }
        }
        g_documentPath = chosen->path;
        g_haveDocumentPath = true;
        return;
    }

    // 2. Документ ещё не открыт (Word висит на диалоге пароля) — берём имя из заголовка.
    const std::wstring title = wordWindowTitle();
    const std::wstring suffix = L" - Microsoft Word";
    if (title.size() > suffix.size()) {
        std::wstring name = title;
        const std::size_t dash = name.rfind(L" - ");
        if (dash != std::wstring::npos) {
            name.erase(dash);
        }
        // Если в заголовке уже есть расширение — можно открывать по имени файла.
        if (hasDocumentExtension(name)) {
            const std::size_t pos = name.find_last_of(L"\\/");
            const std::wstring fileName = pos == std::wstring::npos ? name : name.substr(pos + 1);
            const std::wstring resolved = resolveByName(fileName);
            if (!resolved.empty()) {
                g_documentPath = resolved;
                g_haveDocumentPath = true;
                return;
            }
            g_documentPath = fileName; // открываем по имени — Word ищет в своих каталогах
            g_haveDocumentPath = true;
            return;
        }
    }

    // 3. Документ ещё не открыт и в заголовке его нет — берём последний из недавних.
    const std::wstring recent = lastRecentDocument();
    if (!recent.empty()) {
        g_documentPath = recent;
        g_haveDocumentPath = true;
    }
}

std::string rememberedDocumentPath() {
    return fromUtf16(g_documentPath);
}

HWND reopenPasswordDialog(int timeoutMs) {
    if (HWND existing = findPasswordDialog()) {
        return existing; // окно на месте — открывать ничего не нужно
    }

    if (g_documentPath.empty()) {
        return nullptr; // не знаем, что открывать — пусть вызывающий решает
    }

    if (!openDocumentWithWord(g_documentPath)) {
        return nullptr;
    }

    // Ждём появления диалога «Пароль»: Word открывает документ не мгновенно.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (const HWND dialog = findPasswordDialog()) {
            return dialog;
        }
        std::this_thread::sleep_for(kPollInterval);
    }

    return nullptr;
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

void TypeTextToWindow(HWND, const std::wstring &) {}

HWND findPasswordDialog() {
    return nullptr;
}

bool looksLikeWordDocument(const std::string &pathUtf8) {
    const std::size_t dot = pathUtf8.find_last_of('.');
    if (dot == std::string::npos) {
        return false;
    }
    std::string ext = pathUtf8.substr(dot);
    for (char &ch : ext) {
        ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    }
    return ext == ".doc" || ext == ".docx" || ext == ".docm" || ext == ".rtf" ||
           ext == ".dot" || ext == ".dotx";
}

// Вне Windows окна Word нет — переоткрывать нечего.
void rememberPasswordDialog() {}

std::string rememberedDocumentPath() {
    return {};
}

HWND reopenPasswordDialog(int) {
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
