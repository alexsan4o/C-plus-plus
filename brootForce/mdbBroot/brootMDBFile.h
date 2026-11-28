//
// Created by alexandr_eblan on 28.11.2026.
// Исправленная версия: пароль БД Jet 3/Jet 4 читается из page 0 с учётом маски заголовка.
//
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifndef BROOTFORCE_BROOTMDBFILE_H
#define BROOTFORCE_BROOTMDBFILE_H

namespace bf::jet {

// Размер первого байта страницы заголовка, которого достаточно для разбора.
// Заголовок БД полностью укладывается в первые 0x200 байт файла.
inline constexpr std::size_t kHeaderBytes = 0x200;

// Версия формата Jet. Access 97 — Jet 3, Access 2000/2002/2003 — Jet 4.
enum class Version { Jet3, Jet4 };

struct DatabaseInfo {
    Version version = Version::Jet4;
    std::uint16_t pageSize = 0;      // 2048 для Jet 3, 4096 для Jet 4
    std::uint16_t codePage = 0;      // кодовая страница текста БД
    std::uint16_t sortOrder = 0;     // порядок сортировки базы
    double creationDate = 0.0;       // дата создания: дни от 1899-12-30 (только Jet 4)
    bool hasPassword = false;        // установлен ли пароль на открытие БД
    std::string password;            // пароль в UTF-8 (пусто, если не найден)
    std::vector<std::uint8_t> rawPasswordField; // сырые байты поля пароля из файла
};

// Разбирает уже прочитанный заголовок (первые 0x200 байт файла) и декодирует пароль.
// Отдельная функция нужна, чтобы тестировать разбор без файлов на диске.
bool decodeJetHeader(const std::vector<std::uint8_t> &header,
                     DatabaseInfo &info,
                     std::string &error);

// Читает MDB-файл (Jet 3/Jet 4) и декодирует пароль базы.
bool GetJetDatabasePassword(const std::string &filePath,
                            DatabaseInfo &info,
                            std::string &error);

// Упрощённая обёртка, повторяющая исходный API: только пароль.
bool GetJet4DatabasePassword(const std::string &filePath,
                             std::wstring &password,
                             std::string &error);

// Самопроверка декодера на синтетических заголовках Jet 3/Jet 4.
// Возвращает true, если все проверки прошли. Сообщения — в std::ostream.
bool runSelfTest(std::ostream &out);

} // namespace bf::jet

#endif // BROOTFORCE_BROOTMDBFILE_H
