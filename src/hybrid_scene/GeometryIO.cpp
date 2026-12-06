#include "GeometryIO.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace hybrid_scene {
namespace {

using std::runtime_error;

std::ifstream openInput(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw runtime_error("Could not open the geometry file.");
    input.imbue(std::locale::classic());
    return input;
}

enum class Scalar { I8, U8, I16, U16, I32, U32, F32, F64 };

struct ScalarInfo {
    std::string_view name, alias;
    int bytes;
};

constexpr ScalarInfo scalarTypes[] = {
    {"char", "int8", 1}, {"uchar", "uint8", 1}, {"short", "int16", 2}, {"ushort", "uint16", 2},
    {"int", "int32", 4}, {"uint", "uint32", 4}, {"float", "float32", 4}, {"double", "float64", 8},
};

Scalar scalarType(std::string_view name) {
    for (int i = 0; i < std::size(scalarTypes); ++i) {
        if (name == scalarTypes[i].name || name == scalarTypes[i].alias) return static_cast<Scalar>(i);
    }
    throw runtime_error("Unsupported PLY vertex property type: " + std::string(name));
}

struct Property {
    std::string name;
    Scalar type;
    int offset;
};

struct PlyHeader {
    bool binary = false;
    int count = 0;
    int stride = 0;
    std::uint64_t dataOffset = 0;
    std::vector<Property> properties;

    int indexOf(std::string_view name) const {
        auto it = std::find_if(properties.begin(), properties.end(),
                               [name](const auto& p) { return p.name == name; });
        return it == properties.end() ? -1 : static_cast<int>(it - properties.begin());
    }

