//
// Created by alexandr_eblan on 26.11.2026.
//
// Работа с окном ввода пароля Microsoft Word.
//
// Главное правило: ЛЮБОЕ закрытие диалога «Пароль» после ввода пароля считается
// НЕВЕРНЫМ паролем, кроме одного случая — Word открыл документ и показал его окно.
// Раньше успех определялся по «не появилось окно ошибки», и на VM это давало ложное
// «пароль найден» после первого же неверного пароля: окно ошибки там называется иначе,
// а диалог «Пароль» Word просто закрывал (иногда вместе с документом).
//
// Что исправлено по сравнению с исходной версией:
//   1. успехом считалось простое исчезновение окна «Пароль» — теперь успех требует
//      ДОКАЗАТЕЛЬСТВА: документ открылся (окно Word с заголовком документа), а любое
//      другое закрытие диалога = неверный пароль;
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
// Сколько ждать реакции Word на введённый пароль. Реакция (сообщение об ошибке или
// закрытие диалога) приходит за 100-300 мс; ждать все 3 секунды на каждую попытку
// бессмысленно — на 1000 попыток это почти час простоя.
constexpr auto kWaitAfterSubmit = std::chrono::milliseconds(3000);
// Минимальная пауза перед проверкой: даём Word время начать обработку ввода.
constexpr auto kMinWaitBeforeCheck = std::chrono::milliseconds(100);
// После появления сообщения об ошибке ждём, пока оно закроется: остаток времени
// от kWaitAfterSubmit — но не дольше этого предела.
constexpr auto kMaxWaitForBoxClose = std::chrono::milliseconds(1500);
// Сколько ждать сообщение об ошибке ПОСЛЕ того, как диалог закрылся: на VM Word
// показывает его с задержкой (раньше программа успевала решить, что ошибки нет).
// Сколько ждать сообщение, если диалог закрылся САМ (на VM Word так делает после
// первого пароля). Обычно сообщение появляется за 100-300 мс.
constexpr auto kWaitErrorAfterClose = std::chrono::milliseconds(2000);
// Период опроса состояния окон.
constexpr auto kPollInterval = std::chrono::milliseconds(50);
// Сколько дать Word на появление окна ошибки после закрытия диалога.
// Word может гасить окно ошибки дольше, чем закрывается диалог, поэтому после успеха
// выжидаем дополнительно и проверяем ещё раз.


// «Пароль неверный» Word показывает модальным диалогом с одной кнопкой OK. Заголовок
// зависит от версии и языка системы («Microsoft Office Word», «Microsoft Word»,
// «Word», «Неверный пароль»...), поэтому окно ищется НЕ по заголовку, а по структуре:
// диалог (#32770) с единственной кнопкой, который на экране прямо сейчас. Диалог
// «Пароль» в список не попадает — у него, кроме OK, есть «Отмена».
// Есть ли у окна поле ввода пароля (RichEdit/EDTBX) — так опознаётся диалог «Пароль».
// Окно-сообщение Word (не диалог «Пароль» и не главное окно Word).
//
// ВАЖНО: кнопок может быть ДВЕ. На Windows Server 2003 / Word 2003 сообщение
// «Указан неверный пароль…» содержит «Показать справку >>» и «OK» — проверка
// «ровно одна кнопка» его пропускала, и программа считала, что ошибки нет.
std::wstring toLowerWide(std::wstring text) {
    for (wchar_t &ch : text) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return text;
}

