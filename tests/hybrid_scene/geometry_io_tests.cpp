#include "hybrid_scene/GeometryIO.h"

#include <array>
#include <bit>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
using namespace hybrid_scene;

namespace {

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<typename F>
void expectFailure(F action, const char* message) {
    try { action(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error(message);
}

void writeFile(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

template<typename T>
void appendLE(std::string& data, T value) {
    const auto bytes = std::bit_cast<std::array<char, sizeof(T)>>(value);
    if constexpr (std::endian::native == std::endian::little) data.append(bytes.begin(), bytes.end());
    else data.append(bytes.rbegin(), bytes.rend());
}

void testPointPly(const fs::path& file) {
    writeFile(file, "ply\r\nformat ascii 1.0\r\nelement vertex 2\r\nproperty float y\r\n"
              "property double z\r\nproperty float x\r\nproperty uchar blue\r\nproperty uchar red\r\n"
              "property uchar green\r\nproperty float nx\r\nend_header\r\n2 3 1 33 11 22 0\n5 6 4 2 1 3 0\n");
    check(classifyPly(file) == PlyKind::PointCloud, "ASCII cloud was misclassified");
    auto cloud = loadPointPly(file);
    check(cloud.positions.size() == 2 && cloud.colors.size() == 2 && cloud.positions[1] == glm::vec3(4, 5, 6),
          "incorrect PLY coordinate order");
    check(cloud.colors[0] == 0xff21160bu, "incorrect RGB packing");

    auto data = std::string("ply\nformat binary_little_endian 1.0\nelement vertex 1\nproperty uchar label\n"
        "property double x\nproperty short y\nproperty float z\nproperty ushort red\nproperty ushort green\n"
        "property ushort blue\nelement face 0\nproperty list uchar int vertex_indices\nend_header\n");
    appendLE(data, std::uint8_t(3)); appendLE(data, 1.25); appendLE(data, std::int16_t(-4)); appendLE(data, 2.5f);
    appendLE(data, std::uint16_t(65535)); appendLE(data, std::uint16_t(32768)); appendLE(data, std::uint16_t(0));
    writeFile(file, data);
    cloud = loadPointPly(file);
    check(cloud.positions[0] == glm::vec3(1.25f, -4, 2.5f) && cloud.colors[0] == 0xff0080ffu,
          "mixed-width binary vertex or colors decoded incorrectly");
    data.pop_back();
    writeFile(file, data);
    expectFailure([&] { loadPointPly(file); }, "truncated binary cloud accepted");

    const std::string simple = "ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\nproperty float z\n";
    writeFile(file, simple + "end_header\n0 0 0\n");
    check(loadPointPly(file).colors[0] == 0xffd0d0d0u, "uncolored points missing their default color");
    writeFile(file, simple + "element face 1\nproperty list uchar int vertex_indices\nend_header\n0 0 0\n3 0 0 0\n");
    expectFailure([&] { classifyPly(file); }, "mesh PLY treated as point cloud");
}

void testGaussianPly(const fs::path& file) {
    std::string header = "ply\r\nformat binary_little_endian 1.0\r\nelement vertex 1\r\n";
    for (const auto* field : {"x", "y", "z", "scale_0", "scale_1", "scale_2", "rot_0", "rot_1",
                              "rot_2", "rot_3", "opacity", "f_dc_0", "f_dc_1", "f_dc_2"})
        header += "property float " + std::string(field) + "\r\n";
    for (int i = 0; i < 9; ++i) header += "property float32 f_rest_" + std::to_string(i) + "\r\n";
    header += "end_header\r\n";
    auto data = header + std::string(23 * 4, '\0');
    writeFile(file, data);
    check(classifyPly(file) == PlyKind::Gaussian, "Gaussian misclassified");
    const auto layout = gaussianPlyLayout(file);
    check(layout.dataOffset == header.size() && layout.stride == 92 && layout.shDegree == 1 && layout.shCount == 9
          && layout.position == 0 && layout.scale == 12 && layout.rotation == 24 && layout.opacity == 40
          && layout.dc == 44 && layout.sh == 56, "Gaussian offsets incorrect");
    data.replace(data.find("f_dc_1"), 6, "other1");
    writeFile(file, data);
    expectFailure([&] { classifyPly(file); }, "partial Gaussian decoded as a point cloud");
}

void testObj(const fs::path& file) {
    writeFile(file, "v 0 0 0 1 0 0\nv 2 0 0 0 1 0\nv 2 2 0 0 0 1\nv 1 1 0\nv 0 2 0\n"
              "f -5//1 -4/1/3 -3/6/3 -2 -1 # concave polygon\n");
    const auto mesh = loadObjMesh(file);
    check(mesh.positions.size() == 9 && mesh.colors.size() == 9, "incorrect OBJ triangulation size");
    double area = 0;
    for (size_t i = 0; i < mesh.positions.size(); i += 3) {
        const auto a = mesh.positions[i], b = mesh.positions[i + 1], c = mesh.positions[i + 2];
        const double triangleArea = ((b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x)) / 2;
        check(triangleArea > 0, "concave face produced an inverted or empty triangle");
        area += triangleArea;
    }
    check(area == 3, "triangles extend outside concave face");
    for (size_t i = 0; i < mesh.positions.size(); ++i)
        if (mesh.positions[i] == glm::vec3(0)) check(mesh.colors[i] == 0xff0000ffu, "OBJ vertex color lost");
    writeFile(file, "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 0 -1\n");
    expectFailure([&] { loadObjMesh(file); }, "zero OBJ index accepted");
    writeFile(file, "v 0 0 0\n");
    expectFailure([&] { loadObjMesh(file); }, "empty mesh accepted");
}

}

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto file = fs::temp_directory_path() / ("splatshop-geometry-test-" + std::to_string(stamp));
    try {
        testPointPly(file);
        testGaussianPly(file);
        testObj(file);
        fs::remove(file);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        std::error_code ec;
        fs::remove(file, ec);
        return 1;
    }
}
