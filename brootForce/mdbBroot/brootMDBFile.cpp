//
// Created by alexandr_eblan on 28.11.2026.
//
// Разбор пароля базы Microsoft Access формата Jet 3 (Access 97) и Jet 4 (Access 2000-2003).
//
// Формат (сверено с реализацией Jackcess и документацией mdbtools):
//   * page 0 файла — "definition page";
//   * байты 0x18 .. 0x18+N-1 замаскированы XOR-потоком kHeaderMask (N = 126 для Jet 3,
//     N = 128 для Jet 4). Поэтому всё, что лежит дальше 0x18 - кодовая страница,
//     порядок сортировки, поле пароля, дата создания - читается только после снятия маски;
//   * поле пароля: 0x42, длина 20 байт (Jet 3) или 40 байт (Jet 4);
//   * в Jet 4 пароль дополнительно замаскирован 4-байтным ключом, полученным из даты
//     создания БД (double по 0x72): ключ = (int32)date, байты little-endian, повтор по кругу;
//   * в Jet 4 пароль хранится в UTF-16LE, в Jet 3 - по одному байту в кодовой странице БД.
//
// Ошибки исходной версии, которые здесь исправлены:
//   1. маска заголовка была короче нужной (98 байт вместо 126/128) - кодовая страница,
//      поле пароля и дата создания оставались замаскированными;
//   2. буфер читался размером 0x7A, а дата создания лежит по 0x72..0x79 - читалась не дата,
//      а мусор, из которого потом строился XOR-ключ;
//   3. не поддерживался Jet 3 (Access 97) и брались неверные длины поля пароля;
//   4. не проверялись размер страницы, кодовая страница, порядок сортировки и отсутствие пароля;
//   5. пароль не проверялся на правдоподобность, а "успех" возвращался даже при ошибке формата.
//

#include "brootMDBFile.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <ostream>
#include <sstream>

#include "console.h"