// Путь к документу из текста сообщения Word.
//
// Word 2003 сам пишет его в сообщении: «Указан неверный пароль. Не удается открыть
// документ. (C:\Рабочий стол\Зашифрован.doc)». Это самый надёжный источник пути:
// документ ещё не открыт, поэтому его нет ни в модулях процесса, ни в заголовке окна,
// а в списке недавних он может отсутствовать.
//
// Разбор без обращений к диску (поэтому проверяется в --selftest):
//   1. ищем расширение документа;
//   2. начало пути — либо сразу за разделителем, либо от шаблона «X:\» (диск + двоеточие),
//      что спасает пути с пробелами («Рабочий стол») и текст перед ними.
std::wstring extractDocumentPathFromText(const std::wstring &text) {
    if (text.empty()) {
        return std::wstring();
    }

    const std::wstring lower = toLowerWide(text);
    const wchar_t *const kExtensions[] = {L".docx", L".docm", L".dotx", L".doc", L".rtf", L".dot"};

    // Собираем ВСЕ хвосты найденных расширений, а затем перебираем их от самого
    // длинного: иначе «.docx» обрезалось бы до «.doc». Если путь только один
    // (обычный случай), перебор просто вернёт его.
    struct Hit {
        std::size_t end;   // позиция сразу за расширением
        std::size_t begin; // начало найденного расширения (для отсечения «.doc» в «.docx»)
    };
    std::vector<Hit> hits;

    for (const wchar_t *ext : kExtensions) {
        const std::size_t extLength = wcslen(ext);
        for (std::size_t pos = lower.find(ext); pos != std::wstring::npos;
             pos = lower.find(ext, pos + 1)) {
            const std::size_t end = pos + extLength;
            if (end > lower.size()) {
                continue;
            }
            if (end < lower.size() && iswalnum(lower[end])) {
                continue; // «.doc» внутри «.docx»
            }
            hits.push_back(Hit{end, pos});
        }
    }

    if (hits.empty()) {
        return std::wstring();
    }

    // Перебираем от самого длинного варианта (последнего хвоста).
    std::sort(hits.begin(), hits.end(),
              [](const Hit &a, const Hit &b) { return a.end > b.end; });

    const auto isPathChar = [](wchar_t ch) {
        switch (ch) {
        case L'(':
        case L')':
        case L'<':
        case L'>':
        case L'"':
        case L'\'':
        case L'\n':
        case L'\r':
        case L'\t':
        case L',':
        case L';':
        case L'*':
        case L'|':
            return false;
        default:
            return true;
        }
    };

    for (const Hit &hit : hits) {
        // Начало пути — ближайший шаблон «X:\» перед расширением. Он спасает пути
        // с пробелами («Рабочий стол») и отсекает текст перед путём.
        std::size_t start = std::wstring::npos;
        for (std::size_t i = hit.begin; i-- > 0;) {
            if (i + 2 < hit.begin + 1 && lower[i + 1] == L':' && lower[i + 2] == L'\\' &&
                iswalpha(lower[i])) {
                start = i;
                break;
            }
            if (i == 0) {
                break;
            }
        }

        if (start == std::wstring::npos) {
            // Шаблона нет — берём от разделителя (относительный путь).
            start = hit.begin;
            while (start > 0 && isPathChar(lower[start - 1])) {
                --start;
            }
        }

        std::wstring path = text.substr(start, hit.end - start);
        if (!path.empty()) {
            return path;
        }
    }

    return std::wstring();
}

// Проверяемая отдельно (в --selftest) часть опознания окна-сообщения.
// Окно-сообщение Word.
//
// Правило выведено по фактической диагностике с Windows Server 2003 / Word 2003:
//     класс=#32770 заголовок="Microsoft Office Word" кнопок=3 поле=да видно=да
// То есть у сообщения ТРИ кнопки («Показать справку >>», «OK» и скрытая) и ЕСТЬ поле
// ввода — поэтому прежние проверки «ровно одна кнопка» и «нет поля ввода» его
// отбрасывали, и программа не видела ответ Word вообще.
//
// Надёжный признак — заголовок: сообщение Word всегда озаглавлено его именем
// («Microsoft Word», «Microsoft Office Word»), а диалог запроса пароля — «Пароль».
bool messageBoxShapeLooksLikeError(const wchar_t *className, const wchar_t *title,
                                   int buttonCount, bool visible) {
    if (className == nullptr || lstrcmpiW(className, L"#32770") != 0) {
        return false;
    }
    (void)visible; // скрытое окно тоже ответ: Word может показать его за другим окном

    if (title == nullptr || title[0] == L'\0') {
        return false;
    }
    if (lstrcmpiW(title, L"Пароль") == 0) {
        return false; // это сам диалог запроса пароля
    }

    // Заголовок содержит имя Word — это сообщение Word (версии и языки дают разные
    // варианты: «Microsoft Word», «Microsoft Office Word», просто «Word»).
    const std::wstring lowerTitle = toLowerWide(title);
    if (lowerTitle.find(L"word") != std::wstring::npos) {
        return buttonCount >= 1;
    }

    // Запасной вариант: сообщение о пароле по-русски («Неверный пароль»).
    return lowerTitle.find(L"пароль") != std::wstring::npos && buttonCount >= 1;
}

// Мягкое правило: любой диалог #32770, кроме диалога «Пароль». Нужно как запасной
// вариант, если заголовок не содержит имени Word (другая локализация).
bool messageBoxLooksLikeError(const wchar_t *className, const wchar_t *title,
                              int buttonCount) {
    if (className == nullptr || lstrcmpiW(className, L"#32770") != 0) {
        return false;
    }
    if (title != nullptr && lstrcmpiW(title, L"Пароль") == 0) {
        return false;
    }
    return buttonCount >= 1;
}

// Кнопки и поля ввода в окне — считаются один раз, для диагностики и решения.
struct DialogContent {
    int buttons = 0;
    bool hasEdit = false;
    DWORD processId = 0;
    std::wstring className;
    std::wstring title;
};

DialogContent inspectDialog(HWND hWnd) {
    DialogContent content;

    wchar_t className[128] = {};
    if (GetClassNameW(hWnd, className, 128) > 0) {
        content.className = className;
    }

    const int titleLength = GetWindowTextLengthW(hWnd);
    if (titleLength > 0) {
        std::wstring title(static_cast<std::size_t>(titleLength) + 1, L'\0');
        GetWindowTextW(hWnd, &title[0], titleLength + 1);
        title.resize(static_cast<std::size_t>(titleLength));
        content.title = title;
    }

    HWND child = nullptr;
    while ((child = FindWindowExW(hWnd, child, nullptr, nullptr)) != nullptr) {
        wchar_t childClass[128] = {};
        if (GetClassNameW(child, childClass, 128) == 0) {
            continue;
        }
        if (lstrcmpiW(childClass, L"Button") == 0) {
            ++content.buttons;
        } else if (lstrcmpiW(childClass, L"Edit") == 0 ||
                   lstrcmpiW(childClass, L"RichEdit20W") == 0 ||
                   lstrcmpiW(childClass, L"EDTBX") == 0) {
            content.hasEdit = true;
        }
    }

    GetWindowThreadProcessId(hWnd, &content.processId);
    return content;
}

