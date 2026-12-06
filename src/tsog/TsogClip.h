#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
#include <glm/vec3.hpp>
#include <glm/gtc/quaternion.hpp>

namespace tsog {

enum class Timeline { Static, Discrete, Continuous };

struct Clip {
    std::vector<glm::vec3> positions, scales, dc;
    std::vector<glm::quat> rotations;
    std::vector<float> opacity;
    std::vector<float> centers, sigmas;
    std::vector<glm::vec3> velocities;
    std::vector<std::uint16_t> frameIds;
    // For each palette label, K=((shDegree+1)^2-1) consecutive RGB coefficients.
    std::vector<glm::vec3> shPalette;
    std::vector<std::uint16_t> shLabels;
    int shDegree = 0;
    Timeline timeline = Timeline::Static;
    std::uint64_t frames = 1;
    double fps = 30, duration = 0, rate = 1;
    bool loop = true;
    std::string audioMime;
    float volume = 1;
};

Clip decode(const std::filesystem::path& path);

}
