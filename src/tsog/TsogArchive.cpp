#include "TsogArchive.h"

#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <webp/decode.h>
#include <zlib.h>

namespace tsog::detail {
namespace {

using Bytes = std::span<const std::uint8_t>;

void require(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(std::string("TSOG: ") + message);
}

std::uint16_t u16(Bytes b, size_t p) {
    return b[p] | (std::uint16_t(b[p+1]) << 8);
}

std::uint32_t u32(Bytes b, size_t p) {
    return u16(b,p) | (std::uint32_t(u16(b,p+2)) << 16);
}

void checkExtra(Bytes b) {
    size_t p = 0;
    while (p < b.size()) {
        require(b.size() - p >= 4 && u16(b,p) != 1, "truncated or ZIP64 extra field");
        const auto size = u16(b,p+2);
        p += 4;
        require(size <= b.size() - p, "truncated ZIP extra field");
        p += size;
    }
}

void checkName(std::string_view name, bool utf8) {
    require(!name.empty(), "empty ZIP name");
    for (size_t p = 0; p < name.size();) {
        unsigned c = static_cast<unsigned char>(name[p++]);
        if (c < 0x80) {
            require(c >= 32 && c != '\\' && c != ':' && c != '?' && c != '#', "invalid ZIP name");
            continue;
        }
        require(utf8 && c >= 0xc2 && c <= 0xf4, "invalid ZIP name encoding");
        const unsigned remaining = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        require(name.size() - p >= remaining, "invalid UTF-8 in ZIP name");
        unsigned code = c & (0x7f >> (remaining + 1));
        for (unsigned j = 0; j < remaining; ++j) {
            const unsigned next = static_cast<unsigned char>(name[p++]);
            require((next & 0xc0) == 0x80, "invalid UTF-8 in ZIP name");
            code = (code << 6) | (next & 63);
        }
        require((remaining < 2 || code >= 0x800) && (remaining < 3 || code >= 0x10000) &&
                code <= 0x10ffff && !(code >= 0xd800 && code <= 0xdfff), "invalid Unicode in ZIP name");
    }
    while (true) {
        const auto slash = name.find('/');
        const auto segment = name.substr(0, slash);
        require(!segment.empty() && segment != "." && segment != "..", "invalid ZIP path segment");
        if (slash == std::string_view::npos) break;
        name.remove_prefix(slash+1);
    }
}

}

std::vector<std::uint8_t> Archive::bytes(std::uint64_t offset, size_t size) {
    require(offset <= length && size <= length-offset, "truncated ZIP record");
    std::vector<std::uint8_t> data(size);
    file.seekg(static_cast<std::streamoff>(offset));
    if (size && !file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size)))
        throw std::runtime_error("TSOG: failed reading ZIP record");
    return data;
}