bool isMessageBoxWindow(HWND hWnd, bool strict) {
    if (!hWnd || !IsWindow(hWnd)) {
        return false;
    }

    const DialogContent content = inspectDialog(hWnd);
    const bool visible = IsWindowVisible(hWnd) != FALSE;

    if (strict) {
        return messageBoxShapeLooksLikeError(content.className.c_str(), content.title.c_str(),
                                             content.buttons, visible);
    }
    return messageBoxLooksLikeError(content.className.c_str(), content.title.c_str(),
                                    content.buttons);
}

// PID первого найденного WINWORD.EXE (через Toolhelp, без psapi).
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

DWORD firstWordProcessId() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return 0;
    }

    DWORD found = 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            std::wstring name(entry.szExeFile);
            for (wchar_t &ch : name) {
                ch = static_cast<wchar_t>(towlower(ch));
            }
            if (name.find(L"winword") != std::wstring::npos) {
                found = entry.th32ProcessID;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return found;
}

struct MessageBoxSearch {
    HWND owner = nullptr;
    bool requireOwner = false;
    DWORD processId = 0;
    bool strict = true;
    HWND found = nullptr;
};

// Сообщение принимаем, если оно принадлежит Word (по возможности — тот же процесс),
// либо модально диалогу «Пароль». Требование «владелец = диалог» оказалось слишком
// строгим: на Windows Server 2003 / Word 2003 сообщение принадлежит главному окну
// Word, и программа его просто не видела — окно висело на экране, путь из его текста
// не брался, а перебор обрывался.
BOOL CALLBACK collectMessageBox(HWND hWnd, LPARAM param) {
    auto *state = reinterpret_cast<MessageBoxSearch *>(param);

    if (!IsWindow(hWnd) || !isMessageBoxWindow(hWnd, state->strict)) {
        return TRUE;
    }

    if (state->requireOwner) {
        if (GetWindow(hWnd, GW_OWNER) != state->owner) {
            return TRUE;
        }
    } else if (state->processId != 0) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hWnd, &pid);
        if (pid != state->processId) {
            return TRUE;
        }
    }

    state->found = hWnd;
    return FALSE;
}

// Сообщение Word, относящееся к текущей попытке. Поиск идёт по окнам всех процессов
// Word, без привязки к владельцу.
// Поиск среди ВСЕХ окон верхнего уровня: фильтр по процессу Word делается в callback.
struct AnyMessageBoxSearch {
    bool strict = true;
    HWND found = nullptr;
};

BOOL CALLBACK collectAnyMessageBox(HWND hWnd, LPARAM param) {
    auto *state = reinterpret_cast<AnyMessageBoxSearch *>(param);

    if (!IsWindow(hWnd) || !isMessageBoxWindow(hWnd, state->strict)) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    if (pid == 0 || !isWordProcess(pid)) {
        return TRUE;
    }

    state->found = hWnd;
    return FALSE;
}

HWND findErrorMessageBox(bool strict) {
    // 1. Окна того же процесса Word — самый точный вариант.
    const DWORD pid = firstWordProcessId();
    if (pid != 0) {
        MessageBoxSearch byProcess;
        byProcess.processId = pid;
        byProcess.strict = strict;
        EnumWindows(collectMessageBox, reinterpret_cast<LPARAM>(&byProcess));
        if (byProcess.found) {
            return byProcess.found;
        }
    }

    // 2. Любой диалог нужного вида, но обязательно принадлежащий WINWORD.EXE.
    AnyMessageBoxSearch any;
    any.strict = strict;
    EnumWindows(collectAnyMessageBox, reinterpret_cast<LPARAM>(&any));
    return any.found;
}

HWND findErrorBox(HWND passwordDialog = nullptr) {
    (void)passwordDialog;
    // Сначала строгое правило (заголовок с именем Word), затем мягкое.
    if (HWND hError = findErrorMessageBox(true)) {
        return hError;
    }
    return findErrorMessageBox(false);
}

