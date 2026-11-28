//
// Created by alexandr_eblan on 26.11.2026.
//
// Подбор пароля по словарю (файл со списком слабых паролей).
//
#pragma once

#include <string>
#include <vector>

#ifndef BROOTFORCE_BROOTWITHBASE_H
#define BROOTFORCE_BROOTWITHBASE_H

namespace bf::doc {

enum class BaseResult {
    Found,        // пароль найден
    NotFound,     // словарь закончился, окно Word так и не открылось
    NoDialog      // окно ввода пароля Word не найдено
};

// Перебирает словарь: каждое слово и все его перестановки.
// Если пароль найден, сохраняет его в foundPassword и возвращает BaseResult::Found.
BaseResult tryBrootWithBase(const std::vector<std::string> &dictionary,
                            std::string &foundPassword);

// Читает словарь из файла (по одному паролю в строке).
bool loadDictionary(const std::string &filePath,
                    std::vector<std::string> &dictionary,
                    std::string &error);

} // namespace bf::doc

#endif // BROOTFORCE_BROOTWITHBASE_H