Archive::Archive(const std::filesystem::path& path) : file(path, std::ios::binary | std::ios::ate) {
    const auto end = file.tellg();
    require(end >= 22, "missing ZIP end record");
    length = static_cast<std::uint64_t>(end);
    require(length <= 0xffffffffull, "ZIP64 archive size unsupported");
    const size_t tailSize = static_cast<size_t>(std::min<std::uint64_t>(length, 65557));
    const auto tail = bytes(length-tailSize, tailSize);
    size_t p = tail.size()-22;
    while (u32(tail,p) != 0x06054b50 || p+22+u16(tail,p+20) != tail.size()) {
        require(p != 0, "missing ZIP end record");
        --p;
    }
    const auto count = u16(tail,p+10);
    const auto directorySize = u32(tail,p+12), directoryOffset = u32(tail,p+16);
    require(u16(tail,p+4) == 0 && u16(tail,p+6) == 0 && u16(tail,p+8) == count,
            "multi-disk ZIP is unsupported");
    require(count && count <= 1024 && directorySize <= (4u<<20) &&
            std::uint64_t(directoryOffset)+directorySize == length-tailSize+p, "invalid ZIP directory");
    const auto directory = bytes(directoryOffset, directorySize);
    const Bytes d(directory);
    std::vector<std::pair<std::uint64_t,std::uint64_t>> intervals;
    p = 0;
    for (unsigned i = 0; i < count; ++i) {
        require(d.size()-p >= 46 && u32(d,p) == 0x02014b50, "truncated ZIP directory entry");
        const auto flags = u16(d,p+8), method = u16(d,p+10);
        const auto crc = u32(d,p+16), compressed = u32(d,p+20), size = u32(d,p+24);
        const auto nameSize = u16(d,p+28), extraSize = u16(d,p+30), commentSize = u16(d,p+32);
        const std::uint64_t localOffset = u32(d,p+42);
        require(u16(d,p+34) == 0 && !(flags & ~0x080eu) && (method == 0 || method == 8),
                "unsupported ZIP method, flags or encryption");
        require(size <= (512u<<20) && (method != 0 || size == compressed), "invalid ZIP entry size");
        require(46u+nameSize+extraSize+commentSize <= d.size()-p, "truncated ZIP name or extras");
        std::string name(reinterpret_cast<const char*>(d.data()+p+46), nameSize);
        checkName(name, (flags & 0x800) != 0);
        checkExtra(d.subspan(p+46+nameSize, extraSize));
        p += 46u+nameSize+extraSize+commentSize;
        const auto local = bytes(localOffset, 30);
        require(u32(local,0) == 0x04034b50 && u16(local,6) == flags && u16(local,8) == method &&
                u16(local,26) == nameSize, "conflicting ZIP local header");
        const auto variable = bytes(localOffset+30, nameSize+u16(local,28));
        require(std::equal(name.begin(), name.end(), reinterpret_cast<const char*>(variable.data())),
                "conflicting ZIP local filename");
        checkExtra(Bytes(variable).subspan(nameSize));
        const std::uint64_t dataOffset = localOffset+30+variable.size();
        std::uint64_t recordEnd = dataOffset+compressed;
        if (flags & 8) {
            require(!u32(local,14) && !u32(local,18) && !u32(local,22), "invalid ZIP descriptor header");
            require(recordEnd <= directoryOffset && directoryOffset-recordEnd >= 12, "missing ZIP descriptor");
            const auto descriptor = bytes(recordEnd, std::min<std::uint64_t>(16,directoryOffset-recordEnd));
            auto matches = [&](size_t at) {
                return descriptor.size() >= at+12 && u32(descriptor,at) == crc &&
                       u32(descriptor,at+4) == compressed && u32(descriptor,at+8) == size;
            };
            if (u32(descriptor,0) == 0x08074b50 && matches(4)) recordEnd += 16;
            else { require(matches(0), "conflicting ZIP data descriptor"); recordEnd += 12; }
        } else {
            require(u32(local,14) == crc && u32(local,18) == compressed && u32(local,22) == size,
                    "conflicting ZIP CRC or sizes");
        }
        require(recordEnd <= directoryOffset, "ZIP entry overlaps directory");
        intervals.emplace_back(localOffset, recordEnd);
        require(entries.emplace(std::move(name), Entry{dataOffset, compressed, size, crc, method}).second,
                "duplicate ZIP name");
    }
    require(p == d.size(), "ZIP directory count mismatch");
    std::sort(intervals.begin(), intervals.end());
    for (size_t i = 1; i < intervals.size(); ++i)
        require(intervals[i-1].second <= intervals[i].first, "overlapping ZIP entries");
}

std::uint32_t Archive::size(const std::string& name) const {
    const auto entry = entries.find(name);
    if (entry == entries.end()) throw std::runtime_error("TSOG: missing ZIP entry " + name);
    return entry->second.length;
}

