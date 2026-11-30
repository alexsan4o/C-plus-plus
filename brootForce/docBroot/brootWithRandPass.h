//
// Created by alexandr_eblan on 26.11.2026.
//
// Подбор случайных паролей из заданного алфавита.
//
#pragma once

#include <string>
#include <vector>

#ifndef BROOTFORCE_BROOTWITHRANDPASS_H
#define BROOTFORCE_BROOTWITHRANDPASS_H

namespace bf::doc {

enum class RandResult {
    Found,      // пароль найден (лежит в foundPassword)
    Exhausted,  // лимит попыток исчерпан
    NoDialog    // окно ввода пароля Word не найдено
};

// Перебирает случайные строки длиной 1..maxLength из alphabet, не повторяя их.
// Останавливается по числу попыток ИЛИ по времени (maxSeconds): через окно Word
// одна попытка занимает секунды, и по числу попыток этап шёл бы часами.
RandResult brootWithUniqPswd(const std::vector<char> &alphabet,
                             int maxLength,
                             int maxAttempts,
                             int maxSeconds,
                             std::string &foundPassword);

} // namespace bf::doc

#endif // BROOTFORCE_BROOTWITHRANDPASS_H
