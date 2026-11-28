//
// Created by alexandr_eblan on 28.11.2026.
//

#include "brootMDBFile.h"

bool GetJet4DatabasePassword(const std::string& filePath, std::wstring& password, std::string& error)
{
    password.clear();
    error.clear();

    if (filePath.empty()) {
        error = "Не указан путь к файлу";
        return false;
    }

    std::ifstream file(filePath, std::ios::binary);

    if (!file) {
        error = "Не удалось открыть файл";
        return false;
    }

    unsigned char header[0x7A] = {};
    file.read(reinterpret_cast<char*>(header), sizeof(header));

    if (file.gcount() != sizeof(header)) {
        error = "Файл слишком маленький";
        return false;
    }

    const char signature[] = "Standard Jet DB";

    if (std::memcmp(
            header + 0x04,
            signature,
            sizeof(signature) - 1) != 0) {
        error = "Это не стандартный MDB-файл Jet";
        return false;
    }

    // Маркер версии 1 соответствует Jet 4.
    if (header[0x14] != 1 ||
        header[0x15] != 0 ||
        header[0x16] != 0 ||
        header[0x17] != 0) {
        error = "Поддерживается только формат Jet 4";
        return false;
    }

    // Маска части заголовка, содержащей пароль и дату.
    const unsigned char headerMask[] = {
        0xB5, 0x6F, 0x03, 0x62, 0x61, 0x08, 0xC2, 0x55,
        0xEB, 0xA9, 0x67, 0x72, 0x43, 0x3F, 0x00, 0x9C,
        0x7A, 0x9F, 0x90, 0xFF, 0x80, 0x9A, 0x31, 0xC5,
        0x79, 0xBA, 0xED, 0x30, 0xBC, 0xDF, 0xCC, 0x9D,
        0x63, 0xD9, 0xE4, 0xC3, 0x7B, 0x42, 0xFB, 0x8A,
        0xBC, 0x4E, 0x86, 0xFB, 0xEC, 0x37, 0x5D, 0x44,
        0x9C, 0xFA, 0xC6, 0x5E, 0x28, 0xE6, 0x13, 0xB6,
        0x8A, 0x60, 0x54, 0x94, 0x7B, 0x36, 0xF5, 0x72,
        0xDF, 0xB1, 0x77, 0xF4, 0x13, 0x43, 0xCF, 0xAF,
        0xB1, 0x33, 0x34, 0x61, 0x79, 0x5B, 0x92, 0xB5,
        0x7C, 0x2A, 0x05, 0xF1, 0x7C, 0x99, 0x01, 0x1B,
        0x98, 0xFD, 0x12, 0x4F, 0x4A, 0x94, 0x6C, 0x3E,
        0x60, 0x26
    };

    const size_t maskedOffset = 0x18;

    for (size_t i = 0; i < sizeof(headerMask); ++i) {
        header[maskedOffset + i] ^= headerMask[i];
    }

    // Дата хранится как little-endian IEEE 754 double.
    // Этот пример рассчитан на Windows x86/x64.
    double dateValue = 0;
    std::memcpy(&dateValue, header + 0x72, sizeof(dateValue));

    if (!std::isfinite(dateValue) ||
        dateValue < std::numeric_limits<std::int32_t>::min() ||
        dateValue > std::numeric_limits<std::int32_t>::max()) {
        error = "Некорректная дата в заголовке MDB";
        return false;
    }

    const std::int32_t dateInt =
        static_cast<std::int32_t>(dateValue);

    const std::uint32_t key =
        static_cast<std::uint32_t>(dateInt);

    unsigned char passwordBytes[40];

    for (size_t i = 0; i < sizeof(passwordBytes); ++i) {
        unsigned char maskByte = static_cast<unsigned char>(
            (key >> (8 * (i % 4))) & 0xFF
        );

        passwordBytes[i] = header[0x42 + i] ^ maskByte;
    }

    // Преобразуем UTF-16LE в std::wstring.
    // В Windows wchar_t занимает 2 байта.
    for (size_t i = 0; i < sizeof(passwordBytes); i += 2) {
        unsigned int ch =
            static_cast<unsigned int>(passwordBytes[i]) |
            (static_cast<unsigned int>(passwordBytes[i + 1]) << 8);

        if (ch == 0) {
            break;
        }

        password.push_back(static_cast<wchar_t>(ch));
    }
    file.close();
    return true;
}