// Закрывает сообщение Word. Если кнопка не найдена (диалог без кнопок, «зависшее»
// окно), окно закрывается принудительно: иначе оно останется на экране и будет
// приниматься за новую ошибку при каждой следующей попытке.
void closeErrorBox(HWND hErrorBox) {
    // ВАЖНО: сообщение модально, и поток Word занят его циклом. SendMessage в такой
    // ситуации уходит в очередь и может зависнуть, поэтому кнопки нажимаем только
    // через PostMessage (асинхронно, без ожидания ответа).
    //
    // 1. Кнопка подтверждения по ID: у кнопки «Показать справку >>» другой ID.
    HWND hOk = GetDlgItem(hErrorBox, IDOK);

    // 2. Если ID не тот — ищем по тексту («OK», «&OK», «ОК»).
    for (const wchar_t *caption : {L"OK", L"&OK", L"ОК", L"&ОК"}) {
        if (hOk) {
            break;
        }
        hOk = FindWindowExW(hErrorBox, nullptr, L"Button", caption);
    }

    // 3. Последняя кнопка в окне (кнопка справки, если есть, идёт первой).
    if (!hOk) {
        HWND child = nullptr;
        while (HWND next = FindWindowExW(hErrorBox, child, L"Button", nullptr)) {
            hOk = next;
            child = next;
        }
    }

    if (hOk) {
        PostMessageW(hOk, BM_CLICK, 0, 0);
    }

    // 4. Дополнительно закрываем само окно: если кнопка не сработала (или её нет),
    //    иначе сообщение останется на экране и заблокирует следующие попытки.
    PostMessageW(hErrorBox, WM_CLOSE, 0, 0);
}

// Закрывает окно ошибки и дожидается, что оно действительно исчезло. Без ожидания
// мы успевали отправить следующий пароль, пока сообщение ещё висело, и Word
// игнорировал ввод — программа продолжала перебор, не проверив ни одного пароля.
bool closeErrorBoxAndWait(HWND hErrorBox, int timeoutMs = 2000) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (!IsWindow(hErrorBox)) {
            return true;
        }
        closeErrorBox(hErrorBox);
        std::this_thread::sleep_for(kPollInterval);
    }
    return !IsWindow(hErrorBox);
}

// Текст сообщения Word (для журнала и определения причины).
// Ждёт, пока окно-сообщение действительно закроется: иначе следующий пароль уходит
// в заблокированный диалог и Word его игнорирует. Ждём недолго — обычно окно
// исчезает за 50-150 мс.
void waitErrorBoxGone() {
    const auto deadline =
        std::chrono::steady_clock::now() + kMaxWaitForBoxClose;
    while (std::chrono::steady_clock::now() < deadline) {
        if (findErrorBox() == nullptr) {
            return;
        }
        HWND hError = findErrorBox();
        if (hError) {
            closeErrorBox(hError);
        }
        std::this_thread::sleep_for(kPollInterval);
    }
}

// Текст сообщения Word. В Word 2003 текст лежит не в Static, а в RichEdit/Edit-поле,
// поэтому читаем ВСЕ дочерние окна подряд, а не только Static: иначе остаётся один
// заголовок («Microsoft Office Word»), из которого путь к документу не достать.
struct MessageBoxTextDump {
    std::wstring text;
};

