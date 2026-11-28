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
#include <fstream>
#include <unordered_set>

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
    std::ifstream file(filePath);
    if (!file) {
        error = "не удалось открыть файл словаря: " + filePath;
        return false;
    }

    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back(); // файл может быть в формате CRLF
        }
        if (!line.empty()) {
            dictionary.push_back(line);
        }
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

    if (!findPasswordDialog()) {
        return BaseResult::NoDialog;
    }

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
                if (result == TryResult::Accepted) {
                    foundPassword = candidate;
                    return BaseResult::Found;
                }

                if (result == TryResult::NoDialog || result == TryResult::Timeout) {
                    printlnUtf8("");
                    printlnUtf8(std::string("  ") + describe(result));
                    return BaseResult::NotFound;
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
