#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include <glm/vec3.hpp>

namespace hybrid_scene {

enum class PlyKind { Gaussian, PointCloud };

// Scene geometry and its colors use the same vertex order. Meshes are triangle soup.
struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<std::uint32_t> colors; // R in the least significant byte.
};

struct GaussianPlyLayout {
    int vertexCount, stride, shDegree, shCount;
    int position, scale, rotation, opacity, dc, sh;
    std::uint64_t dataOffset;
};

// Import failures throw std::runtime_error before geometry is added to the scene.
PlyKind classifyPly(const std::filesystem::path& path);
GaussianPlyLayout gaussianPlyLayout(const std::filesystem::path& path);
Geometry loadPointPly(const std::filesystem::path& path);
Geometry loadObjMesh(const std::filesystem::path& path);

}