BOOL CALLBACK collectMessageBoxChildText(HWND child, LPARAM param) {
    auto *state = reinterpret_cast<MessageBoxTextDump *>(param);

    const int length = GetWindowTextLengthW(child);
    if (length <= 0) {
        return TRUE;
    }

    std::wstring line(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(child, &line[0], length + 1);
    line.resize(static_cast<std::size_t>(length));
    if (line.empty()) {
        return TRUE;
    }

    state->text += L" ";
    state->text += line;
    return TRUE;
}

// Текст сообщения Word. В Word 2003 текст лежит не в Static, а в поле RichEdit/Edit,
// поэтому читаем ВСЕ дочерние окна подряд: иначе остаётся один заголовок
// («Microsoft Office Word»), и путь к документу из текста не достать.
std::wstring messageBoxText(HWND hErrorBox) {
    MessageBoxTextDump dump;

    wchar_t caption[256] = {};
    if (GetWindowTextW(hErrorBox, caption, 256) > 0) {
        dump.text += caption;
    }

    EnumChildWindows(hErrorBox, collectMessageBoxChildText,
                     reinterpret_cast<LPARAM>(&dump));
    return dump.text;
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

    HWND hEdit = findPasswordEdit(passwordDialog);
    if (!hEdit) {
        // Поле ввода не найдено — печатаем символы в само окно диалога
        // и отправляем Enter туда же (раньше Enter уходил в nullptr).
        TypeTextToWindow(passwordDialog, widePassword);
        PostMessageW(passwordDialog, WM_KEYDOWN, VK_RETURN, 0);
        PostMessageW(passwordDialog, WM_KEYUP, VK_RETURN, 0);
        return;
    }

    SendMessageW(hEdit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(widePassword.c_str()));

    // Проверяем, что текст действительно в поле: Word иногда игнорирует WM_SETTEXT
    // (поле только для чтения до какого-то события) — тогда вводим символы вручную.
    // Без этой проверки Enter отправлял ПУСТОЙ пароль, и было непонятно, почему
    // ни один пароль не подходит.
    std::wstring readBack(widePassword.size() + 2, L'\0');
    const LRESULT length = SendMessageW(hEdit, WM_GETTEXT,
                                        static_cast<WPARAM>(readBack.size()),
                                        reinterpret_cast<LPARAM>(&readBack[0]));
    readBack.resize(length > 0 ? static_cast<std::size_t>(length) : 0);

    if (readBack != widePassword) {
        SendMessageW(hEdit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L""));
        SetFocus(hEdit);
        TypeTextToWindow(hEdit, widePassword);
    }

    // Кнопку OK нажимаем напрямую: Enter доходит до кнопки не во всех версиях Word,
    // особенно когда фокус остался не в поле ввода.
    if (HWND hOk = GetDlgItem(passwordDialog, IDOK)) {
        SendMessageW(hOk, BM_CLICK, 0, 0);
        return;
    }

    PostMessageW(hEdit, WM_KEYDOWN, VK_RETURN, 0);
    PostMessageW(hEdit, WM_KEYUP, VK_RETURN, 0);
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

// Документы Word, лежащие рядом с программой (в каталоге docBroot.exe) и в текущем
// каталоге. На VM программу запускают прямо из build32, и учебный документ часто
// лежит там же. Если документ один — это почти наверняка он; если несколько,
// предпочитаем тот, чьё имя совпадает с именем exe (docBroot.exe -> docBroot.doc).
std::vector<std::wstring> documentsNearExe() {
    std::vector<std::wstring> dirs;
    wchar_t buffer[MAX_PATH] = {};

    if (GetModuleFileNameW(nullptr, buffer, MAX_PATH) > 0) {
        std::wstring exePath(buffer);
        const std::size_t pos = exePath.find_last_of(L"\\/");
        if (pos != std::wstring::npos) {
            dirs.push_back(exePath.substr(0, pos));
        }
    }
    if (GetCurrentDirectoryW(MAX_PATH, buffer) > 0) {
        dirs.push_back(buffer);
    }

    std::vector<std::wstring> found;
    for (const std::wstring &dir : dirs) {
        WIN32_FIND_DATAW data{};
        const HANDLE search = FindFirstFileW((dir + L"\\*.doc*").c_str(), &data);
        if (search != INVALID_HANDLE_VALUE) {
            do {
                if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                    continue;
                }
                const std::wstring path = dir + L"\\" + data.cFileName;
                if (hasDocumentExtension(path)) {
                    found.push_back(path);
                }
            } while (FindNextFileW(search, &data));
            FindClose(search);
        }
    }

    // Повторы убираем, порядок сохраняем.
    std::vector<std::wstring> unique;
    for (const std::wstring &path : found) {
        if (std::find(unique.begin(), unique.end(), path) == unique.end()) {
            unique.push_back(path);
        }
    }
    return unique;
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

// Текст последнего сообщения Word об ошибке — печатается в журнале, чтобы на VM было
// видно, что именно ответил Word (в том числе «слишком много неверных паролей»).
std::wstring g_lastErrorText;

// Запоминает текст сообщения Word (и путь к документу из него), затем закрывает окно
// и ждёт, что оно исчезло: иначе следующий пароль уходит в заблокированный диалог.
void noteErrorBox(HWND hError) {
    const std::wstring text = messageBoxText(hError);
    if (!text.empty()) {
        g_lastErrorText = text;
        // Word сам пишет путь к документу в сообщении об ошибке — берём его,
        // если другими способами путь определить не удалось.
        if (g_documentPath.empty()) {
            const std::wstring fromText = extractDocumentPathFromText(text);
            if (!fromText.empty()) {
                g_documentPath = fromText;
            }
        }
    }
    closeErrorBoxAndWait(hError);
}

// Убирает окна-сообщения, оставшиеся от прошлых попыток, и попутно забирает из них
// текст: Word пишет там путь к документу, даже если окно висит с прошлого раза.
void dismissStaleErrorBoxes() {
    for (int round = 0; round < 4; ++round) {
        const HWND hError = findErrorBox(findPasswordDialog());
        if (!hError) {
            return;
        }

        noteErrorBox(hError); // текст -> g_lastErrorText, путь -> g_documentPath, затем закрыть
        std::this_thread::sleep_for(kPollInterval);
    }
}



} // namespace

// Все видимые окна Word верхнего уровня и их заголовки.
//
// Зачем: после верного пароля Word открывает документ — появляется окно с заголовком
// «<Имя документа> - Microsoft Word». После неверного пароля окно Word обычно остаётся
// прежним (заголовок не меняется), а документ не открывается. Сравнивая ЭТИ заголовки
// до и после попытки, можно отличить успех от неудачи. Раньше успех определялся по
// отсутствию окна ошибки, и первый же неверный пароль объявлялся найденным.
struct WordWindows {
    std::vector<std::wstring> titles;
};

struct WordWindowsSearch {
    WordWindows windows;
};

