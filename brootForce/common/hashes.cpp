//
// MD5, SHA-1 и RC4 для проверки пароля .doc.
//
// Реализации намеренно простые и читаемые (учебная лабораторная), без оптимизаций:
// на 1000 попыток подбора это не влияет.
//

#include "hashes.h"

#include <cstring>
#include <ostream>
#include <utility>

namespace bf::crypto {
namespace {

inline std::uint32_t rotl32(std::uint32_t value, unsigned bits) {
    return (value << bits) | (value >> (32 - bits));
}

inline std::uint32_t rotr32(std::uint32_t value, unsigned bits) {
    return (value >> bits) | (value << (32 - bits));
}

inline std::uint32_t readLe32(const std::uint8_t *data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

inline void writeLe32(std::uint8_t *out, std::uint32_t value) {
    out[0] = static_cast<std::uint8_t>(value & 0xFF);
    out[1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    out[2] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    out[3] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
}

inline void writeBe32(std::uint8_t *out, std::uint32_t value) {
    out[0] = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    out[1] = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    out[2] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    out[3] = static_cast<std::uint8_t>(value & 0xFF);
}

inline void writeLe64(std::uint8_t *out, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        out[i] = static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF);
    }
}

const std::uint32_t kMd5K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a,
    0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be,
    0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
    0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8,
    0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
    0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa,
    0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
    0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1,
    0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};

const unsigned kMd5Shift[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

} // namespace

// ---------------------------------------------------------------- MD5

Md5::Md5() {
    state_[0] = 0x67452301;
    state_[1] = 0xefcdab89;
    state_[2] = 0x98badcfe;
    state_[3] = 0x10325476;
}

void Md5::transform(const std::uint8_t block[64]) {
    std::uint32_t m[16];
    for (int i = 0; i < 16; ++i) {
        m[i] = readLe32(block + 4 * i);
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];

    for (int i = 0; i < 64; ++i) {
        std::uint32_t f = 0;
        int g = 0;

        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) % 16;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) % 16;
        }

        const std::uint32_t tmp = d;
        d = c;
        c = b;
        b = b + rotl32(a + f + kMd5K[i] + m[g], kMd5Shift[i]);
        a = tmp;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
}

void Md5::update(const std::uint8_t *data, std::size_t size) {
    totalBits_ += static_cast<std::uint64_t>(size) * 8;

    while (size > 0) {
        const std::size_t space = 64 - bufferSize_;
        const std::size_t take = size < space ? size : space;
        std::memcpy(buffer_ + bufferSize_, data, take);
        bufferSize_ += take;
        data += take;
        size -= take;

        if (bufferSize_ == 64) {
            transform(buffer_);
            bufferSize_ = 0;
        }
    }
}

Bytes Md5::final() {
    const std::uint64_t bits = totalBits_;

    const std::uint8_t padByte = 0x80;
    update(&padByte, 1);

    const std::uint8_t zero = 0x00;
    while (bufferSize_ != 56) {
        update(&zero, 1);
    }

    std::uint8_t length[8];
    writeLe64(length, bits);
    update(length, 8);

    Bytes digest(16);
    for (int i = 0; i < 4; ++i) {
        writeLe32(digest.data() + 4 * i, state_[i]);
    }
    return digest;
}

// ---------------------------------------------------------------- SHA-1

Sha1::Sha1() {
    state_[0] = 0x67452301;
    state_[1] = 0xEFCDAB89;
    state_[2] = 0x98BADCFE;
    state_[3] = 0x10325476;
    state_[4] = 0xC3D2E1F0;
}

void Sha1::transform(const std::uint8_t block[64]) {
    std::uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[4 * i]) << 24) |
               (static_cast<std::uint32_t>(block[4 * i + 1]) << 16) |
               (static_cast<std::uint32_t>(block[4 * i + 2]) << 8) |
               static_cast<std::uint32_t>(block[4 * i + 3]);
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];

    for (int i = 0; i < 80; ++i) {
        std::uint32_t f = 0;
        std::uint32_t k = 0;

        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }

        const std::uint32_t tmp = rotl32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl32(b, 30);
        b = a;
        a = tmp;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
}

void Sha1::update(const std::uint8_t *data, std::size_t size) {
    totalBits_ += static_cast<std::uint64_t>(size) * 8;

    while (size > 0) {
        const std::size_t space = 64 - bufferSize_;
        const std::size_t take = size < space ? size : space;
        std::memcpy(buffer_ + bufferSize_, data, take);
        bufferSize_ += take;
        data += take;
        size -= take;

        if (bufferSize_ == 64) {
            transform(buffer_);
            bufferSize_ = 0;
        }
    }
}

Bytes Sha1::final() {
    const std::uint64_t bits = totalBits_;

    const std::uint8_t padByte = 0x80;
    update(&padByte, 1);

    const std::uint8_t zero = 0x00;
    while (bufferSize_ != 56) {
        update(&zero, 1);
    }

    std::uint8_t length[8];
    for (int i = 0; i < 8; ++i) {
        length[i] = static_cast<std::uint8_t>((bits >> (56 - 8 * i)) & 0xFF);
    }
    update(length, 8);

    Bytes digest(20);
    for (int i = 0; i < 5; ++i) {
        writeBe32(digest.data() + 4 * i, state_[i]);
    }
    return digest;
}

