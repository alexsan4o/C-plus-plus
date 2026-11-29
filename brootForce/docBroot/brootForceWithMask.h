//
// Created by alexandr_eblan on 26.11.2026.
//
// Подбор паролей по маске «Фамилия + 4 цифры».
//
#pragma once

#include <string>

#ifndef BROOTFORCE_BROOTFORCEWITHMASK_H
#define BROOTFORCE_BROOTFORCEWITHMASK_H

namespace bf::doc {

enum class MaskResult {
    Found,      // пароль найден (лежит в foundPassword)
    Exhausted,  // все комбинации перебраны
    NoDialog    // окно ввода пароля Word не найдено
};

// Приводит фамилию к виду «Иванов» (первая буква заглавная, остальные строчные).
std::string formatBase(std::string base);

// Перебирает пароли вида <Фамилия><0000..9999> без повторов.
// maxSeconds — предел времени на одну фамилию (через окно Word попытка идёт секунды).
MaskResult generateMaskedPassword(const std::string &rawSurname,
                                  int maxSeconds,
                                  std::string &foundPassword);

} // namespace bf::doc

#endif // BROOTFORCE_BROOTFORCEWITHMASK_H
