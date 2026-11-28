//
// Подбор пароля .doc по хэшу из самого файла (без Word и без окон).
//
// В зашифрованном документе Word лежит не пароль, а его «хэш» — verifier:
//   encryptedVerifier + encryptedVerifierHash. Пароль проверяется локально,
//   поэтому перебор идёт на порядки быстрее, чем через окно Word.
//
// Поддерживаются два способа шифрования .doc (Word 97-2003):
//   * «RC4» (Word 97): MD5, verifier 16 байт;
//   * RC4 CryptoAPI (Word 2000-2003): SHA-1, ключ из SHA-1(salt + пароль UTF-16LE),
//     длина ключа из заголовка (обычно 40 или 128 бит).
// XOR-обфускация (fObfuscated) здесь не поддерживается: в ней проверочного хэша нет.
//
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifndef BROOTFORCE_DOCPASSWORDHASH_H
#define BROOTFORCE_DOCPASSWORDHASH_H

namespace bf::doc::hash {

using Bytes = std::vector<std::uint8_t>;

enum class Cipher {
    Rc4,          // Word 97, MD5
    Rc4CryptoApi  // Word 2000-2003, SHA-1
};

struct DocEncryption {
    Cipher cipher = Cipher::Rc4CryptoApi;
    std::uint32_t headerSize = 0;    // длина EncryptionHeader
    std::uint32_t algId = 0;         // 0x6801 — RC4
    std::uint32_t algIdHash = 0;     // 0x8004 — SHA-1, 0 — MD5
    std::uint32_t keyBits = 0;       // 40 или 128
    std::uint32_t providerType = 0;
    std::string cspName;             // имя криптопровайдера из заголовка
    Bytes salt;                      // 16 байт
    Bytes encryptedVerifier;         // 16 байт
    Bytes encryptedVerifierHash;     // 16 или 20 байт
    std::uint32_t verifierHashSize = 0;
};

// Читает зашифрованный .doc и достаёт параметры шифрования из FIB и таблицы.
// Возвращает false с текстом ошибки, если файл не зашифрован или формат не поддержан.
bool readEncryption(const std::string &path, DocEncryption &info, std::string &error);

// Проверяет один пароль по verifier'у из файла.
bool verifyPassword(const DocEncryption &info, const std::string &password);

// Подбирает пароль по словарю (каждое слово как есть) и, если нужно,
// перебором по маске «маленькие латинские буквы + цифры» заданной длины.
struct BruteOptions {
    bool bruteForce = false;
    int minLength = 4;
    int maxLength = 6;
    std::uint64_t maxAttempts = 2000000;
};

struct BruteResult {
    bool found = false;
    std::string password;
    std::uint64_t attempts = 0;
    bool limitReached = false; // перебор остановлен по лимиту, а не закончился
};

BruteResult crack(const DocEncryption &info,
                  const std::vector<std::string> &dictionary,
                  const BruteOptions &options);

// Самопроверка на встроенных векторах (без файлов).
bool runSelfTest(std::ostream &out);

} // namespace bf::doc::hash

#endif // BROOTFORCE_DOCPASSWORDHASH_H