// ---------------------------------------------------------------- RC4

Rc4::Rc4(const Bytes &key) {
    for (std::size_t i = 0; i < 256; ++i) {
        s_[i] = static_cast<std::uint8_t>(i);
    }

    if (key.empty()) {
        return;
    }

    std::size_t j = 0;
    for (std::size_t i = 0; i < 256; ++i) {
        j = (j + s_[i] + key[i % key.size()]) & 0xFF;
        std::swap(s_[i], s_[j]);
    }
}

Bytes Rc4::process(const Bytes &data) {
    Bytes out(data.size());
    for (std::size_t k = 0; k < data.size(); ++k) {
        i_ = (i_ + 1) & 0xFF;
        j_ = (j_ + s_[i_]) & 0xFF;
        std::swap(s_[i_], s_[j_]);
        const std::uint8_t keyByte = s_[(s_[i_] + s_[j_]) & 0xFF];
        out[k] = static_cast<std::uint8_t>(data[k] ^ keyByte);
    }
    return out;
}

// ---------------------------------------------------------------- обёртки

Bytes md5(const Bytes &data) {
    Md5 hash;
    hash.update(data);
    return hash.final();
}

Bytes sha1(const Bytes &data) {
    Sha1 hash;
    hash.update(data);
    return hash.final();
}

Bytes utf8ToUtf16le(const std::string &text) {
    Bytes out;
    out.reserve(text.size() * 2);

    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t cp = 0;
        std::size_t extra = 0;

        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1Fu;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0Fu;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07u;
            extra = 3;
        } else {
            cp = 0xFFFD;
        }

        if (i + extra >= text.size()) {
            cp = 0xFFFD;
            extra = 0;
        } else {
            for (std::size_t k = 1; k <= extra; ++k) {
                cp = (cp << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
            }
        }

        if (cp < 0x10000) {
            out.push_back(static_cast<std::uint8_t>(cp & 0xFF));
            out.push_back(static_cast<std::uint8_t>((cp >> 8) & 0xFF));
        } else {
            cp -= 0x10000;
            const std::uint32_t high = 0xD800 + (cp >> 10);
            const std::uint32_t low = 0xDC00 + (cp & 0x3FF);
            out.push_back(static_cast<std::uint8_t>(high & 0xFF));
            out.push_back(static_cast<std::uint8_t>((high >> 8) & 0xFF));
            out.push_back(static_cast<std::uint8_t>(low & 0xFF));
            out.push_back(static_cast<std::uint8_t>((low >> 8) & 0xFF));
        }

        i += extra + 1;
    }

    return out;
}

std::string toHex(const Bytes &data) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2);
    for (const std::uint8_t byte : data) {
        out.push_back(digits[byte >> 4]);
        out.push_back(digits[byte & 0x0F]);
    }
    return out;
}

// ---------------------------------------------------------------- самопроверка

bool runSelfTest(std::ostream &out) {
    bool ok = true;

    const auto check = [&out, &ok](const char *name, const std::string &got,
                                   const std::string &want) {
        const bool passed = got == want;
        out << (passed ? "[ OK ]   " : "[ FAIL ] ") << name << '\n';
        if (!passed) {
            out << "         получено: " << got << ", ожидалось: " << want << '\n';
        }
        ok = ok && passed;
    };

    const auto fromString = [](const std::string &text) {
        return Bytes(text.begin(), text.end());
    };

    check("MD5(\"\")", toHex(md5(fromString(""))), "d41d8cd98f00b204e9800998ecf8427e");
    check("MD5(\"abc\")", toHex(md5(fromString("abc"))), "900150983cd24fb0d6963f7d28e17f72");
    check("MD5(55 байт)", toHex(md5(fromString(std::string(55, 'a')))),
          "ef1772b6dff9a122358552954ad0df65");
    check("MD5(64 байта)", toHex(md5(fromString(std::string(64, 'a')))),
          "014842d480b571495a4a0363793f7367");

    check("SHA-1(\"\")", toHex(sha1(fromString(""))),
          "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    check("SHA-1(\"abc\")", toHex(sha1(fromString("abc"))),
          "a9993e364706816aba3e25717850c26c9cd0d89d");
    check("SHA-1(1 млн 'a')", toHex(sha1(fromString(std::string(1000000, 'a')))),
          "34aa973cd4c4daa4f61eeb2bdbad27316534016f");

    const Bytes rc4 = Rc4(fromString("Key")).process(fromString("Plaintext"));
    check("RC4(\"Key\", \"Plaintext\")", toHex(rc4), "bbf316e8d940af0ad3");

    check("UTF-8 -> UTF-16LE(\"abc\")", toHex(utf8ToUtf16le("abc")), "610062006300");
    check("UTF-8 -> UTF-16LE(\"я\")", toHex(utf8ToUtf16le("я")), "4f04");

    out << (ok ? "Самопроверка MD5/SHA-1/RC4 пройдена.\n"
               : "Самопроверка MD5/SHA-1/RC4 НЕ пройдена.\n");
    return ok;
}

} // namespace bf::crypto