    bool hasGaussianFields() const {
        return indexOf("scale_0") >= 0 || indexOf("rot_0") >= 0 || indexOf("f_dc_0") >= 0;
    }
};

PlyHeader readHeader(std::ifstream& input) {
    PlyHeader header;
    std::string line;
    if (!std::getline(input, line) || (line != "ply" && line != "ply\r"))
        throw runtime_error("Missing PLY signature.");
    bool hasFormat = false, hasVertex = false;
    std::string element;
    while (std::getline(input, line)) {
        std::istringstream fields(line);
        std::string keyword;
        fields >> keyword;
        if (keyword == "format") {
            std::string encoding, version;
            if (hasFormat || !(fields >> encoding >> version) || version != "1.0"
                || (encoding != "ascii" && encoding != "binary_little_endian"))
                throw runtime_error("Expected an ASCII or binary little-endian PLY 1.0 file.");
            hasFormat = true;
            header.binary = encoding == "binary_little_endian";
        } else if (keyword == "element") {
            std::int64_t count;
            if (!(fields >> element >> count) || count < 0) throw runtime_error("Invalid PLY element count.");
            if (element == "vertex") {
                if (hasVertex || count == 0 || count > std::numeric_limits<int>::max())
                    throw runtime_error("Invalid or empty PLY vertex element.");
                hasVertex = true;
                header.count = static_cast<int>(count);
            } else if (count > 0 && !hasVertex) {
                throw runtime_error("The first nonempty PLY element must contain vertices.");
            } else if (element == "face" && count > 0) {
                throw runtime_error("This PLY contains mesh faces. Use OBJ or GLB for mesh import.");
            }
        } else if (keyword == "property" && element == "vertex") {
            std::string type, name;
            if (!(fields >> type >> name) || type == "list" || header.indexOf(name) >= 0)
                throw runtime_error("Invalid, duplicate or list-valued PLY vertex property.");
            const auto scalar = scalarType(type);
            header.properties.push_back({name, scalar, header.stride});
            header.stride += scalarTypes[static_cast<int>(scalar)].bytes;
        } else if (keyword == "end_header") {
            if (!hasFormat || !hasVertex || header.indexOf("x") < 0 || header.indexOf("y") < 0 || header.indexOf("z") < 0)
                throw runtime_error("PLY vertices must provide x, y and z.");
            const auto offset = input.tellg();
            if (offset < 0) throw runtime_error("Missing PLY vertex payload.");
            header.dataOffset = static_cast<std::uint64_t>(offset);
            input.seekg(0, std::ios::end);
            const auto remaining = input.tellg() - offset;
            // An ASCII scalar needs at least one character; a binary row has a fixed byte stride.
            const auto minSize = std::uint64_t(header.count) * (header.binary ? header.stride : header.properties.size());
            if (remaining < 0 || std::uint64_t(remaining) < minSize) throw runtime_error("Truncated PLY vertex payload.");
            input.seekg(offset);
            return header;
        }
    }
    throw runtime_error("Missing PLY end_header.");
}

GaussianPlyLayout gaussianLayout(const PlyHeader& header) {
    if (!header.binary) throw runtime_error("Gaussian splats require binary little-endian PLY.");
    auto groupOffset = [&](std::string_view name, int firstOffset = -1) {
        const int index = header.indexOf(name);
        if (index < 0 || header.properties[index].type != Scalar::F32)
            throw runtime_error("Missing float Gaussian PLY property: " + std::string(name));
        const int offset = header.properties[index].offset;
        if (firstOffset >= 0 && offset != firstOffset)
            throw runtime_error("Gaussian PLY component groups must be consecutive and ordered.");
        return offset;
    };
    auto numberedGroup = [&](const std::string& prefix, int count) {
        const int offset = groupOffset(prefix + "0");
        for (int i = 1; i < count; ++i) groupOffset(prefix + std::to_string(i), offset + i * 4);
        return offset;
    };
    GaussianPlyLayout result{};
    result.vertexCount = header.count;
    result.stride = header.stride;
    result.dataOffset = header.dataOffset;
    result.position = groupOffset("x");
    groupOffset("y", result.position + 4);
    groupOffset("z", result.position + 8);
    result.scale = numberedGroup("scale_", 3);
    result.rotation = numberedGroup("rot_", 4);
    result.opacity = groupOffset("opacity");
    result.dc = numberedGroup("f_dc_", 3);
    result.shCount = static_cast<int>(std::count_if(header.properties.begin(), header.properties.end(),
        [](const auto& p) { return p.name.starts_with("f_rest_"); }));
    constexpr std::array counts = {0, 9, 24, 45};
    auto degree = std::find(counts.begin(), counts.end(), result.shCount);
    if (degree == counts.end()) throw runtime_error("Unsupported Gaussian PLY spherical harmonic degree.");
    result.shDegree = static_cast<int>(degree - counts.begin());
    if (result.shCount) result.sh = numberedGroup("f_rest_", result.shCount);
    return result;
}

template<typename T>
double decode(const char* bytes) {
    std::array<char, sizeof(T)> storage;
    std::memcpy(storage.data(), bytes, sizeof(T));
    if constexpr (std::endian::native == std::endian::big) std::reverse(storage.begin(), storage.end());
    return std::bit_cast<T>(storage);
}

double binaryValue(const char* row, const Property& property) {
    const char* ptr = row + property.offset;
    switch (property.type) {
        case Scalar::I8: return decode<std::int8_t>(ptr);
        case Scalar::U8: return decode<std::uint8_t>(ptr);
        case Scalar::I16: return decode<std::int16_t>(ptr);
        case Scalar::U16: return decode<std::uint16_t>(ptr);
        case Scalar::I32: return decode<std::int32_t>(ptr);
        case Scalar::U32: return decode<std::uint32_t>(ptr);
        case Scalar::F32: return decode<float>(ptr);
        case Scalar::F64: return decode<double>(ptr);
    }
    throw runtime_error("Invalid PLY scalar type.");
}

float coordinate(double value) {
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
        throw runtime_error("Vertex coordinate is outside the supported range.");
    return static_cast<float>(value);
}

std::uint32_t colorByte(double value) {
    if (!std::isfinite(value)) throw runtime_error("Invalid vertex color.");
    return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0, 255.0)));
}

std::uint32_t plyColor(double value, Scalar type) {
    if (type == Scalar::F32 || type == Scalar::F64) return colorByte(value * 255.0);
    if (type == Scalar::U16) return colorByte(value / 257.0);
    return colorByte(value);
}

constexpr std::uint32_t defaultColor = 0xffd0d0d0u;

} // namespace

PlyKind classifyPly(const std::filesystem::path& path) {
    auto input = openInput(path);
    const auto header = readHeader(input);
    if (!header.hasGaussianFields()) return PlyKind::PointCloud;
    gaussianLayout(header);
    return PlyKind::Gaussian;
}

