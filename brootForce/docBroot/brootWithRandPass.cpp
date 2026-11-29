//
// Created by alexandr_eblan on 26.11.2026.
//
// Подбор случайных паролей из заданного алфавита.
//

#include "brootWithRandPass.h"

#include <random>
#include <stdexcept>
#include <unordered_set>

#include "console.h"
#include "wordDialog.h"

namespace bf::doc {

RandResult brootWithUniqPswd(const std::vector<char> &alphabet,
                             int maxLength,
                             int maxAttempts,
                             std::string &foundPassword)
{
    foundPassword.clear();

    if (alphabet.empty() || maxLength <= 0 || maxAttempts <= 0) {
        throw std::invalid_argument("Некорректные параметры генератора");
    }

    rememberPasswordDialog(); // документ нужен, если Word закроет диалог

    if (!findPasswordDialog()) {
        return RandResult::NoDialog;
    }

    int reopenAttempts = 0;

    static std::mt19937 gen(std::random_device{}());
    std::unordered_set<std::string> usedPasswords;

    std::uniform_int_distribution<int> lengthDist(1, maxLength);
    std::uniform_int_distribution<std::size_t> charDist(0, alphabet.size() - 1);

    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        const int length = lengthDist(gen);
        std::string password;
        password.reserve(static_cast<std::size_t>(length));

        for (int i = 0; i < length; ++i) {
            password.push_back(alphabet[charDist(gen)]);
        }

        if (!usedPasswords.insert(password).second) {
            continue; // такой пароль уже пробовали
        }

        const TryResult result = tryPassword(password);
        logAttempt(static_cast<std::size_t>(attempt) + 1, password, result);
        if (result == TryResult::Accepted) {
            foundPassword = password;
            return RandResult::Found;
        }

        if (result == TryResult::NoDialog || result == TryResult::Timeout) {
            if (reopenAttempts >= 3 || reopenPasswordDialog() == nullptr) {
                printlnUtf8(std::string("  ") + describe(result));
                return RandResult::Exhausted;
            }
            ++reopenAttempts;
            printlnUtf8(std::string("  ") + describe(result) +
                        " — открываю документ заново: " + rememberedDocumentPath());
        }
    }

    return RandResult::Exhausted;
}

} // namespace bf::doc