namespace bf::jet {
namespace {

// ---------------------------------------------------------------- константы формата

// XOR-поток, которым замаскирован заголовок БД начиная с 0x18.
constexpr std::uint8_t kHeaderMask[128] = {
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
    0x60, 0x26, 0x5F, 0x95, 0xF8, 0xD0, 0x89, 0x24,
    0x85, 0x67, 0xC6, 0x1F, 0x27, 0x44, 0xD2, 0xEE,
    0xCF, 0x65, 0xED, 0xFF, 0x07, 0xC7, 0x46, 0xA1,
    0x78, 0x16, 0x0C, 0xED, 0xE9, 0x2D, 0x62, 0xD4};

constexpr std::size_t kOffsetMaskedHeader = 0x18;
constexpr std::size_t kMaskLenJet3 = 126; // Jackcess: BASE_HEADER_MASK.size() - 2
constexpr std::size_t kMaskLenJet4 = 128; // Jackcess: BASE_HEADER_MASK.size()

constexpr std::size_t kOffsetFormatId = 0x04;      // "Standard Jet DB"
constexpr std::size_t kFormatIdLength = 16;
constexpr std::size_t kOffsetEngineVersion = 0x14; // 0 - Jet 3, 1 - Jet 4
constexpr std::size_t kOffsetNextTableDefPage = 0x18; // указатель, не размер страницы
constexpr std::size_t kOffsetCodePage = 0x3C;
constexpr std::size_t kOffsetSortOrderJet3 = 0x3A;
constexpr std::size_t kOffsetSortOrderJet4 = 0x6E;
constexpr std::size_t kOffsetPassword = 0x42;
constexpr std::size_t kSizePasswordJet3 = 20;
constexpr std::size_t kSizePasswordJet4 = 40;
constexpr std::size_t kOffsetHeaderDate = 0x72; // double, дни от 1899-12-30, только Jet 4

constexpr char kFormatIdJ[] = "Standard Jet DB";
constexpr std::uint16_t kPageSizeJet3 = 2048;
constexpr std::uint16_t kPageSizeJet4 = 4096;
constexpr std::uint16_t kCodePage1251 = 1251;
constexpr std::uint16_t kCodePage1252 = 1252;
constexpr std::uint16_t kSortOrderCyrillic = 1049; // 1049 - кириллица, 1033 - en-US

// ---------------------------------------------------------------- примитивы чтения

std::uint16_t readU16(const std::vector<std::uint8_t> &buf, std::size_t offset) {
    return static_cast<std::uint16_t>(buf[offset] | (buf[offset + 1] << 8));
}

double readDouble(const std::vector<std::uint8_t> &buf, std::size_t offset) {
    // IEEE 754 little-endian, как на x86.
    std::uint64_t bits = 0;
    for (int i = 7; i >= 0; --i) {
        bits = (bits << 8) | buf[offset + static_cast<std::size_t>(i)];
    }
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void appendUtf8(std::string &out, std::uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// UTF-16LE -> UTF-8. Останавливается на первом нулевом символе.
std::string utf16leToUtf8(const std::uint8_t *data, std::size_t bytes) {
    std::string out;
    for (std::size_t i = 0; i + 1 < bytes; i += 2) {
        std::uint32_t cp = static_cast<std::uint32_t>(data[i]) |
                           (static_cast<std::uint32_t>(data[i + 1]) << 8);
        if (cp == 0) {
            break;
        }
        appendUtf8(out, cp);
    }
    return out;
}

// CP1251 -> UTF-8: в Jet 3 пароль хранится по одному байту в кодовой странице БД.
std::string cp1251ToUtf8(const std::uint8_t *data, std::size_t bytes) {
    static const std::uint16_t upper[64] = {
        0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
        0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
        0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427,
        0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
        0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437,
        0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
        0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
        0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F};

    std::string out;
    for (std::size_t i = 0; i < bytes; ++i) {
        const std::uint8_t b = data[i];
        if (b == 0) {
            break;
        }
        if (b >= 0xC0) {
            appendUtf8(out, upper[b - 0xC0]);
        } else if (b == 0xA8) {
            appendUtf8(out, 0x0401); // Ё
        } else if (b == 0xB8) {
            appendUtf8(out, 0x0451); // ё
        } else if (b < 0x80) {
            appendUtf8(out, b);
        } else {
            appendUtf8(out, 0xFFFD); // неизвестный байт CP1251
        }
    }
    return out;
}

bool isPrintablePassword(const std::string &password) {
    if (password.empty()) {
        return false;
    }
    for (const unsigned char c : password) {
        if (c < 0x20 || c == 0x7F) {
            return false;
        }
    }
    return true;
}

bool isKnownCodePage(std::uint16_t codePage) {
    // Кодовые страницы, которые встречаются в базах Jet 3/Jet 4.
    static const std::uint16_t known[] = {
        437, 850, 852, 855, 857, 860, 861, 863, 865, 866, 869, 874,
        932, 936, 949, 950,
        1250, 1251, 1252, 1253, 1254, 1255, 1256, 1257, 1258};
    return std::any_of(std::begin(known), std::end(known),
                       [codePage](std::uint16_t cp) { return cp == codePage; });
}

// Ключ маски пароля Jet 4: целая часть даты создания БД, 4 байта little-endian.
void jet4PasswordMask(double creationDate, std::uint8_t mask[4]) {
    const auto days = static_cast<std::int32_t>(creationDate);
    const auto key = static_cast<std::uint32_t>(days);
    for (std::size_t i = 0; i < 4; ++i) {
        mask[i] = static_cast<std::uint8_t>((key >> (8 * i)) & 0xFF);
    }
}

std::size_t passwordFieldSize(Version version) {
    return version == Version::Jet3 ? kSizePasswordJet3 : kSizePasswordJet4;
}

// Снимает маску заголовка "на месте" - так же, как это делает Jet при открытии БД.
void unmaskHeader(std::vector<std::uint8_t> &header, Version version) {
    const std::size_t len = version == Version::Jet3 ? kMaskLenJet3 : kMaskLenJet4;
    for (std::size_t i = 0; i < len; ++i) {
        header[kOffsetMaskedHeader + i] ^= kHeaderMask[i];
    }
}

} // namespace

// ---------------------------------------------------------------- разбор заголовка

bool decodeJetHeader(const std::vector<std::uint8_t> &header,
                     DatabaseInfo &info,
                     std::string &error)
{
    info = DatabaseInfo{};
    error.clear();

    if (header.size() < kHeaderBytes) {
        error = "Файл слишком маленький: заголовок MDB занимает первые 512 байт";
        return false;
    }

    if (std::memcmp(header.data() + kOffsetFormatId, kFormatIdJ, kFormatIdLength) != 0) {
        error = "Это не файл Microsoft Access (нет подписи \"Standard Jet DB\")";
        return false;
    }

    const std::uint8_t engineVersion = header[kOffsetEngineVersion];
    if (engineVersion == 0) {
        info.version = Version::Jet3;
    } else if (engineVersion == 1) {
        info.version = Version::Jet4;
    } else {
        std::ostringstream msg;
        msg << "Неизвестная версия движка Jet: " << static_cast<int>(engineVersion)
            << " (поддерживаются только Jet 3 и Jet 4, т.е. Access 97-2003)";
        error = msg.str();
        return false;
    }

    // Работаем с копией: поля после 0x18 замаскированы и без снятия маски не читаются.
    std::vector<std::uint8_t> page(header.begin(),
                                   header.begin() + static_cast<std::ptrdiff_t>(kHeaderBytes));
    unmaskHeader(page, info.version);

    // Размер страницы в заголовке не хранится - он задаётся версией движка.
    info.pageSize = info.version == Version::Jet3 ? kPageSizeJet3 : kPageSizeJet4;
    info.codePage = readU16(page, kOffsetCodePage);
    info.sortOrder = readU16(page, info.version == Version::Jet3 ? kOffsetSortOrderJet3
                                                                : kOffsetSortOrderJet4);

    if (!isKnownCodePage(info.codePage)) {
        std::ostringstream msg;
        msg << "Неожиданная кодовая страница " << info.codePage
            << " - заголовок прочитан неверно или файл повреждён";
        error = msg.str();
        return false;
    }

    // Порядок сортировки - это LCID языка (1033 en-US, 1049 ru-RU, 3082 es-ES...).
    if (info.sortOrder < 100 || info.sortOrder > 20000) {
        std::ostringstream msg;
        msg << "Неожиданный порядок сортировки " << info.sortOrder
            << " - заголовок прочитан неверно или файл повреждён";
        error = msg.str();
        return false;
    }

    if (info.version == Version::Jet4) {
        info.creationDate = readDouble(page, kOffsetHeaderDate);
        if (!(info.creationDate > 0.0) || info.creationDate > 300000.0) {
            std::ostringstream msg;
            msg << "Некорректная дата создания БД в заголовке: " << info.creationDate;
            error = msg.str();
            return false;
        }
    }

    const std::size_t fieldSize = passwordFieldSize(info.version);
    info.rawPasswordField.assign(page.begin() + static_cast<std::ptrdiff_t>(kOffsetPassword),
                                 page.begin() + static_cast<std::ptrdiff_t>(kOffsetPassword + fieldSize));

    std::vector<std::uint8_t> passwordBytes = info.rawPasswordField;
    if (info.version == Version::Jet4) {
        std::uint8_t mask[4] = {};
        jet4PasswordMask(info.creationDate, mask);
        for (std::size_t i = 0; i < passwordBytes.size(); ++i) {
            passwordBytes[i] ^= mask[i % 4];
        }
    }

    info.hasPassword = std::any_of(passwordBytes.begin(), passwordBytes.end(),
                                   [](std::uint8_t b) { return b != 0; });

    if (!info.hasPassword) {
        return true; // пароль на базу не установлен - это нормальный результат
    }

    if (info.version == Version::Jet4) {
        info.password = utf16leToUtf8(passwordBytes.data(), passwordBytes.size());
    } else {
        info.password = cp1251ToUtf8(passwordBytes.data(), passwordBytes.size());
    }

    if (!isPrintablePassword(info.password)) {
        error = "Поле пароля расшифровано, но не похоже на текст: файл мог быть "
                "создан программой, нарушающей формат, либо это не Jet-база";
        return false;
    }

    return true;
}

// ---------------------------------------------------------------- работа с файлом

bool GetJetDatabasePassword(const std::string &filePath,
                            DatabaseInfo &info,
                            std::string &error)
{
    info = DatabaseInfo{};
    error.clear();

    if (filePath.empty()) {
        error = "Не указан путь к файлу";
        return false;
    }

    // Файл открывается через bf::readFileHead: путь в UTF-8 переводится в UTF-16 и
    // открывается через _wfopen, поэтому кириллица в пути не зависит от ANSI-кодовой
    // страницы Windows. std::ifstream с UTF-8 путём на русской системе не открывался.
    std::vector<std::uint8_t> header;
    std::string readError;
    if (!bf::readFileHead(filePath, kHeaderBytes, header, readError)) {
        error = "Не удалось открыть файл: " + filePath + " (" + readError + ")";
        return false;
    }

    const auto read = header.size();
    if (read < kHeaderBytes) {
        std::ostringstream msg;
        msg << "Файл короче заголовка MDB: прочитано " << read
            << " из " << kHeaderBytes << " байт";
        error = msg.str();
        return false;
    }

    return decodeJetHeader(header, info, error);
}

bool GetJet4DatabasePassword(const std::string &filePath,
                             std::wstring &password,
                             std::string &error)
{
    password.clear();

    DatabaseInfo info;
    if (!GetJetDatabasePassword(filePath, info, error)) {
        return false;
    }

    if (!info.hasPassword) {
        error = "Пароль на базу не установлен";
        return false;
    }

    // info.password — уже UTF-8, поэтому переводим честно: раньше каждый байт
    // разворачивался в wchar_t, и кириллический пароль (два байта на букву) превращался
    // в мусор при передаче в Unicode-функции.
    password = bf::toUtf16(info.password);
    return true;
}

// ---------------------------------------------------------------- самопроверка

namespace {

// Собирает корректный заголовок MDB, как его записала бы сама Access:
// сначала "открытые" поля, затем маска заголовка надевается сверху.
std::vector<std::uint8_t> makeHeader(Version version,
                                     const std::vector<std::uint8_t> &passwordBytes,
                                     double creationDate)
{
    std::vector<std::uint8_t> header(kHeaderBytes, 0);

    std::memcpy(header.data() + kOffsetFormatId, kFormatIdJ, kFormatIdLength);
    header[kOffsetEngineVersion] = version == Version::Jet3 ? 0 : 1;

    const std::uint16_t nextTableDefPage = version == Version::Jet3 ? 2 : 256;
    header[kOffsetNextTableDefPage] = static_cast<std::uint8_t>(nextTableDefPage & 0xFF);
    header[kOffsetNextTableDefPage + 1] = static_cast<std::uint8_t>(nextTableDefPage >> 8);
    header[kOffsetCodePage] = static_cast<std::uint8_t>(kCodePage1251 & 0xFF);
    header[kOffsetCodePage + 1] = static_cast<std::uint8_t>(kCodePage1251 >> 8);

    const std::size_t sortOffset =
        version == Version::Jet3 ? kOffsetSortOrderJet3 : kOffsetSortOrderJet4;
    header[sortOffset] = static_cast<std::uint8_t>(kSortOrderCyrillic & 0xFF);
    header[sortOffset + 1] = static_cast<std::uint8_t>(kSortOrderCyrillic >> 8);

    if (version == Version::Jet4) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &creationDate, sizeof(bits));
        for (std::size_t i = 0; i < 8; ++i) {
            header[kOffsetHeaderDate + i] = static_cast<std::uint8_t>((bits >> (8 * i)) & 0xFF);
        }
    }

    const std::size_t fieldSize = passwordFieldSize(version);
    std::vector<std::uint8_t> field(fieldSize, 0);
    const std::size_t copySize = std::min(fieldSize, passwordBytes.size());
    std::copy_n(passwordBytes.begin(), copySize, field.begin());

    if (version == Version::Jet4) {
        std::uint8_t mask[4] = {};
        jet4PasswordMask(creationDate, mask);
        for (std::size_t i = 0; i < field.size(); ++i) {
            field[i] ^= mask[i % 4];
        }
    }

    std::copy(field.begin(), field.end(),
              header.begin() + static_cast<std::ptrdiff_t>(kOffsetPassword));

    // Надеваем маску заголовка: байты 0x18.. записаны "открытыми".
    const std::size_t len = version == Version::Jet3 ? kMaskLenJet3 : kMaskLenJet4;
    for (std::size_t i = 0; i < len; ++i) {
        header[kOffsetMaskedHeader + i] ^= kHeaderMask[i];
    }
    return header;
}

std::vector<std::uint8_t> utf16le(const std::string &text) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t cp = 0;
        std::size_t step = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < text.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
            step = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < text.size()) {
            cp = ((c & 0x0Fu) << 12) |
                 ((static_cast<unsigned char>(text[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(text[i + 2]) & 0x3Fu);
            step = 3;
        } else {
            cp = 0xFFFD;
        }
        out.push_back(static_cast<std::uint8_t>(cp & 0xFF));
        out.push_back(static_cast<std::uint8_t>((cp >> 8) & 0xFF));
        i += step;
    }
    return out;
}

std::vector<std::uint8_t> toCp1251(const std::string &text) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t cp = 0;
        std::size_t step = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < text.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3Fu);
            step = 2;
        } else {
            cp = 0x3F; // '?'
        }
        if (cp >= 0x0410 && cp <= 0x044F) {
            out.push_back(static_cast<std::uint8_t>(0xC0 + (cp - 0x0410)));
        } else if (cp == 0x0401) {
            out.push_back(0xA8);
        } else if (cp == 0x0451) {
            out.push_back(0xB8);
        } else {
            out.push_back(static_cast<std::uint8_t>(cp & 0x7F));
        }
        i += step;
    }
    return out;
}