BOOL CALLBACK collectWordWindows(HWND hWnd, LPARAM param) {
    auto *state = reinterpret_cast<WordWindowsSearch *>(param);

    if (!IsWindowVisible(hWnd) || GetWindow(hWnd, GW_OWNER) != nullptr) {
        return TRUE;
    }

    const int length = GetWindowTextLengthW(hWnd);
    if (length <= 0) {
        return TRUE;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    if (pid == 0 || !isWordProcess(pid)) {
        return TRUE;
    }

    std::wstring title(static_cast<std::size_t>(length) + 1, L'\0');
    GetWindowTextW(hWnd, &title[0], length + 1);
    title.resize(static_cast<std::size_t>(length));

    state->windows.titles.push_back(title);
    return TRUE;
}

WordWindows wordWindows() {
    WordWindowsSearch state;
    EnumWindows(collectWordWindows, reinterpret_cast<LPARAM>(&state));
    std::sort(state.windows.titles.begin(), state.windows.titles.end());
    return state.windows;
}

// Имя документа без каталога и расширения — для сравнения с заголовком окна Word.
std::wstring documentBaseName(const std::wstring &path) {
    std::size_t start = path.find_last_of(L"\\/");
    start = (start == std::wstring::npos) ? 0 : start + 1;
    std::wstring name = toLowerWide(path.substr(start));
    const std::size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos) {
        name.erase(dot);
    }
    return name;
}

// Заголовок вида «<Имя документа> - Microsoft Word». Пустое окно Word называется
// просто «Microsoft Word» — оно документом не считается.
bool looksLikeDocumentTitle(const std::wstring &title) {
    const std::size_t dash = title.rfind(L" - ");
    if (dash == std::wstring::npos || dash == 0) {
        return false;
    }
    const std::wstring name = toLowerWide(title.substr(0, dash));
    return !name.empty() && name != L"microsoft word" && name != L"microsoft office word";
}

// Открылся ли документ, которому мы подбираем пароль.
//
// Если имя документа известно (обычный случай — Word пишет его в заголовок окна),
// требуется именно ЭТО имя. «Появился какой-то другой заголовок» успехом не считается:
// так программа не объявит найденным пароль, открывший не тот файл.
// Если имя неизвестно, остаётся единственный признак — появился заголовок документа,
// которого не было до попытки.
bool documentAppeared(const WordWindows &before, const WordWindows &after,
                      const std::wstring &documentPath) {
    const std::wstring name = documentBaseName(documentPath);

    if (!name.empty()) {
        for (const std::wstring &title : after.titles) {
            if (looksLikeDocumentTitle(title) &&
                toLowerWide(title).find(name) != std::wstring::npos) {
                return true;
            }
        }
        return false;
    }

    for (const std::wstring &title : after.titles) {
        if (!looksLikeDocumentTitle(title)) {
            continue;
        }
        if (std::find(before.titles.begin(), before.titles.end(), title) == before.titles.end()) {
            return true; // заголовок документа появился только сейчас
        }
    }
    return false;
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

void rememberPasswordDialog() {
    // Путь, найденный ранее (например, из сообщения Word об ошибке), сохраняем:
    // вызывающий код может звать функцию повторно, уже когда документ закрыт.
    const std::wstring known = g_documentPath;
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
        return;
    }

    // 4. Путь из сообщения Word об ошибке. Сначала — из уже висящего окна: Word мог
    //    показать ошибку до запуска программы, и тогда в g_lastErrorText пусто.
    std::wstring fromError;
    if (const HWND hVisibleError = findErrorBox(nullptr)) {
        fromError = extractDocumentPathFromText(messageBoxText(hVisibleError));
    }
    if (fromError.empty()) {
        fromError = extractDocumentPathFromText(g_lastErrorText);
    }
    if (!fromError.empty()) {
        g_documentPath = fromError;
        g_haveDocumentPath = true;
        return;
    }

    // 5. Документ рядом с программой (частый случай на VM: запуск из build32).
    const std::vector<std::wstring> nearby = documentsNearExe();
    if (nearby.size() == 1) {
        g_documentPath = nearby.front();
        g_haveDocumentPath = true;
        return;
    }
    if (nearby.size() > 1) {
        wchar_t exeBuffer[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, exeBuffer, MAX_PATH) > 0) {
            const std::wstring exeName = documentBaseName(exeBuffer);
            for (const std::wstring &path : nearby) {
                if (documentBaseName(path) == exeName) {
                    g_documentPath = path;
                    g_haveDocumentPath = true;
                    return;
                }
            }
        }
    }

    // 6. Ничего нового не нашли — оставляем то, что знали раньше.
    if (!known.empty()) {
        g_documentPath = known;
        g_haveDocumentPath = true;
    }
}

