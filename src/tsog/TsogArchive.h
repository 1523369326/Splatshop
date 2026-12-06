#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace tsog::detail {

class Archive {
public:
    explicit Archive(const std::filesystem::path& path);
    std::vector<std::uint8_t> read(const std::string& name, std::uint32_t limit = 512u << 20);
    std::uint32_t size(const std::string& name) const;

private:
    struct Entry {
        std::uint64_t offset;
        std::uint32_t compressed, length, crc;
        std::uint16_t method;
    };
    std::vector<std::uint8_t> bytes(std::uint64_t offset, std::size_t size);
    std::ifstream file;
    std::uint64_t length;
    std::map<std::string, Entry> entries;
};

struct Image {
    unsigned width, height;
    std::vector<std::uint8_t> pixels;
};

Image readImage(Archive& archive, const std::string& name);

}
