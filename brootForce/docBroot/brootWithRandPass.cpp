//
// Created by alexandr_eblan on 26.11.2026.
//
// Подбор случайных паролей из заданного алфавита.
//

#include "brootWithRandPass.h"

#include <chrono>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <unordered_set>

#include "console.h"
#include "wordDialog.h"

namespace bf::doc {

RandResult brootWithUniqPswd(const std::vector<char> &alphabet,
                             int maxLength,
                             int maxAttempts,
                             int maxSeconds,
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
    // Ограничение по ВРЕМЕНИ, а не только по числу попыток: через окно Word одна
    // попытка занимает секунды, и 1000 попыток — это часы. Пользователь должен
    // получать управление назад через разумное время.
    const auto startedAt = std::chrono::steady_clock::now();
    const auto limit = std::chrono::seconds(maxSeconds);

    static std::mt19937 gen(std::random_device{}());
    std::unordered_set<std::string> usedPasswords;

    std::uniform_int_distribution<int> lengthDist(1, maxLength);
    std::uniform_int_distribution<std::size_t> charDist(0, alphabet.size() - 1);

    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        if (std::chrono::steady_clock::now() - startedAt > limit) {
            printlnUtf8("  истекло время на этот этап (" + std::to_string(maxSeconds) +
                        " с), попыток сделано: " + std::to_string(attempt));
            return RandResult::Exhausted;
        }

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
        if ((attempt + 1) % 10 == 0) {
            printUtf8("\r  проверено: " + std::to_string(attempt + 1) + " из " +
                      std::to_string(maxAttempts));
            std::fflush(stdout);
        }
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
