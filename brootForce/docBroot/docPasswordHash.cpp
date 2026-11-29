//
// Подбор пароля .doc по хэшу из файла. Формат разобран по [MS-DOC] / [MS-OFFCRYPTO]
// и сверен с реализацией msoffcrypto-tool.
//

#include "docPasswordHash.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <ostream>
#include <sstream>

#include "cfb.h"
#include "console.h"
#include "hashes.h"

namespace bf::doc::hash {
namespace {

constexpr std::uint16_t kFibSignature = 0xA5EC; // wIdent документа Word

// Смещения в FibBase (первые 0x20 байт потока WordDocument).
constexpr std::size_t kOffsetFlags = 0x0A;
constexpr std::size_t kOffsetKey = 0x0E; // fObfuscated: IKey, иначе lKey

// Биты поля flags.
constexpr std::uint16_t kFlagEncrypted = 1u << 8;
constexpr std::uint16_t kFlagWhichTable = 1u << 9;
constexpr std::uint16_t kFlagObfuscated = 1u << 15;

// Значения из EncryptionHeader.
constexpr std::uint32_t kAlgIdRc4 = 0x6801;
constexpr std::uint32_t kAlgIdHashSha1 = 0x8004;

std::uint16_t readU16(const Bytes &data, std::size_t offset) {
    if (offset + 2 > data.size()) {
        return 0;
    }
    return static_cast<std::uint16_t>(data[offset] | (data[offset + 1] << 8));
}

std::uint32_t readU32(const Bytes &data, std::size_t offset) {
    if (offset + 4 > data.size()) {
        return 0;
    }
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

Bytes slice(const Bytes &data, std::size_t offset, std::size_t size) {
    if (offset >= data.size()) {
        return {};
    }
    const std::size_t end = std::min(data.size(), offset + size);
    return Bytes(data.begin() + static_cast<std::ptrdiff_t>(offset),
                 data.begin() + static_cast<std::ptrdiff_t>(end));
}

Bytes concat(std::initializer_list<Bytes> parts) {
    Bytes out;
    for (const Bytes &part : parts) {
        out.insert(out.end(), part.begin(), part.end());
    }
    return out;
}

Bytes blockBytes(std::uint32_t block) {
    return {static_cast<std::uint8_t>(block & 0xFF),
            static_cast<std::uint8_t>((block >> 8) & 0xFF),
            static_cast<std::uint8_t>((block >> 16) & 0xFF),
            static_cast<std::uint8_t>((block >> 24) & 0xFF)};
}

// Ключ шифрования RC4 CryptoAPI: SHA-1(salt + password_utf16le), затем SHA-1(этот хэш + номер блока).
Bytes cryptoApiKey(const DocEncryption &info, const std::string &password, std::uint32_t block) {
    const Bytes passwordBytes = crypto::utf8ToUtf16le(password);
    Bytes h0 = crypto::sha1(concat({info.salt, passwordBytes}));
    Bytes hFinal = crypto::sha1(concat({h0, blockBytes(block)}));

    const std::uint32_t keyBits = info.keyBits == 0 ? 40 : info.keyBits;
    Bytes key;
    if (keyBits == 40) {
        // 40-битный ключ дополняется нулями до 16 байт — так же, как это делает Office.
        key = slice(hFinal, 0, 5);
        key.resize(16, 0);
    } else {
        key = slice(hFinal, 0, keyBits / 8);
    }
    return key;
}

// Ключ «старого» RC4 (Word 97): MD5(пароль), затем MD5(5 байт + salt) и MD5(5 байт + блок).
Bytes legacyRc4Key(const DocEncryption &info, const std::string &password, std::uint32_t block) {
    const Bytes passwordBytes = crypto::utf8ToUtf16le(password);
    const Bytes h0 = crypto::md5(passwordBytes);
    const Bytes truncated = slice(h0, 0, 5);

    Bytes buffer;
    buffer.reserve(16 * (truncated.size() + info.salt.size()));
    for (int i = 0; i < 16; ++i) {
        buffer.insert(buffer.end(), truncated.begin(), truncated.end());
        buffer.insert(buffer.end(), info.salt.begin(), info.salt.end());
    }

    const Bytes h1 = crypto::md5(buffer);
    const Bytes h1Truncated = slice(h1, 0, 5);
    const Bytes hFinal = crypto::md5(concat({h1Truncated, blockBytes(block)}));
    return slice(hFinal, 0, 16);
}

} // namespace

// ---------------------------------------------------------------- разбор файла

bool readEncryption(const std::string &path, DocEncryption &info, std::string &error) {
    info = DocEncryption{};
    error.clear();

    {
        // Отдельное сообщение для .docx/.zip: там другой формат, OLE2 не поможет.
        std::vector<std::uint8_t> probe;
        std::string probeError;
        if (bf::readFileHead(path, 4, probe, probeError) && probe.size() >= 2 &&
            probe[0] == 'P' && probe[1] == 'K') {
            error = "это файл OOXML (.docx/.zip): поддерживаются только .doc Word 97-2003";
            return false;
        }
    }

    cfb::CompoundFile file;
    if (!file.open(path, error)) {
        return false;
    }

    Bytes wordDocument;
    if (!file.readStream("WordDocument", wordDocument, error)) {
        error = "не удалось прочитать поток WordDocument: " + error;
        return false;
    }

    if (readU16(wordDocument, 0) != kFibSignature) {
        error = "это не документ Word (неверная сигнатура WordDocument)";
        return false;
    }

    const std::uint16_t flags = readU16(wordDocument, kOffsetFlags);
    const bool encrypted = (flags & kFlagEncrypted) != 0;
    const bool obfuscated = (flags & kFlagObfuscated) != 0;

    if (!encrypted) {
        error = "документ не зашифрован: пароля на открытие нет, подбирать нечего";
        return false;
    }

    if (obfuscated) {
        error = "документ защищён XOR-обфускацией: проверочного хэша в файле нет, "
                "подбор по хэшу невозможен (остаётся подбор через окно Word)";
        return false;
    }

    const std::uint32_t lKey = readU32(wordDocument, kOffsetKey);
    if (lKey == 0) {
        error = "повреждённый документ: пустая длина заголовка шифрования (lKey = 0)";
        return false;
    }

    const std::string tableName = (flags & kFlagWhichTable) ? "1Table" : "0Table";
    Bytes table;
    if (!file.readStream(tableName, table, error)) {
        error = "не удалось прочитать таблицу " + tableName + ": " + error;
        return false;
    }

    // Заголовок шифрования идёт в начале таблицы: 4 байта версии + lKey байт данных.
    if (table.size() < 8) {
        error = "повреждённый документ: таблица " + tableName + " слишком короткая";
        return false;
    }

    const std::uint16_t vMajor = readU16(table, 0);
    const std::uint16_t vMinor = readU16(table, 2);
    std::size_t offset = 4;

    if (vMajor == 1 && vMinor == 1) {
        // Word 97: сразу за версией идут salt(16) + encryptedVerifier(16) + encryptedVerifierHash(16).
        info.cipher = Cipher::Rc4;
        info.algId = 0x6801;
        info.algIdHash = 0; // MD5
        info.keyBits = 40;

        if (table.size() < offset + 48) {
            error = "повреждённый документ: не хватает данных проверки пароля";
            return false;
        }

        info.salt = slice(table, offset, 16);
        info.encryptedVerifier = slice(table, offset + 16, 16);
        info.encryptedVerifierHash = slice(table, offset + 32, 16);
        info.verifierHashSize = 16;
        return true;
    }

    if (vMinor == 2 && vMajor >= 2 && vMajor <= 4) {
        // Word 2000-2003: flags(4) + headerSize(4), далее EncryptionHeader
        // (flags, sizeExtra, algId, algIdHash, keySize, providerType, reserved1, reserved2, CSPName),
        // затем EncryptionVerifier.
        info.cipher = Cipher::Rc4CryptoApi;
        if (table.size() < offset + 8) {
            error = "повреждённый заголовок шифрования";
            return false;
        }

        info.headerSize = readU32(table, offset + 4);
        offset += 8;

        if (info.headerSize > table.size() || table.size() - offset < info.headerSize) {
            error = "повреждённый документ: заголовок шифрования выходит за границы таблицы";
            return false;
        }

        if (info.headerSize < 32) {
            error = "повреждённый документ: слишком короткий EncryptionHeader";
            return false;
        }

        // Внутри EncryptionHeader первые 8 байт — flags и sizeExtra, они нам не нужны.
        info.algId = readU32(table, offset + 8);
        info.algIdHash = readU32(table, offset + 12);
        info.keyBits = readU32(table, offset + 16);
        info.providerType = readU32(table, offset + 20);

        const std::size_t cspSize = info.headerSize - 32;
        const Bytes cspBytes = slice(table, offset + 32, cspSize);
        for (std::size_t i = 0; i + 1 < cspBytes.size(); i += 2) {
            const std::uint16_t ch = static_cast<std::uint16_t>(cspBytes[i] | (cspBytes[i + 1] << 8));
            if (ch == 0) {
                break;
            }
            info.cspName.push_back(ch < 0x80 ? static_cast<char>(ch) : '?');
        }
        offset += info.headerSize;

        if (info.algId != kAlgIdRc4) {
            std::ostringstream msg;
            msg << "документ зашифрован не RC4 (algId = 0x" << std::hex << info.algId
                << "): AES/RC4-CryptoAPI с другим алгоритмом в .doc этой программой не поддержан";
            error = msg.str();
            return false;
        }
    } else {
        std::ostringstream msg;
        msg << "неизвестная версия шифрования " << vMajor << "." << vMinor;
        error = msg.str();
        return false;
    }

    // EncryptionVerifier: размер соли, соль, verifier, размер хэша, зашифрованный хэш.
    const Bytes verifierBlob = slice(table, offset, table.size() - offset);
    if (verifierBlob.size() < 4 + 16 + 16 + 4) {
        error = "повреждённый документ: не хватает данных verifier'а";
        return false;
    }

    const std::uint32_t saltSize = readU32(verifierBlob, 0);
    if (saltSize != 16) {
        error = "повреждённый документ: неожиданный размер соли";
        return false;
    }

    info.salt = slice(verifierBlob, 4, 16);
    info.encryptedVerifier = slice(verifierBlob, 20, 16);
    info.verifierHashSize = readU32(verifierBlob, 36);
    info.encryptedVerifierHash = slice(verifierBlob, 40, 20);

    if (info.encryptedVerifierHash.size() < 16) {
        error = "повреждённый документ: не хватает зашифрованного хэша пароля";
        return false;
    }

    if (info.cipher == Cipher::Rc4) {
        info.encryptedVerifierHash.resize(16);
    }

    return true;
}

bool verifyPassword(const DocEncryption &info, const std::string &password) {
    if (info.salt.empty() || info.encryptedVerifier.empty() || info.encryptedVerifierHash.empty()) {
        return false;
    }

    Bytes key;
    if (info.cipher == Cipher::Rc4) {
        key = legacyRc4Key(info, password, 0);
    } else {
        key = cryptoApiKey(info, password, 0);
    }

    if (key.empty()) {
        return false;
    }

    // Один и тот же поток RC4 расшифровывает сначала verifier, затем его хэш.
    crypto::Rc4 rc4(key);
    const Bytes verifier = rc4.process(info.encryptedVerifier);
    const Bytes verifierHash = rc4.process(info.encryptedVerifierHash);

    Bytes expected;
    if (info.cipher == Cipher::Rc4) {
        expected = crypto::md5(verifier);
    } else if (info.algIdHash == kAlgIdHashSha1) {
        expected = crypto::sha1(verifier);
    } else {
        expected = crypto::md5(verifier);
    }

    const std::size_t compareSize = std::min(expected.size(), verifierHash.size());
    if (compareSize == 0) {
        return false;
    }

    return std::memcmp(expected.data(), verifierHash.data(), compareSize) == 0;
}

// ---------------------------------------------------------------- подбор

namespace {

bool tryCandidate(const DocEncryption &info,
                  const std::string &candidate,
                  std::string &foundPassword,
                  std::uint64_t &attempts)
{
    ++attempts;
    if (verifyPassword(info, candidate)) {
        foundPassword = candidate;
        return true;
    }
    return false;
}

BruteResult bruteForce(const DocEncryption &info,
                       const BruteOptions &options,
                       std::uint64_t &attempts)
{
    BruteResult result;
    const std::string alphabet = "abcdefghijklmnopqrstuvwxyz0123456789";

    for (int length = options.minLength; length <= options.maxLength; ++length) {
        std::string candidate(static_cast<std::size_t>(length), alphabet.front());

        while (true) {
            if (tryCandidate(info, candidate, result.password, attempts)) {
                result.found = true;
                return result;
            }

            if (attempts >= options.maxAttempts) {
                result.limitReached = true;
                return result;
            }

            // Инкремент «по основанию алфавита».
            int position = length - 1;
            while (position >= 0) {
                const std::size_t index = alphabet.find(candidate[static_cast<std::size_t>(position)]);
                if (index + 1 < alphabet.size()) {
                    candidate[static_cast<std::size_t>(position)] = alphabet[index + 1];
                    break;
                }
                candidate[static_cast<std::size_t>(position)] = alphabet.front();
                --position;
            }

            if (position < 0) {
                break; // закончились все комбинации этой длины
            }
        }
    }

    return result;
}

} // namespace

// Приводит фамилию к виду «Tugovikov» / «Иванов»: первая буква заглавная,
// остальные строчные. Работает с ASCII и с UTF-8-кириллицей (буквы не ломаются,
// потому что трогаем только ASCII-диапазон).
std::string formatMaskBase(const std::string &rawSurname) {
    std::string result;
    for (const char ch : rawSurname) {
        if (ch == ' ' || ch == '\t') {
            continue;
        }
        result.push_back(ch);
    }
    if (result.empty()) {
        return result;
    }
    if (result.front() >= 'a' && result.front() <= 'z') {
        result.front() = static_cast<char>(result.front() - 'a' + 'A');
    }
    for (std::size_t i = 1; i < result.size(); ++i) {
        if (result[i] >= 'A' && result[i] <= 'Z') {
            result[i] = static_cast<char>(result[i] - 'A' + 'a');
        }
    }
    return result;
}

// Этап маски «Фамилия + 4 цифры»: <Фамилия>0000..9999.
// Считается по хэшу, поэтому 10 000 вариантов на фамилию — это доли секунды.
BruteResult maskedPasswords(const DocEncryption &info,
                            const BruteOptions &options,
                            std::uint64_t &attempts)
{
    BruteResult result;

    for (const std::string &surname : options.surnames) {
        const std::string base = formatMaskBase(surname);
        if (base.empty()) {
            continue;
        }

        for (int number = 0; number <= 9999; ++number) {
            char digits[5] = {};
            std::snprintf(digits, sizeof(digits), "%04d", number);
            const std::string candidate = base + digits;

            if (tryCandidate(info, candidate, result.password, attempts)) {
                result.found = true;
                return result;
            }
            if (attempts >= options.maxAttempts) {
                result.limitReached = true;
                return result;
            }
        }
    }

    return result;
}

// Словарь: каждое слово как есть, затем все перестановки его букв
// (для слова из 8 символов это 40320 вариантов — быстро, потому что по хэшу).
BruteResult dictionaryFirst(const DocEncryption &info,
                            const std::vector<std::string> &dictionary,
                            const BruteOptions &options,
                            std::uint64_t &attempts)
{
    BruteResult result;

    for (const std::string &word : dictionary) {
        if (tryCandidate(info, word, result.password, attempts)) {
            result.found = true;
            return result;
        }
        if (attempts >= options.maxAttempts) {
            result.limitReached = true;
            return result;
        }

        if (!options.permutations || word.size() < 2 || word.size() > 8) {
            continue;
        }

        std::string candidate = word;
        std::sort(candidate.begin(), candidate.end());
        std::size_t permutations = 0;
        do {
            if (++permutations > 10000) {
                break; // предохранитель: 10 000 перестановок на слово
            }
            if (candidate == word) {
                continue; // само слово уже проверено
            }
            if (tryCandidate(info, candidate, result.password, attempts)) {
                result.found = true;
                return result;
            }
            if (attempts >= options.maxAttempts) {
                result.limitReached = true;
                return result;
            }
        } while (std::next_permutation(candidate.begin(), candidate.end()));
    }

    return result;
}

// Единый прогон всех методов: словарь -> маска -> обычный перебор.
// Любой этап можно отключить через BruteOptions, поэтому этим же вызовом
// пользуются отдельные режимы командной строки.
BruteResult crack(const DocEncryption &info,
                  const std::vector<std::string> &dictionary,
                  const BruteOptions &options)
{
    BruteResult result;
    std::uint64_t attempts = 0;

    // --- 1. Словарь -------------------------------------------------------
    if (!dictionary.empty()) {
        BruteResult byDictionary = dictionaryFirst(info, dictionary, options, attempts);
        if (byDictionary.found) {
            byDictionary.attempts = attempts;
            return byDictionary;
        }
        if (byDictionary.limitReached) {
            byDictionary.attempts = attempts;
            return byDictionary;
        }
    }

    // --- 2. Маска «Фамилия + 4 цифры» -------------------------------------
    if (options.mask && !options.surnames.empty()) {
        BruteResult byMask = maskedPasswords(info, options, attempts);
        if (byMask.found) {
            byMask.attempts = attempts;
            return byMask;
        }
        if (byMask.limitReached) {
            byMask.attempts = attempts;
            return byMask;
        }
    }

    // --- 3. Перебор по алфавиту -------------------------------------------
    if (options.bruteForce) {
        BruteResult byBrute = bruteForce(info, options, attempts);
        byBrute.attempts = attempts;
        return byBrute;
    }

    result.attempts = attempts;
    return result;
}

// ---------------------------------------------------------------- самопроверка

// Проверка этапа маски: форматирование фамилии и формат пароля.
bool maskSelfTest(std::ostream &out) {
    bool ok = true;
    const auto check = [&ok, &out](const char *name, bool got, bool expected) {
        ok = ok && got == expected;
        out << (got == expected ? "[ OK ]   " : "[ FAIL ] ") << name << '\n';
    };

    check("фамилия приводится к виду Tugovikov",
          formatMaskBase("tugovikov") == "Tugovikov", true);
    check("фамилия TUGOVIKOV приводится к Tugovikov",
          formatMaskBase("TUGOVIKOV") == "Tugovikov", true);
    check("кириллическая фамилия не ломается", formatMaskBase("иванов") == "иванов", true);

    // Формат пароля: <Фамилия><0000..9999>
    char digits[5] = {};
    std::snprintf(digits, sizeof(digits), "%04d", 2022);
    check("пароль по маске: Tugovikov2022",
          formatMaskBase("tugovikov") + digits == "Tugovikov2022", true);

    return ok;
}

bool runSelfTest(std::ostream &out) {
    bool ok = true;

    // Вектор из документации msoffcrypto (метод RC4, Word 97): пароль "password1".
    {
        DocEncryption info;
        info.cipher = Cipher::Rc4;
        const std::uint8_t salt[16] = {0xe8, 0x77, 0x2c, 0x1d, 0x91, 0xc5, 0x6a, 0x37,
                                       0x96, 0x47, 0x61, 0xb2, 0x80, 0x18, 0x32, 0x17};
        const std::uint8_t verifier[16] = {0xc9, 0xe9, 0x97, 0xd4, 0x54, 0x97, 0x3d, 0x31,
                                           0x0b, 0xb1, 0xba, 0x70, 0x14, 0x26, 0x83, 0x7e};
        const std::uint8_t verifierHash[16] = {0xb1, 0xde, 0x17, 0x8f, 0x07, 0xe9, 0x89, 0xc4,
                                               0x4d, 0xae, 0x5e, 0x4c, 0xf9, 0x6a, 0xc4, 0x07};
        info.salt.assign(salt, salt + 16);
        info.encryptedVerifier.assign(verifier, verifier + 16);
        info.encryptedVerifierHash.assign(verifierHash, verifierHash + 16);

        const bool good = verifyPassword(info, "password1") && !verifyPassword(info, "password2");
        out << (good ? "[ OK ]   " : "[ FAIL ] ")
            << "RC4 (Word 97): вектор msoffcrypto, пароль \"password1\"" << '\n';
        ok &= good;
    }

    out << (ok ? "Самопроверка проверки хэша .doc пройдена.\n"
               : "Самопроверка проверки хэша .doc НЕ пройдена.\n");
    ok = maskSelfTest(out) && ok;
    return ok;
}

} // namespace bf::doc::hash
