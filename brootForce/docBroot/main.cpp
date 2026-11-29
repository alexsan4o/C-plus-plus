//
// docBroot — подбор пароля к документу Microsoft Word (.doc).
//
// Программа работает с уже открытым на этой машине окном Word, которое просит пароль
// (диалог «Пароль»), и перебирает пароли тремя способами:
//   1. по словарю слабых паролей (basic_weak_passwords.txt) и всем перестановкам слова;
//   2. случайными строками из заданного алфавита;
//   3. по маске «Фамилия + 4 цифры».
//
// Учебное задание по курсу «Защита программ и данных»: применяется только к учебным
// файлам на виртуальной машине.
//

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "brootForceWithMask.h"
#include "docPasswordHash.h"
#include "hashes.h"
#include "brootWithBase.h"
#include "brootWithRandPass.h"
#include "console.h"
#include "wordDialog.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h> // GetConsoleOutputCP — для диагностики в --encoding
#endif

namespace {

constexpr const char *kDictionaryFile = "basic_weak_passwords.txt";

// Верхняя граница перебора: суммарно столько попыток делает Random и Mask.
// Через окно Word одна попытка занимает 0,3-1 с (ввод, ответ Word, закрытие сообщения),
// поэтому 1000 попыток — это часы. Ограничиваем этап и по числу, и по времени.
constexpr int kMaxAttempts = 1000;
constexpr int kMaxRandomLength = 8;
constexpr int kRandomStageSeconds = 60;
constexpr int kMaskStageSeconds = 60;

const char *kExitHint = "Чтобы программа работала, откройте в Word учебный документ "
                        "с паролем и оставьте окно «Пароль» на экране.";

void reportNotFound(const std::string &method) {
    bf::printlnUtf8("");
    bf::printlnUtf8("Пароль не найден методом: " + method);
}

bf::doc::BaseResult tryDictionary(std::string &password) {
    bf::printlnUtf8("1/3 Подбор по словарю слабых паролей...");

    std::vector<std::string> dictionary;
    std::string error;

    const std::string dictionaryPath = bf::findDataFile(kDictionaryFile);
    if (dictionaryPath.empty()) {
        bf::printlnUtf8("  Файл словаря не найден. Ожидался рядом с программой:");
        bf::printlnUtf8("  " + bf::dataFileNearExe(kDictionaryFile));
        return bf::doc::BaseResult::NotFound;
    }
    bf::printlnUtf8("  Словарь: " + dictionaryPath);

    if (!bf::doc::loadDictionary(dictionaryPath, dictionary, error)) {
        bf::printlnUtf8("  Ошибка: " + error);
        return bf::doc::BaseResult::NotFound;
    }

    bf::printlnUtf8("  Слов в словаре: " + std::to_string(dictionary.size()) +
                    " (каждое проверяется во всех перестановках)");

    const bf::doc::BaseResult result = bf::doc::tryBrootWithBase(dictionary, password);
    if (result == bf::doc::BaseResult::Found) {
        bf::printlnUtf8("");
        bf::printlnUtf8("Пароль найден по словарю: " + password);
    } else {
        reportNotFound("словарь");
    }
    return result;
}

bf::doc::RandResult tryRandom(std::string &password) {
    bf::printlnUtf8("");
    bf::printlnUtf8("2/3 Подбор случайных паролей...");

    const std::vector<char> alphabet = {
        'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
        'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z',
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
        'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
        'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
        '_', '-', '.', '!', '@', '#', '$', '%'};

    bf::printlnUtf8("  Алфавит: " + std::to_string(alphabet.size()) +
                    " символов, длина до " + std::to_string(kMaxRandomLength) +
                    " символов, максимум " + std::to_string(kMaxAttempts) +
                    " попыток и " + std::to_string(kRandomStageSeconds) + " секунд");

    const bf::doc::RandResult result =
        bf::doc::brootWithUniqPswd(alphabet, kMaxRandomLength, kMaxAttempts,
                                  kRandomStageSeconds, password);

    if (result == bf::doc::RandResult::Found) {
        bf::printlnUtf8("");
        bf::printlnUtf8("Пароль найден случайным перебором: " + password);
    } else {
        reportNotFound("случайный перебор");
    }
    return result;
}

bf::doc::MaskResult tryMask(const std::vector<std::string> &surnames,
                            std::string &password)
{
    bf::printlnUtf8("");
    bf::printlnUtf8("3/3 Подбор по маске «Фамилия + 4 цифры»...");

    for (const std::string &surname : surnames) {
        bf::printlnUtf8("  Фамилия: " + bf::doc::formatBase(surname));

        const bf::doc::MaskResult result =
            bf::doc::generateMaskedPassword(surname, kMaskStageSeconds, password);

        if (result == bf::doc::MaskResult::Found) {
            bf::printlnUtf8("");
            bf::printlnUtf8("Пароль найден по маске: " + password);
            return result;
        }

        if (result == bf::doc::MaskResult::NoDialog) {
            return result;
        }
    }

    reportNotFound("маска");
    return bf::doc::MaskResult::Exhausted;
}

// Выводит справку по режиму подбора по хэшу.
void printHashHelp() {
    bf::printlnUtf8("Использование:");
    bf::printlnUtf8("  docBroot                       — сначала хэш из файла, затем окно Word");
    bf::printlnUtf8("  docBroot <файл.doc>            — подбор по хэшу из файла, только словарь");
    bf::printlnUtf8("  docBroot --hash <файл.doc>     — то же самое");
    bf::printlnUtf8("  docBroot --brute <файл.doc> [min] [max]");
    bf::printlnUtf8("                                 — словарь + перебор a-z0-9 длины min..max");
    bf::printlnUtf8("  docBroot --selftest            — самопроверка разбора (файл не нужен)");
    bf::printlnUtf8("  docBroot --encoding            — показать, как программа видит русский текст");
    bf::printlnUtf8("");
    bf::printlnUtf8("Поддерживаются .doc Word 97 (RC4/MD5) и Word 2000-2003 (RC4 CryptoAPI/SHA-1).");
    bf::printlnUtf8("Word при этом не нужен: пароль проверяется по verifier'у из самого файла.");
    bf::printlnUtf8("");
    bf::printlnUtf8("Порядок в режиме по умолчанию: 0) подбор по хэшу из файла (быстро, без Word),");
    bf::printlnUtf8("1-3) если не нашлось — перебор через окно Word (словарь, случайные, маска).");
    bf::printlnUtf8("Word закрывает документ после первого неверного пароля, поэтому начинать с");
    bf::printlnUtf8("файла надёжнее: там ограничений Word нет.");
}

// Подбор по хэшу из файла: быстро, без Word.
int runHashMode(const std::string &filePath, bool bruteForce, int minLength, int maxLength) {
    bf::printlnUtf8("Файл: " + filePath);

    bf::doc::hash::DocEncryption info;
    std::string error;
    if (!bf::doc::hash::readEncryption(filePath, info, error)) {
        bf::printlnUtf8("Ошибка: " + error);
        return 2;
    }

    bf::printlnUtf8(std::string("Тип шифрования: ") +
                    (info.cipher == bf::doc::hash::Cipher::Rc4
                         ? "RC4 (Word 97, MD5)"
                         : "RC4 CryptoAPI (Word 2000-2003, SHA-1)"));

    if (info.cipher == bf::doc::hash::Cipher::Rc4CryptoApi) {
        bf::printlnUtf8("Длина ключа   : " + std::to_string(info.keyBits) + " бит");
        if (!info.cspName.empty()) {
            bf::printlnUtf8("Провайдер     : " + info.cspName);
        }
    }

    std::vector<std::string> dictionary;
    std::string dictionaryError;
    const std::string dictionaryPath = bf::findDataFile(kDictionaryFile);
    if (!dictionaryPath.empty() &&
        bf::doc::loadDictionary(dictionaryPath, dictionary, dictionaryError)) {
        bf::printlnUtf8("Словарь       : " + dictionaryPath + " (" +
                        std::to_string(dictionary.size()) + " слов)");
    } else {
        bf::printlnUtf8("Словарь не найден, проверяю только перебор.");
    }

    // --- Маска «Фамилия + 4 цифры» по хэшу --------------------------------
    // Именно этот шаблон задан в лабораторной. По хэшу он считается за секунды
    // (20 000 вариантов), через окно Word — часы, поэтому пробуем здесь и всегда.
    {
        bf::printlnUtf8("");
        bf::printlnUtf8("Маска «Фамилия + 4 цифры» (по хэшу)...");

        const std::vector<std::string> surnames = {"Tugovikov", "Svetov", "Иванов", "Петров"};
        std::uint64_t maskAttempts = 0;

        for (const std::string &surname : surnames) {
            const std::string base = bf::doc::formatBase(surname);
            for (int number = 0; number <= 9999; ++number) {
                char digits[5] = {};
                std::snprintf(digits, sizeof(digits), "%04d", number);
                const std::string candidate = base + digits;
                ++maskAttempts;

                if (bf::doc::hash::verifyPassword(info, candidate)) {
                    bf::printlnUtf8("");
                    bf::printlnUtf8("Пароль найден по маске: " + candidate);
                    bf::printlnUtf8("Проверено вариантов: " + std::to_string(maskAttempts));
                    return 0;
                }
            }
        }

        bf::printlnUtf8("  проверено " + std::to_string(maskAttempts) + " вариантов — не подошло");
    }

    bf::doc::hash::BruteOptions options;
    options.bruteForce = bruteForce;
    options.minLength = minLength;
    options.maxLength = maxLength;

    bf::printlnUtf8("");
    bf::printlnUtf8("Ищу пароль...");

    const bf::doc::hash::BruteResult result = bf::doc::hash::crack(info, dictionary, options);
    bf::printlnUtf8("Проверено вариантов: " + std::to_string(result.attempts));

    if (result.found) {
        bf::printlnUtf8("");
        bf::printlnUtf8("Пароль найден: " + result.password);
        return 0;
    }

    if (result.limitReached) {
        bf::printlnUtf8("Перебор остановлен по лимиту попыток; пароль не найден.");
        bf::printlnUtf8("Увеличьте диапазон: docBroot --brute <файл.doc> <min> <max>");
    } else {
        bf::printlnUtf8("Пароль не найден.");
    }
    return 10;
}

int runSelfTestMode() {
    bool ok = bf::doc::hash::runSelfTest(bf::consoleStream());
    ok = bf::crypto::runSelfTest(bf::consoleStream()) && ok;
    ok = bf::doc::runWindowSelfTest(bf::consoleStream()) && ok;

    // Распознавание документа Word — по нему решается, что переоткрывать после того,
    // как Word закрыл диалог «Пароль».
    struct DocCase {
        const char *path;
        bool expected;
    };
    const DocCase cases[] = {
        {"C:\\Учебные файлы\\лаба.doc", true},
        {"C:\\Docs\\report.DOCX", true},
        {"C:\\Docs\\note.rtf", true},
        {"C:\\Docs\\template.dot", true},
        {"C:\\Docs\\архив.zip", false},
        {"C:\\Docs\\без расширения", false},
        {"C:\\Word\\WINWORD.EXE", false},
    };
    for (const DocCase &item : cases) {
        const bool got = bf::doc::looksLikeWordDocument(item.path);
        ok = ok && got == item.expected;
        bf::consoleStream() << (got == item.expected ? "[ OK ]   " : "[ FAIL ] ")
                            << "документ Word: " << item.path << '\n';
    }
    bf::consoleStream() << (ok ? "Самопроверка распознавания документов пройдена.\n"
                               : "Самопроверка распознавания документов НЕ пройдена.\n");
    return ok ? 0 : 1;
}

// Диагностика кодировки: печатает русский текст и кодовые точки UTF-8 своими байтами.
// Нужна, чтобы отличить «сломанный вывод» (текст не дошёл до консоли) от «сломанного
// шрифта консоли» (байты верные, а буквы рисуются неверно).
int runEncodingCheck() {
    bf::printlnUtf8("Проверка русского текста в консоли:");
    bf::printlnUtf8("  вывод: " + bf::consoleOutputMode());
#ifdef _WIN32
    bf::printlnUtf8("  кодовая страница вывода Windows: " +
                    std::to_string(GetConsoleOutputCP()));
#endif
    bf::printlnUtf8("  АБВГДЕЁЖЗИЙ абвгдеёжзий");
    bf::printlnUtf8("  Пароль найден: пароль123");
    bf::printlnUtf8("  Съешь же ещё этих мягких французских булок, да выпей чаю.");

    // Кодовые точки печатаются как ASCII-шестёрки — они видны при любой кодировке.
    const std::string sample = "Пароль";
    std::string codes;
    for (const char ch : sample) {
        const unsigned char byte = static_cast<unsigned char>(ch);
        static const char *const hex = "0123456789ABCDEF";
        codes.push_back(hex[byte >> 4]);
        codes.push_back(hex[byte & 0x0F]);
        codes.push_back(' ');
    }
    bf::printlnUtf8("  байты слова «Пароль» в UTF-8: " + codes);
    bf::printlnUtf8("  ожидается: D0 9F D0 B0 D1 80 D0 BE D0 BB D1 8C");
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    bf::initConsole();

    bf::printlnUtf8("docBroot — подбор пароля к документу Word (.doc)");
    bf::printlnUtf8("сборка: " + bf::buildStamp());
    bf::printlnUtf8("Учебное задание, курс «Защита программ и данных».");
    bf::printlnUtf8("");

    // Аргументы берутся в UTF-8 (bf::commandLineArgs): в argv они приходят в
    // ANSI-кодировке, где кириллический путь к документу теряется.
    const std::vector<std::string> args = bf::commandLineArgs(argc, argv);
    const std::size_t argCount = args.size();

    // --- Режимы без окна Word: подбор по хэшу из файла ---------------------
    const std::string firstArg = argCount > 1 ? args[1] : "";

    if (firstArg == "--selftest") {
        const int result = runSelfTestMode();
        bf::pauseBeforeExit(true);
        return result;
    }

    if (firstArg == "--help" || firstArg == "-h" || firstArg == "/?") {
        printHashHelp();
        bf::pauseBeforeExit();
        return 0;
    }

    // --verbose: печатать каждую попытку вместе с ответом Word. Нужен, когда на VM
    // непонятно, доходит ли ввод до диалога и что именно отвечает Word.
    for (const std::string &arg : args) {
        if (arg == "--verbose" || arg == "-v") {
            bf::doc::setVerbose(true);
        }
    }

    if (firstArg == "--encoding") {
        const int result = runEncodingCheck();
        bf::pauseBeforeExit();
        return result;
    }

    if (firstArg == "--brute") {
        if (argCount < 3) {
            bf::printlnUtf8("Не указан файл. Справка: docBroot --help");
            bf::pauseBeforeExit();
            return 1;
        }
        const int minLength = argCount > 3 ? std::atoi(args[3].c_str()) : 4;
        const int maxLength = argCount > 4 ? std::atoi(args[4].c_str()) : 6;
        const int result = runHashMode(args[2], true, minLength, maxLength);
        bf::pauseBeforeExit(true);
        return result;
    }

    if (firstArg == "--hash") {
        if (argCount < 3) {
            bf::printlnUtf8("Не указан файл. Справка: docBroot --help");
            bf::pauseBeforeExit();
            return 1;
        }
        const int result = runHashMode(args[2], false, 0, 0);
        bf::pauseBeforeExit(true);
        return result;
    }

    // Единая точка выхода: любой метод может сообщить, что диалог исчез.
    const auto finish = [](int code) {
        bf::pauseBeforeExit();
        return code;
    };

    if (!firstArg.empty() && firstArg[0] != '-') {
        // Имя файла без ключа — сразу подбор по хэшу.
        const int result = runHashMode(firstArg, false, 0, 0);
        bf::pauseBeforeExit(true);
        return result;
    }

    const auto dialogGone = [](const char *reason) {
        bf::printlnUtf8("");
        bf::printlnUtf8(std::string("Перебор остановлен: ") + reason);
        const std::string word = bf::doc::lastErrorText();
        if (!word.empty()) {
            bf::printlnUtf8("Word ответил: " + word);
        }
        bf::printlnUtf8("Если пароль был верным, документ уже открылся в Word.");
    };

    // --- Шаг 0: подбор по хэшу из файла --------------------------------------
    //
    // Это ОСНОВНОЙ путь, а не проверка «на всякий случай». На Windows Server 2003
    // Word закрывает документ после первого же неверного пароля (в логе видно
    // «окно ввода пароля закрылось после ввода» на первой попытке), и перебор через
    // окно упирается в поведение Word: на втором пароле документ уже закрыт, а
    // открыть его заново Word отказывается.
    //
    // Проверка по хэшу читает verifier прямо из .doc: Word не нужен, окна не участвуют.
    // Поэтому словарь и перебор по маске делаем ЗДЕСЬ, а окно Word остаётся запасным
    // путём для случаев, когда в файле нет проверочного хэша (XOR-обфускация).
    bf::doc::rememberPasswordDialog();
    const std::string document = bf::doc::rememberedDocumentPath();

    if (!document.empty()) {
        bf::printlnUtf8("");
        bf::printlnUtf8("Подбор по хэшу из файла (Word не нужен):");
        bf::printlnUtf8("  " + document);

        bf::doc::hash::DocEncryption info;
        std::string hashError;
        if (bf::doc::hash::readEncryption(document, info, hashError)) {
            bf::printlnUtf8("  шифрование: " +
                            std::string(info.cipher == bf::doc::hash::Cipher::Rc4
                                            ? "RC4 (Word 97, MD5)"
                                            : "RC4 CryptoAPI (Word 2000-2003, SHA-1)") +
                            (info.cipher == bf::doc::hash::Cipher::Rc4CryptoApi
                                 ? ", ключ " + std::to_string(info.keyBits) + " бит"
                                 : ""));

            // 0/3 — словарь и перестановки, 1/3 — маска «Фамилия + 4 цифры»,
            // 2/3 — перебор по алфавиту. Всё это считается по хэшу, то есть быстро:
            // проверка одного пароля — это SHA-1/RC4, а не работа с окном Word.
            const int hashResult = runHashMode(document, true, 1, 6);
            if (hashResult == 0) {
                return finish(0);
            }

            bf::printlnUtf8("");
            bf::printlnUtf8("По хэшу пароль не найден.");
        } else {
            bf::printlnUtf8("  по хэшу подобрать нельзя: " + hashError);
        }

        bf::printlnUtf8("");
        bf::printlnUtf8("Если Word оставил окно «Пароль» на экране — продолжаю через него.");
    } else {
        bf::printlnUtf8("Документ не определён, подбор по хэшу невозможен.");
        bf::printlnUtf8("Что проверено:");
        bf::printlnUtf8(bf::doc::describeDocumentSearch());
        bf::printlnUtf8("Запустите с путём к файлу: docBroot \"C:\\путь\\к\\документу.doc\"");
    }

    // --- Запасной путь: перебор через окно Word ------------------------------
    // Сюда попадаем, только если по хэшу подобрать не удалось (например, документ
    // защищён XOR-обфускацией — проверочного хэша в файле нет).
    if (!bf::doc::findPasswordDialog()) {
        bf::printlnUtf8("");
        bf::printlnUtf8("Окно «Пароль» не найдено — перебор через Word невозможен.");
        bf::printlnUtf8(kExitHint);
        return finish(1);
    }

    bf::printlnUtf8("");
    bf::printlnUtf8("Найдено окно запроса пароля Word. Начинаю перебор (медленно, через окно).");
    bf::printlnUtf8("");

    std::string password;

    // --- 1. Словарь ---------------------------------------------------------
    switch (tryDictionary(password)) {
    case bf::doc::BaseResult::Found:
        bf::printlnUtf8("");
        bf::printlnUtf8("Готово: пароль найден.");
        return finish(0);
    case bf::doc::BaseResult::NoDialog:
    case bf::doc::BaseResult::NotFound:
        dialogGone("окно ввода пароля закрылось во время перебора по словарю");
        return finish(1);
    }

    // --- 2. Случайные пароли -----------------------------------------------
    switch (tryRandom(password)) {
    case bf::doc::RandResult::Found:
        bf::printlnUtf8("");
        bf::printlnUtf8("Готово: пароль найден.");
        return finish(0);
    case bf::doc::RandResult::NoDialog:
        dialogGone("окно ввода пароля закрылось во время случайного перебора");
        return finish(1);
    case bf::doc::RandResult::Exhausted:
        break;
    }

    if (!bf::doc::findPasswordDialog()) {
        dialogGone("окно ввода пароля закрылось");
        return finish(1);
    }

    // --- 3. Маска «Фамилия + 4 цифры» --------------------------------------
    const std::vector<std::string> surnames = {"Tugovikov", "Svetov"};
    switch (tryMask(surnames, password)) {
    case bf::doc::MaskResult::Found:
        bf::printlnUtf8("");
        bf::printlnUtf8("Готово: пароль найден.");
        return finish(0);
    case bf::doc::MaskResult::NoDialog:
        dialogGone("окно ввода пароля закрылось во время перебора по маске");
        return finish(1);
    case bf::doc::MaskResult::Exhausted:
        break;
    }

    bf::printlnUtf8("");
    bf::printlnUtf8("Подобрать пароль к документу Word не удалось.");
    bf::printlnUtf8("Проверьте, что документ открыт в Word и окно «Пароль» на экране.");
    return finish(10);
}
