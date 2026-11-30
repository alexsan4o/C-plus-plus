//
// Created by alexandr_eblan on 26.11.2026.
//
// Подбор паролей по маске «Фамилия + 4 цифры».
//

#include "brootForceWithMask.h"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <unordered_set>

#include "console.h"
#include "wordDialog.h"

namespace bf::doc {

std::string formatBase(std::string base) {
    if (base.empty()) {
        return base;
    }
    base[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(base[0])));
    for (std::size_t i = 1; i < base.size(); ++i) {
        base[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(base[i])));
    }
    return base;
}

MaskResult generateMaskedPassword(const std::string &rawSurname,
                                  int maxSeconds,
                                  std::string &foundPassword)
{
    foundPassword.clear();

    if (rawSurname.empty()) {
        throw std::invalid_argument("Фамилия не может быть пустой");
    }

    rememberPasswordDialog(); // документ нужен, если Word закроет диалог

    if (!findPasswordDialog()) {
        return MaskResult::NoDialog;
    }

    int reopenAttempts = 0;

    static std::mt19937 gen(std::random_device{}());
    std::unordered_set<std::string> usedPasswords;

    std::uniform_int_distribution<int> numDist(0, 9999);
    const std::string prefix = formatBase(rawSurname);

    // Ровно 10 000 уникальных комбинаций; берём с запасом на повторы.
    constexpr int kMaxAttempts = 50000;

    const auto startedAt = std::chrono::steady_clock::now();
    const auto limit = std::chrono::seconds(maxSeconds);

    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        if (std::chrono::steady_clock::now() - startedAt > limit) {
            printlnUtf8("  истекло время на эту фамилию (" + std::to_string(maxSeconds) +
                        " с), попыток сделано: " + std::to_string(attempt));
            return MaskResult::Exhausted;
        }

        char digits[5] = {};
        std::snprintf(digits, sizeof(digits), "%04d", numDist(gen));

        const std::string password = prefix + digits;
        if (!usedPasswords.insert(password).second) {
            continue;
        }

        const TryResult result = tryPassword(password);
        logAttempt(static_cast<std::size_t>(attempt) + 1, password, result);
        if ((attempt + 1) % 10 == 0) {
            printUtf8("\r  проверено: " + std::to_string(attempt + 1));
            std::fflush(stdout);
        }
        if (result == TryResult::Accepted) {
            foundPassword = password;
            return MaskResult::Found;
        }

        if (result == TryResult::NoDialog || result == TryResult::Timeout) {
            if (reopenAttempts >= 3 || reopenPasswordDialog() == nullptr) {
                printlnUtf8(std::string("  ") + describe(result));
                return MaskResult::Exhausted;
            }
            ++reopenAttempts;
            printlnUtf8(std::string("  ") + describe(result) +
                        " — открываю документ заново: " + rememberedDocumentPath());
        }
    }

    return MaskResult::Exhausted;
}

} // namespace bf::doc