// Что удалось выяснить о документе — для журнала. По этим строкам видно, какой
// источник не сработал, и не приходится гадать.
std::string describeDocumentSearch() {
    std::string text;

    const std::vector<DocCandidate> modules = openDocumentsOfWord();
    text += "    документов в памяти Word: " + std::to_string(modules.size()) + "\n";
    for (const DocCandidate &candidate : modules) {
        text += "      " + fromUtf16(candidate.path) + "\n";
    }

    const std::wstring title = wordWindowTitle();
    text += "    заголовок окна Word: \"" + fromUtf16(title) + "\"\n";

    const std::wstring recent = lastRecentDocument();
    text += "    последний из File MRU: " +
            (recent.empty() ? std::string("(нет)") : fromUtf16(recent)) + "\n";

    const std::vector<std::wstring> nearby = documentsNearExe();
    text += "    .doc рядом с программой: " + std::to_string(nearby.size()) + "\n";
    for (const std::wstring &path : nearby) {
        text += "      " + fromUtf16(path) + "\n";
    }

    return text;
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
        return TryResult::NoDialog; // окна нет вовсе — вводить некуда
    }

    // Снимок окон Word «до» попытки: после верного пароля Word откроет документ
    // и в его заголовке появится имя файла.
    const WordWindows before = wordWindows();

    // Остатки прошлых сообщений убираем ДО ввода и ждём, что они реально исчезли.
    dismissStaleErrorBoxes();

    submitPassword(hDialog, password);

    const auto submitDeadline = std::chrono::steady_clock::now() + kWaitAfterSubmit;

    // Небольшая пауза: Word должен успеть начать обработку ввода.
    std::this_thread::sleep_for(kMinWaitBeforeCheck);

    while (std::chrono::steady_clock::now() < submitDeadline) {
        // 1. Сообщение Word — ответ «пароль неверный». ВАЖНО: здесь не ждём «до упора»,
        // а закрываем окно и идём к следующему паролю. Раньше на каждую попытку
        // уходило до 9 секунд (3 с ожидания + 6 с ожидания после закрытия), и перебор
        // из 1000 паролей висел часами.
        if (const HWND hError = findErrorBox(IsWindow(hDialog) ? hDialog : nullptr)) {
            noteErrorBox(hError);
            waitErrorBoxGone();
            return TryResult::Wrong;
        }

        if (IsWindow(hDialog)) {
            std::this_thread::sleep_for(kPollInterval);
            continue; // диалог ещё на экране — ждём дальше
        }

        // 2. Диалог закрылся. Успех — ТОЛЬКО если Word открыл документ.
        if (documentAppeared(before, wordWindows(), g_documentPath)) {
            return TryResult::Accepted;
        }

        // 3. Диалог закрылся, документ не открылся. Не выходим сразу: Word может
        // показать сообщение с задержкой. Но ждём недолго.
        const auto closeDeadline = std::chrono::steady_clock::now() + kWaitErrorAfterClose;
        while (std::chrono::steady_clock::now() < closeDeadline) {
            if (const HWND hError = findErrorBox()) {
                noteErrorBox(hError);
                waitErrorBoxGone();
                return TryResult::Wrong;
            }
            if (findPasswordDialog()) {
                return TryResult::Wrong; // Word снова просит пароль
            }
            std::this_thread::sleep_for(kPollInterval);
        }

        // Сообщения не было, документ не открылся. Это НЕ успех: вызывающий
        // переоткроет документ и продолжит перебор с этого же пароля.
        return TryResult::DialogClosed;
    }

    // Диалог не закрылся и сообщения нет: ввод не дошёл до Word.
    return TryResult::Timeout;
}

