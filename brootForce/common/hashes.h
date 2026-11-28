//
// MD5, SHA-1 и RC4 — минимальные реализации, нужные для проверки пароля .doc
// (RC4 CryptoAPI использует SHA-1, «старый» RC4 — MD5).
//
#pragma once

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <vector>

#ifndef BROOTFORCE_HASHES_H
#define BROOTFORCE_HASHES_H

namespace bf::crypto {

using Bytes = std::vector<std::uint8_t>;

// --- MD5 -------------------------------------------------------------------
class Md5 {
public:
    Md5();
    void update(const std::uint8_t *data, std::size_t size);
    void update(const Bytes &data) { update(data.data(), data.size()); }
    Bytes final();

private:
    void transform(const std::uint8_t block[64]);

    std::uint32_t state_[4]{};
    std::uint8_t buffer_[64]{};
    std::size_t bufferSize_ = 0;
    std::uint64_t totalBits_ = 0;
};

// --- SHA-1 -----------------------------------------------------------------
class Sha1 {
public:
    Sha1();
    void update(const std::uint8_t *data, std::size_t size);
    void update(const Bytes &data) { update(data.data(), data.size()); }
    Bytes final();

private:
    void transform(const std::uint8_t block[64]);

    std::uint32_t state_[5]{};
    std::uint8_t buffer_[64]{};
    std::size_t bufferSize_ = 0;
    std::uint64_t totalBits_ = 0;
};

// --- RC4 -------------------------------------------------------------------
class Rc4 {
public:
    explicit Rc4(const Bytes &key);
    // Шифрование/расшифрование следующим куском потока: состояние RC4 сохраняется.
    Bytes process(const Bytes &data);

private:
    std::uint8_t s_[256]{};
    std::size_t i_ = 0;
    std::size_t j_ = 0;
};

// Разовые обёртки.
Bytes md5(const Bytes &data);
Bytes sha1(const Bytes &data);

// UTF-8 -> UTF-16LE (так Office кодирует пароль перед хешированием).
Bytes utf8ToUtf16le(const std::string &text);

// Байты -> строка в hex (для самопроверки и сообщений).
std::string toHex(const Bytes &data);

// Самопроверка MD5/SHA-1/RC4 на известных векторах.
bool runSelfTest(std::ostream &out);

} // namespace bf::crypto

#endif // BROOTFORCE_HASHES_H