GaussianPlyLayout gaussianPlyLayout(const std::filesystem::path& path) {
    auto input = openInput(path);
    return gaussianLayout(readHeader(input));
}

Geometry loadPointPly(const std::filesystem::path& path) {
    auto input = openInput(path);
    const auto header = readHeader(input);
    if (header.hasGaussianFields()) throw runtime_error("Expected a point cloud, found Gaussian properties.");
    const std::array position = {header.indexOf("x"), header.indexOf("y"), header.indexOf("z")};
    auto colorProperty = [&](const std::string& name) {
        for (const auto& key : {name, name.substr(0, 1), "diffuse_" + name}) {
            const int index = header.indexOf(key);
            if (index >= 0) return index;
        }
        return -1;
    };
    const std::array color = {colorProperty("red"), colorProperty("green"), colorProperty("blue")};
    const int colorCount = static_cast<int>(std::count_if(color.begin(), color.end(), [](int i) { return i >= 0; }));
    if (colorCount != 0 && colorCount != 3) throw runtime_error("Point colors require red, green and blue channels.");

    Geometry cloud;
    cloud.positions.reserve(header.count);
    cloud.colors.reserve(header.count);
    auto appendPoint = [&](auto valueAt) {
        glm::vec3 xyz(coordinate(valueAt(position[0])), coordinate(valueAt(position[1])), coordinate(valueAt(position[2])));
        std::uint32_t rgba = defaultColor;
        if (colorCount) {
            rgba = 0xff000000u;
            for (int k = 0; k < 3; ++k)
                rgba |= plyColor(valueAt(color[k]), header.properties[color[k]].type) << (8 * k);
        }
        cloud.positions.push_back(xyz);
        cloud.colors.push_back(rgba);
    };
    if (header.binary) {
        const int rowsPerBlock = std::max(1, 65536 / header.stride);
        std::vector<char> block(std::size_t(rowsPerBlock) * header.stride);
        for (int base = 0; base < header.count;) {
            const int rows = std::min(header.count - base, rowsPerBlock);
            if (!input.read(block.data(), std::streamsize(rows) * header.stride)) throw runtime_error("Truncated binary PLY.");
            for (int i = 0; i < rows; ++i) {
                const auto* row = block.data() + std::size_t(i) * header.stride;
                appendPoint([&](int p) { return binaryValue(row, header.properties[p]); });
            }
            base += rows;
        }
    } else {
        std::vector<double> values(header.properties.size());
        for (int i = 0; i < header.count; ++i) {
            for (double& value : values)
                if (!(input >> value)) throw runtime_error("Invalid ASCII PLY vertex data.");
            appendPoint([&](int p) { return values[p]; });
        }
    }
    return cloud;
}

namespace {

int objIndex(std::string_view reference, int vertexCount) {
    std::string_view token = reference.substr(0, reference.find('/'));
    if (token.starts_with('+')) token.remove_prefix(1);
    std::int64_t index = 0;
    auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), index);
    if (error != std::errc{} || end != token.data() + token.size() || !index
        || index > vertexCount || index < -std::int64_t(vertexCount))
        throw runtime_error("OBJ face references an invalid position index.");
    return static_cast<int>(index > 0 ? index - 1 : vertexCount + index);
}

struct Point2D { double x, y; };