bool runWindowSelfTest(std::ostream &out) {
    bool ok = true;
    const auto check = [&ok, &out](const char *name, bool got, bool expected) {
        ok = ok && got == expected;
        out << (got == expected ? "[ OK ]   " : "[ FAIL ] ") << name << '\n';
    };

    check("заголовок «Отчёт - Microsoft Word» — это документ",
          looksLikeDocumentTitle(L"Отчёт - Microsoft Word"), true);
    check("заголовок «Microsoft Word» — не документ",
          looksLikeDocumentTitle(L"Microsoft Word"), false);
    check("заголовок «Пароль» — не документ", looksLikeDocumentTitle(L"Пароль"),
          false);

    WordWindows before;
    before.titles = {L"Microsoft Word"};

    WordWindows accepted;
    accepted.titles = {L"Microsoft Word", L"лаба - Microsoft Word"};
    check("пароль верный: появился заголовок документа",
          documentAppeared(before, accepted, L"C:\\Учебные файлы\\лаба.doc"),
          true);

    // Главный случай бага: Word закрыл диалог после неверного пароля, окно не изменилось.
    WordWindows same = before;
    check("пароль неверный: заголовки не изменились — НЕ успех",
          documentAppeared(before, same, L"C:\\лаба.doc"), false);

    WordWindows empty;
    check("окон Word нет — НЕ успех", documentAppeared(before, empty, L"C:\\лаба.doc"),
          false);

    WordWindows otherDoc;
    otherDoc.titles = {L"Другой документ - Microsoft Word"};
    check("открылся другой документ — НЕ успех",
          documentAppeared(before, otherDoc, L"C:\\лаба.doc"), false);

    check("имя документа без каталога и расширения",
          documentBaseName(L"C:\\dir\\лаба.DOC") == L"лаба", true);

    // Ровно то окно, что показала диагностика на VM (Windows Server 2003, Word 2003):
    // класс=#32770, заголовок «Microsoft Office Word», 3 кнопки, есть поле ввода.
    check("сообщение Word 2003 с VM (3 кнопки, есть поле) — это окно-сообщение",
          messageBoxShapeLooksLikeError(L"#32770", L"Microsoft Office Word", 3, true), true);
    check("сообщение с двумя кнопками — это окно-сообщение",
          messageBoxShapeLooksLikeError(L"#32770", L"Microsoft Word", 2, true), true);
    check("сообщение с одной кнопкой — это окно-сообщение",
          messageBoxShapeLooksLikeError(L"#32770", L"Microsoft Word", 1, true), true);
    check("диалог «Пароль» — НЕ окно-сообщение",
          messageBoxShapeLooksLikeError(L"#32770", L"Пароль", 2, true), false);
    check("окно без кнопок — НЕ окно-сообщение",
          messageBoxShapeLooksLikeError(L"#32770", L"Microsoft Office Word", 0, true), false);
    check("окно без заголовка — НЕ окно-сообщение",
          messageBoxShapeLooksLikeError(L"#32770", L"", 2, true), false);
    check("главное окно Word (класс OpusApp) — НЕ окно-сообщение",
          messageBoxShapeLooksLikeError(L"OpusApp", L"Отчёт - Microsoft Word", 2, true), false);

    // Мягкое правило: любой диалог, кроме «Пароль».
    check("мягкое правило: диалог с другим заголовком — окно-сообщение",
          messageBoxLooksLikeError(L"#32770", L"Word", 2), true);
    check("мягкое правило: диалог «Пароль» — НЕ окно-сообщение",
          messageBoxLooksLikeError(L"#32770", L"Пароль", 2), false);

    // Путь из сообщения Word — реальная строка с VM (Windows Server 2003, Word 2003).
    const std::wstring wordError =
        L"Microsoft Office Word Указан неверный пароль. Не удается открыть документ. "
        L"(C:\\Documents and Settings\\Администратор\\Рабочий стол\\Зашифрован.doc)";
    const std::wstring parsed = extractDocumentPathFromText(wordError);
    check("путь из сообщения Word (с пробелами и кириллицей)",
          parsed == L"C:\\Documents and Settings\\Администратор\\Рабочий стол\\Зашифрован.doc",
          true);

    check("путь из сообщения без каталога",
          extractDocumentPathFromText(L"Не удается открыть документ. (D:\\лаб1.doc)") ==
              L"D:\\лаб1.doc",
          true);

    check("в тексте нет документа — пути нет",
          extractDocumentPathFromText(L"Слишком много неверных паролей.").empty(), true);

    out << (ok ? "Самопроверка решения «пароль принят» пройдена.\n"
               : "Самопроверка решения «пароль принят» НЕ пройдена.\n");
    return ok;
}

namespace {
bool g_verbose = false;
}

void setVerbose(bool enabled) {
    g_verbose = enabled;
}

bool verbose() {
    return g_verbose;
}

void logAttempt(std::size_t attempt, const std::string &password, TryResult result) {
    if (!g_verbose && attempt > 5 && attempt % 100 != 0) {
        return;
    }
    std::string line = "  попытка " + std::to_string(attempt) + ": «" + password + "» — " +
                       describe(result);
    if (result == TryResult::Wrong) {
        const std::string text = lastErrorText();
        if (!text.empty()) {
            line += " (" + text + ")";
        }
    }
    printlnUtf8(line);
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
    case TryResult::DialogClosed:
        return "окно ввода пароля закрылось после ввода";
    }
    return "неизвестный результат";
}

std::string lastErrorText() {
    return fromUtf16(g_lastErrorText);
}

// Диагностика: перечисляет диалоги Word, которые видит программа.
struct DialogDump {
    std::string text;
};

BOOL CALLBACK collectWordDialogDump(HWND hWnd, LPARAM param) {
    auto *state = reinterpret_cast<DialogDump *>(param);

    DWORD pid = 0;
    GetWindowThreadProcessId(hWnd, &pid);
    if (pid == 0 || !isWordProcess(pid)) {
        return TRUE;
    }

    const DialogContent content = inspectDialog(hWnd);

    state->text += "    класс=" + fromUtf16(content.className) + " заголовок=\"" +
                   fromUtf16(content.title) + "\" кнопок=" +
                   std::to_string(content.buttons) + " поле=" +
                   (content.hasEdit ? "да" : "нет") + " видно=" +
                   (IsWindowVisible(hWnd) ? "да" : "нет") + "\n";
    return TRUE;
}

std::string describeWordDialogs() {
    DialogDump state;
    EnumWindows(collectWordDialogDump, reinterpret_cast<LPARAM>(&state));
    return state.text;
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

std::string lastErrorText() {
    return {};
}

void setVerbose(bool) {}

bool verbose() {
    return false;
}

void logAttempt(std::size_t, const std::string &, TryResult) {}

bool runWindowSelfTest(std::ostream &out) {
    out << "Решение «пароль принят» проверяется только в Windows-сборке.\n";
    return true;
}

std::string describeWordDialogs() {
    return {};
}

std::string describeDocumentSearch() {
    return {};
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
    case TryResult::DialogClosed:
        return "окно ввода пароля закрылось после ввода";
    }
    return "неизвестный результат";
}

} // namespace bf::doc

#endif // _WIN32