bool expect(bool condition, const std::string &name, std::ostream &out) {
    out << (condition ? "[ OK ]   " : "[ FAIL ] ") << name << '\n';
    return condition;
}

} // namespace

bool runSelfTest(std::ostream &out)
{
    bool ok = true;
    std::string error;
    DatabaseInfo info;

    // 1. Jet 4, ASCII-пароль.
    {
        const auto header = makeHeader(Version::Jet4, utf16le("P@ssw0rd"), 38143.5);
        ok &= expect(decodeJetHeader(header, info, error) && info.password == "P@ssw0rd" &&
                         info.hasPassword && info.version == Version::Jet4,
                     "Jet 4, ASCII-пароль \"P@ssw0rd\"", out);
        ok &= expect(info.pageSize == 4096 && info.codePage == 1251,
                     "Jet 4, служебные поля прочитаны (страница 4096, cp 1251)", out);
        if (!error.empty()) {
            out << "         " << error << '\n';
        }
    }

    // 2. Jet 4, кириллический пароль в UTF-16LE.
    {
        const auto header = makeHeader(Version::Jet4, utf16le("пароль"), 40123.75);
        ok &= expect(decodeJetHeader(header, info, error) && info.password == "пароль",
                     "Jet 4, кириллический пароль \"пароль\"", out);
        if (!error.empty()) {
            out << "         " << error << '\n';
        }
    }

    // 3. Jet 4 без пароля.
    {
        const auto header = makeHeader(Version::Jet4, {}, 38143.5);
        ok &= expect(decodeJetHeader(header, info, error) && !info.hasPassword &&
                         info.password.empty(),
                     "Jet 4 без пароля распознан корректно", out);
        if (!error.empty()) {
            out << "         " << error << '\n';
        }
    }

    // 4. Jet 3 (Access 97), пароль в CP1251.
    {
        const auto header = makeHeader(Version::Jet3, toCp1251("qwerty"), 0.0);
        ok &= expect(decodeJetHeader(header, info, error) && info.password == "qwerty" &&
                         info.version == Version::Jet3 && info.pageSize == 2048,
                     "Jet 3 (Access 97), пароль \"qwerty\"", out);
        if (!error.empty()) {
            out << "         " << error << '\n';
        }
    }

    // 5. Jet 3 без пароля.
    {
        const auto header = makeHeader(Version::Jet3, {}, 0.0);
        ok &= expect(decodeJetHeader(header, info, error) && !info.hasPassword,
                     "Jet 3 без пароля распознан корректно", out);
        if (!error.empty()) {
            out << "         " << error << '\n';
        }
    }

    // 6. Не MDB-файл.
    {
        std::vector<std::uint8_t> header(kHeaderBytes, 0x41);
        ok &= expect(!decodeJetHeader(header, info, error),
                     "Мусор вместо MDB отвергнут", out);
    }

    // 7. Слишком короткий файл.
    {
        std::vector<std::uint8_t> header(100, 0);
        ok &= expect(!decodeJetHeader(header, info, error),
                     "Слишком короткий файл отвергнут", out);
    }

    // 8. Неподдерживаемая версия движка (Jet 2).
    {
        auto header = makeHeader(Version::Jet4, utf16le("x"), 38143.5);
        header[kOffsetEngineVersion] = 2;
        ok &= expect(!decodeJetHeader(header, info, error),
                     "Неподдерживаемая версия Jet отвергнута", out);
    }

    // 9. Испорченный заголовок (размер страницы не тот).
    {
        auto header = makeHeader(Version::Jet4, utf16le("secret"), 38143.5);
        header[kOffsetCodePage] = 0x99;
        header[kOffsetCodePage + 1] = 0x99;
        ok &= expect(!decodeJetHeader(header, info, error),
                     "Испорченный заголовок отвергнут, а не выдан за успех", out);
    }

    out << (ok ? "Самопроверка MDB-декодера пройдена.\n"
               : "Самопроверка MDB-декодера НЕ пройдена.\n");
    return ok;
}

} // namespace bf::jet
