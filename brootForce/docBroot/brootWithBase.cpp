//
// Created by alexandr_eblan on 26.11.2026.
//
// Подбор пароля по словарю.
//
// Ограничения, добавленные по сравнению с исходной версией (иначе программа «зависала»
// навсегда на длинных словах: для слова из 13 символов существует 13! = 6.2e9 перестановок):
//   * перестановки перебираются только для слов длиной до 8 символов;
//     слова длиннее проверяются как есть;
//   * число перестановок на слово ограничено kMaxPermutationsPerWord;
//   * одинаковые кандидаты не пробуются дважды.
//

#include "brootWithBase.h"

#include <algorithm>
#include <cstdint>
#include <unordered_set>
#include <vector>

#include "console.h"
#include "wordDialog.h"

namespace bf::doc {
namespace {

constexpr std::size_t kMaxWordForPermutations = 8;
constexpr std::size_t kMaxPermutationsPerWord = 5040; // 7! — разумный предел для лабораторной

} // namespace

bool loadDictionary(const std::string &filePath,
                    std::vector<std::string> &dictionary,
                    std::string &error)
{
    dictionary.clear();
    error.clear();

    // Только чтение: раньше использовался std::fstream (in|out), из-за чего «Unable to open»
    // появлялся даже на файле, доступном только для чтения, и в папке без прав на запись.
    //
    // Файл читается через bf::readFileBytes (на Windows путь переводится в UTF-16 и файл
    // открывается _wfopen), поэтому кириллица в пути к словарю тоже работает.
    std::vector<std::uint8_t> raw;
    std::string readError;
    if (!bf::readFileBytes(filePath, raw, readError)) {
        error = "не удалось открыть файл словаря: " + filePath + " (" + readError + ")";
        return false;
    }

    std::string text(raw.begin(), raw.end());
    // Словарь мог быть сохранён «Блокнотом» в ANSI (cp1251) — тогда перекодируем,
    // иначе русские слова в нём станут мусором и не совпадут с паролем.
    text = bf::healUtf8(text);

    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        std::string line = text.substr(start, end == std::string::npos ? std::string::npos
                                                                      : end - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back(); // файл может быть в формате CRLF
        }
        if (!line.empty()) {
            dictionary.push_back(line);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }

    if (dictionary.empty()) {
        error = "файл словаря пуст: " + filePath;
        return false;
    }

    return true;
}

BaseResult tryBrootWithBase(const std::vector<std::string> &dictionary,
                            std::string &foundPassword)
{
    foundPassword.clear();

    // Запоминаем документ, пока диалог на экране: если Word его закроет, его надо
    // будет открыть заново, иначе перебирать пароли станет некуда. Уже известный путь
    // (например, найденный при старте программы) не затирается.
    rememberPasswordDialog();
    if (!rememberedDocumentPath().empty()) {
        printlnUtf8("  документ для переоткрытия: " + rememberedDocumentPath());
    }

    if (!findPasswordDialog()) {
        return BaseResult::NoDialog;
    }

    // Сколько раз за один проход пробовали переоткрыть документ — чтобы не зациклиться,
    // если Word вообще отказывается показывать диалог.
    int reopenAttempts = 0;

    std::unordered_set<std::string> tried;
    std::size_t attempts = 0;

    for (const std::string &word : dictionary) {
        std::string candidate = word;
        std::sort(candidate.begin(), candidate.end());

        const bool permute = candidate.size() <= kMaxWordForPermutations;
        std::size_t permutations = 0;

        do {
            if (tried.insert(candidate).second) {
                ++attempts;

                const TryResult result = tryPassword(candidate);
                logAttempt(attempts, candidate, result);
                if (attempts <= 3) {
                    // Первые попытки печатаем с ответом Word даже без --verbose:
                    // по нему видно, доходит ли ввод до диалога.
                    if (!lastErrorText().empty()) {
                        printlnUtf8("  ответ Word: " + lastErrorText());
                    } else if (result != TryResult::Wrong) {
                        // Ответ не опознан — показываем, какие окна Word вообще видны.
                        printlnUtf8("  окна Word после попытки:");
                        const std::string dialogs = describeWordDialogs();
                        printlnUtf8(dialogs.empty() ? "    (ни одного не видно)" : dialogs);
                    }
                }
                if (result == TryResult::Accepted) {
                    foundPassword = candidate;
                    return BaseResult::Found;
                }

                // Окно закрылось или Word не ответил: не сдаёмся сразу — открываем
                // документ заново и продолжаем перебор с того же места.
                if (result == TryResult::NoDialog || result == TryResult::Timeout) {
                    if (reopenAttempts >= 3 || reopenPasswordDialog() == nullptr) {
                        printlnUtf8("");
                        printlnUtf8(std::string("  ") + describe(result));
                        return BaseResult::NotFound;
                    }
                    ++reopenAttempts;
                    printlnUtf8(std::string("  ") + describe(result) +
                                " — открываю документ заново: " +
                                rememberedDocumentPath());
                }

                // Прогресс печатаем не каждой попыткой, иначе консоль «залипает».
                if (attempts % 25 == 0) {
                    printUtf8("\r  проверено попыток: " + std::to_string(attempts) +
                              ", текущий: " + candidate + "        ");
                }
            }

            ++permutations;
        } while (permute && permutations < kMaxPermutationsPerWord &&
                 std::next_permutation(candidate.begin(), candidate.end()));
    }

    printlnUtf8("");
    return BaseResult::NotFound;
}

} // namespace bf::doc