std::vector<std::uint8_t> Archive::read(const std::string& name, std::uint32_t limit) {
    require(size(name) <= limit, "ZIP entry exceeds resource limit");
    const auto& entry = entries.at(name);
    std::vector<std::uint8_t> decoded;
    if (entry.method == 0) {
        decoded = bytes(entry.offset, entry.length);
    } else {
        // Stream the compressed input; the declared uncompressed size bounds the output.
        file.seekg(static_cast<std::streamoff>(entry.offset));
        // One spare byte lets inflate finish a trailer split exactly across
        // input blocks and detects streams that expand beyond the directory.
        decoded.resize(std::size_t(entry.length)+1);
        z_stream z{};
        require(inflateInit2(&z, -MAX_WBITS) == Z_OK, "could not initialize DEFLATE");
        struct EndInflate { z_stream& z; ~EndInflate() { inflateEnd(&z); } } guard{z};
        z.next_out = decoded.data();
        z.avail_out = static_cast<uInt>(decoded.size());
        std::array<std::uint8_t, 65536> block;
        std::uint32_t remaining = entry.compressed;
        int status = Z_OK;
        while (status == Z_OK && remaining) {
            const auto chunk = std::min<std::uint32_t>(remaining, static_cast<unsigned>(block.size()));
            require(static_cast<bool>(file.read(reinterpret_cast<char*>(block.data()), chunk)), "truncated DEFLATE input");
            remaining -= chunk;
            z.next_in = block.data();
            z.avail_in = chunk;
            status = inflate(&z, Z_NO_FLUSH);
            require(!z.avail_in, "excess DEFLATE input or output");
        }
        require(status == Z_STREAM_END && !remaining && z.total_out == entry.length, "invalid DEFLATE size or stream");
        decoded.resize(entry.length);
    }
    require(crc32(0, decoded.data(), static_cast<uInt>(decoded.size())) == entry.crc, "ZIP CRC mismatch");
    return decoded;
}

Image readImage(Archive& archive, const std::string& name) {
    const auto raw = archive.read(name);
    const Bytes b(raw);
    auto tag = [&](size_t p) { return std::string_view(reinterpret_cast<const char*>(b.data()+p), 4); };
    require(b.size() >= 25 && tag(0) == "RIFF" && tag(8) == "WEBP" &&
            u32(b,4) == b.size()-8, "invalid WebP container");
    unsigned width = 0, height = 0, extendedWidth = 0, extendedHeight = 0;
    for (size_t p = 12; p < b.size();) {
        require(b.size()-p >= 8, "truncated WebP chunk header");
        auto kind = tag(p);
        auto size = u32(b,p+4);
        p += 8;
        require(std::uint64_t(size)+(size&1u) <= b.size()-p, "truncated WebP chunk");
        require(kind != "ANIM" && kind != "ANMF" && kind != "ALPH" && kind != "VP8 ",
                "attribute images must be still lossless WebP");
        if (kind == "VP8L") {
            require(!width && size >= 5 && b[p] == 0x2f, "invalid lossless WebP header");
            const auto bits = u32(b,p+1);
            require((bits>>29) == 0, "unknown lossless WebP version");
            width = (bits & 16383)+1;
            height = ((bits>>14) & 16383)+1;
        } else if (kind == "VP8X") {
            require(!extendedWidth && size == 10 && !(b[p]&2), "invalid extended WebP header");
            auto dimension = [&](size_t at) { return 1u + u16(b,at) + (std::uint32_t(b[at+2])<<16); };
            extendedWidth = dimension(p+4);
            extendedHeight = dimension(p+7);
        }
        p += std::size_t(size)+(size&1u);
    }
    require(width && (!extendedWidth || (width == extendedWidth && height == extendedHeight)), "conflicting WebP dimensions");
    const size_t area = size_t(width)*height;
    require(area <= 64000000, "decoded image exceeds the 64M pixel resource limit");
    Image image{width, height, std::vector<std::uint8_t>(area*4)};
    require(WebPDecodeRGBAInto(raw.data(), raw.size(), image.pixels.data(), image.pixels.size(), width*4) != nullptr,
            "WebP decoding failed");
    return image;
}

}
