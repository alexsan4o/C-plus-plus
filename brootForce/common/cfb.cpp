//
// Чтение контейнера Compound File Binary (OLE2).
//
// Реализован минимум, необходимый для .doc: заголовок, FAT/DIFAT, каталог,
// mini-FAT и mini-stream. Поддерживаются файлы до 2 ГБ (32-битные номера секторов).
//

#include "cfb.h"

#include <cstring>
#include <fstream>

namespace bf::cfb {
namespace {

constexpr std::uint32_t kEndOfChain = 0xFFFFFFFE;
constexpr std::uint32_t kFreeSector = 0xFFFFFFFF;
constexpr std::uint8_t kSignature[8] = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};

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

std::string utf16leToAscii(const Bytes &data, std::size_t offset, std::size_t bytes) {
    std::string out;
    for (std::size_t i = 0; i + 1 < bytes; i += 2) {
        const std::uint16_t ch = readU16(data, offset + i);
        if (ch == 0) {
            break;
        }
        out.push_back(ch < 0x80 ? static_cast<char>(ch) : '?');
    }
    return out;
}

} // namespace

std::uint32_t CompoundFile::sectorOffset(std::uint32_t sector) const {
    return (sector + 1) * sectorSize_;
}

bool CompoundFile::open(const std::string &path, std::string &error) {
    error.clear();

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "не удалось открыть файл: " + path;
        return false;
    }

    file.seekg(0, std::ios::end);
    const auto size = static_cast<std::size_t>(file.tellg());
    file.seekg(0, std::ios::beg);

    if (size < 512) {
        error = "файл слишком маленький, чтобы быть документом Office";
        return false;
    }

    Bytes data(size);
    file.read(reinterpret_cast<char *>(data.data()), static_cast<std::streamsize>(size));
    if (static_cast<std::size_t>(file.gcount()) != size) {
        error = "не удалось прочитать файл целиком: " + path;
        return false;
    }

    return load(data, error);
}

bool CompoundFile::load(const Bytes &data, std::string &error) {
    error.clear();
    data_ = data;

    if (data_.size() < 512 || std::memcmp(data_.data(), kSignature, sizeof(kSignature)) != 0) {
        error = "это не документ Office (нет OLE2-сигнатуры D0CF11E0)";
        return false;
    }

    sectorSize_ = 1u << readU16(data_, 30);
    miniSectorSize_ = 1u << readU16(data_, 32);
    if (sectorSize_ != 512 && sectorSize_ != 4096) {
        error = "неподдерживаемый размер сектора OLE2";
        return false;
    }

    const std::uint32_t numFatSectors = readU32(data_, 44);
    const std::uint32_t dirStart = readU32(data_, 48);
    miniStreamCutoff_ = readU32(data_, 56);
    const std::uint32_t miniFatStart = readU32(data_, 60);
    const std::uint32_t difatStart = readU32(data_, 68);
    std::uint32_t numDifatSectors = readU32(data_, 72);

    // Список секторов FAT: 109 номеров в заголовке + цепочка DIFAT.
    std::vector<std::uint32_t> fatSectors;
    for (int i = 0; i < 109; ++i) {
        const std::uint32_t sector = readU32(data_, 76 + 4 * i);
        if (sector == kFreeSector || sector == kEndOfChain) {
            break;
        }
        fatSectors.push_back(sector);
    }

    std::uint32_t difatSector = difatStart;
    const std::uint32_t perSector = sectorSize_ / 4;
    while (numDifatSectors > 0 && difatSector != kEndOfChain && difatSector != kFreeSector) {
        const std::size_t base = sectorOffset(difatSector);
        if (base + sectorSize_ > data_.size()) {
            break;
        }
        for (std::uint32_t i = 0; i + 1 < perSector; ++i) {
            const std::uint32_t sector = readU32(data_, base + 4 * i);
            if (sector == kFreeSector || sector == kEndOfChain) {
                continue;
            }
            fatSectors.push_back(sector);
        }
        difatSector = readU32(data_, base + 4 * (perSector - 1));
        --numDifatSectors;
    }

    fat_.clear();
    for (std::uint32_t i = 0; i < numFatSectors && i < fatSectors.size(); ++i) {
        const std::size_t base = sectorOffset(fatSectors[i]);
        for (std::uint32_t k = 0; k < perSector; ++k) {
            fat_.push_back(readU32(data_, base + 4 * k));
        }
    }

    if (fat_.empty()) {
        error = "повреждённый документ: пустая таблица размещения файлов";
        return false;
    }

    const Bytes dirData = readChain(dirStart, fat_);
    if (dirData.empty()) {
        error = "повреждённый документ: не удалось прочитать каталог";
        return false;
    }

    entries_.clear();
    streamNames_.clear();
    for (std::size_t offset = 0; offset + 128 <= dirData.size(); offset += 128) {
        Entry entry;
        const std::size_t nameBytes = readU16(dirData, offset + 64);
        entry.name = utf16leToAscii(dirData, offset, nameBytes > 2 ? nameBytes - 2 : 0);
        entry.type = dirData[offset + 66];
        entry.start = readU32(dirData, offset + 116);
        entry.size = static_cast<std::uint64_t>(readU32(dirData, offset + 120)) |
                     (static_cast<std::uint64_t>(readU32(dirData, offset + 124)) << 32);

        if (entry.type == 0) {
            continue; // свободная запись
        }
        if (entry.type == 2 && !entry.name.empty()) {
            streamNames_.push_back(entry.name);
        }
        entries_.push_back(entry);
    }

    // Mini-FAT и mini-stream нужны для потоков короче 4096 байт.
    miniFat_.clear();
    const Bytes miniFatData = readChain(miniFatStart, fat_);
    for (std::size_t i = 0; i + 4 <= miniFatData.size(); i += 4) {
        miniFat_.push_back(readU32(miniFatData, i));
    }

    miniStream_.clear();
    for (const Entry &entry : entries_) {
        if (entry.type == 5) { // корневая запись — в ней лежит mini-stream
            miniStream_ = readChain(entry.start, fat_);
            break;
        }
    }

    return true;
}