double turn(Point2D a, Point2D b, Point2D c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

void appendFace(const Geometry& vertices, std::vector<int>& face, Geometry& mesh) {
    auto triangle = [&](int a, int b, int c) {
        if (mesh.positions.size() > std::numeric_limits<int>::max() - 3)
            throw runtime_error("OBJ has too many triangle vertices.");
        for (int i : {a, b, c}) {
            mesh.positions.push_back(vertices.positions[i]);
            mesh.colors.push_back(vertices.colors[i]);
        }
    };
    if (face.size() > 1 && face.front() == face.back()) face.pop_back();
    if (face.size() < 3) throw runtime_error("OBJ face requires at least three vertices.");
    if (face.size() == 3) {
        triangle(face[0], face[1], face[2]);
        return;
    }

    // Project on the dominant plane and clip ears so concave faces preserve their outline.
    glm::dvec3 normal(0.0);
    for (size_t i = 0; i < face.size(); ++i) {
        const glm::dvec3 a(vertices.positions[face[i]]);
        const glm::dvec3 b(vertices.positions[face[(i + 1) % face.size()]]);
        normal.x += (a.y - b.y) * (a.z + b.z);
        normal.y += (a.z - b.z) * (a.x + b.x);
        normal.z += (a.x - b.x) * (a.y + b.y);
    }
    int axis = std::abs(normal.x) > std::abs(normal.y) ? 0 : 1;
    if (std::abs(normal.z) > std::abs(normal[axis])) axis = 2;
    if (normal[axis] == 0) throw runtime_error("OBJ polygon has zero area.");
    const double winding = normal[axis] > 0 ? 1.0 : -1.0;
    auto projected = [&](int index) {
        const auto& p = vertices.positions[index];
        return Point2D{p[(axis + 1) % 3], p[(axis + 2) % 3]};
    };
    while (face.size() > 3) {
        bool clipped = false;
        for (size_t i = 0; i < face.size(); ++i) {
            const int prev = face[(i + face.size() - 1) % face.size()];
            const int curr = face[i];
            const int next = face[(i + 1) % face.size()];
            const auto a = projected(prev), b = projected(curr), c = projected(next);
            if (winding * turn(a, b, c) <= 0) continue;
            const bool containsVertex = std::any_of(face.begin(), face.end(), [&](int v) {
                if (v == prev || v == curr || v == next) return false;
                const auto p = projected(v);
                return winding * turn(a, b, p) >= 0 && winding * turn(b, c, p) >= 0 && winding * turn(c, a, p) >= 0;
            });
            if (containsVertex) continue;
            triangle(prev, curr, next);
            face.erase(face.begin() + i);
            clipped = true;
            break;
        }
        if (!clipped) throw runtime_error("Could not triangulate the OBJ polygon.");
    }
    triangle(face[0], face[1], face[2]);
}

}

Geometry loadObjMesh(const std::filesystem::path& path) {
    auto input = openInput(path);
    Geometry vertices, mesh;
    std::string line;
    std::vector<int> face;
    int lineNumber = 0;
    try {
        while (std::getline(input, line)) {
            ++lineNumber;
            if (auto pos = line.find('#'); pos != std::string::npos) line.resize(pos);
            std::istringstream fields(line);
            fields.imbue(std::locale::classic());
            std::string kind;
            fields >> kind;
            if (kind == "v") {
                double x, y, z;
                if (!(fields >> x >> y >> z)) throw runtime_error("Invalid OBJ vertex coordinates.");
                if (vertices.positions.size() == std::numeric_limits<int>::max()) throw runtime_error("Too many OBJ vertices.");
                vertices.positions.emplace_back(coordinate(x), coordinate(y), coordinate(z));
                std::array<double, 4> extra{};
                int count = 0;
                double value;
                while (fields >> value) {
                    if (count == extra.size()) throw runtime_error("Invalid OBJ vertex attributes.");
                    extra[count++] = value;
                }
                if (!fields.eof() || count == 2) throw runtime_error("Invalid OBJ vertex attributes.");
                std::uint32_t rgba = defaultColor;
                if (count >= 3) {
                    const double scale = std::max({extra[0], extra[1], extra[2]}) <= 1.0 ? 255.0 : 1.0;
                    rgba = 0xff000000u | colorByte(extra[0] * scale) | (colorByte(extra[1] * scale) << 8)
                           | (colorByte(extra[2] * scale) << 16);
                }
                vertices.colors.push_back(rgba);
            } else if (kind == "f") {
                face.clear();
                std::string ref;
                while (fields >> ref) face.push_back(objIndex(ref, static_cast<int>(vertices.positions.size())));
                appendFace(vertices, face, mesh);
            }
        }
    } catch (const runtime_error& error) {
        throw runtime_error("Line " + std::to_string(lineNumber) + ": " + error.what());
    }
    if (input.bad()) throw runtime_error("Failed reading OBJ geometry.");
    if (mesh.positions.empty()) throw runtime_error("OBJ contains no faces.");
    return mesh;
}

} // namespace hybrid_scene
