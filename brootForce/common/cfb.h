//
// Чтение контейнера Compound File Binary (OLE2): именно в нём лежат .doc, .xls, .ppt.
// Нужен, чтобы достать потоки WordDocument и 1Table из зашифрованного документа.
//
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#ifndef BROOTFORCE_CFB_H
#define BROOTFORCE_CFB_H

namespace bf::cfb {

using Bytes = std::vector<std::uint8_t>;

class CompoundFile {
public:
    // Загружает файл целиком и разбирает оглавление.
    bool open(const std::string &path, std::string &error);
    // Разбор уже прочитанного содержимого (удобно для самопроверки).
    bool load(const Bytes &data, std::string &error);

    bool hasStream(const std::string &name) const;
    bool readStream(const std::string &name, Bytes &out, std::string &error) const;

    const std::vector<std::string> &streamNames() const { return streamNames_; }

private:
    struct Entry {
        std::string name;
        std::uint8_t type = 0; // 1 — storage, 2 — stream, 5 — root
        std::uint32_t start = 0;
        std::uint64_t size = 0;
    };

    Bytes readChain(std::uint32_t start, const std::vector<std::uint32_t> &fat) const;
    Bytes readMiniChain(std::uint32_t start, std::uint64_t size) const;
    std::uint32_t sectorOffset(std::uint32_t sector) const;

    Bytes data_;
    std::uint32_t sectorSize_ = 512;
    std::uint32_t miniSectorSize_ = 64;
    std::uint32_t miniStreamCutoff_ = 4096;
    std::vector<std::uint32_t> fat_;
    std::vector<std::uint32_t> miniFat_;
    Bytes miniStream_;
    std::vector<Entry> entries_;
    std::vector<std::string> streamNames_;
};

} // namespace bf::cfb

#endif // BROOTFORCE_CFB_H