bool CompoundFile::hasStream(const std::string &name) const {
    for (const Entry &entry : entries_) {
        if (entry.type == 2 && entry.name == name) {
            return true;
        }
    }
    return false;
}

Bytes CompoundFile::readChain(std::uint32_t start, const std::vector<std::uint32_t> &fat) const {
    Bytes out;
    std::uint32_t sector = start;
    std::size_t guard = 0;

    while (sector != kEndOfChain && sector != kFreeSector && sector < fat.size()) {
        const std::size_t base = sectorOffset(sector);
        if (base >= data_.size()) {
            break;
        }
        const std::size_t take = std::min<std::size_t>(sectorSize_, data_.size() - base);
        out.insert(out.end(), data_.begin() + static_cast<std::ptrdiff_t>(base),
                   data_.begin() + static_cast<std::ptrdiff_t>(base + take));
        sector = fat[sector];

        if (++guard > fat.size() + 1) {
            break; // защита от зацикливания в повреждённом файле
        }
    }

    return out;
}

Bytes CompoundFile::readMiniChain(std::uint32_t start, std::uint64_t size) const {
    Bytes out;
    std::uint32_t sector = start;
    std::size_t guard = 0;

    while (sector != kEndOfChain && sector != kFreeSector && sector < miniFat_.size()) {
        const std::size_t base = static_cast<std::size_t>(sector) * miniSectorSize_;
        if (base >= miniStream_.size()) {
            break;
        }
        const std::size_t take = std::min<std::size_t>(miniSectorSize_, miniStream_.size() - base);
        out.insert(out.end(), miniStream_.begin() + static_cast<std::ptrdiff_t>(base),
                   miniStream_.begin() + static_cast<std::ptrdiff_t>(base + take));
        sector = miniFat_[sector];

        if (++guard > miniFat_.size() + 1) {
            break;
        }
    }

    if (size > 0 && out.size() > size) {
        out.resize(static_cast<std::size_t>(size));
    }
    return out;
}

bool CompoundFile::readStream(const std::string &name, Bytes &out, std::string &error) const {
    out.clear();
    error.clear();

    for (const Entry &entry : entries_) {
        if (entry.type != 2 || entry.name != name) {
            continue;
        }

        if (entry.size < miniStreamCutoff_) {
            out = readMiniChain(entry.start, entry.size);
        } else {
            out = readChain(entry.start, fat_);
            if (out.size() > entry.size) {
                out.resize(static_cast<std::size_t>(entry.size));
            }
        }

        if (out.empty()) {
            error = "поток " + name + " пуст или повреждён";
            return false;
        }
        return true;
    }

    error = "в документе нет потока " + name;
    return false;
}

} // namespace bf::cfb
