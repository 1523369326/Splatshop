#include "tsog/Playback.h"
#include "tsog/TsogClip.h"
#include <cmath>
#include "render/tsog_projection.cuh"
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
void require(bool ok, const char* label) {
    if (!ok) throw std::runtime_error(label);
}
void near(double value, double expected, const char* label, double tolerance = 1e-6) {
    if (!(std::abs(value - expected) <= tolerance)) {
        std::cerr << label << " expected " << expected << ", got " << value << '\n';
        throw std::runtime_error(label);
    }
}
void vectorNear(glm::vec3 value, glm::vec3 expected, const char* label) {
    for (int i = 0; i < 3; ++i) near(value[i], expected[i], label);
}

void testFixtures(const std::filesystem::path& path) {
    auto plain = tsog::decode(path / "static.tsog");
    require(plain.timeline == tsog::Timeline::Static && plain.positions.size() == 2 &&
            plain.frames == 1 && plain.duration == 0, "untimed static");
    vectorNear(plain.positions[0], {-1.71828183f, 0, 6.3890561f}, "signed-log endpoints");
    near(plain.positions[1].x, 4.57781134e-5, "two-byte position");
    vectorNear(plain.scales[0], {.25f, 2, .25f}, "exponential scale");
    near(plain.rotations[0].z, .999988437, "quaternion omitted z");
    near(plain.rotations[0].w, .002772968, "wxyz rotation");
    near(plain.rotations[1].w, 0, "quaternion omitted w");
    near(plain.rotations[1].x, .707104087, "normalized quaternion");
    vectorNear(plain.dc[1], {3,.75f,-3}, "transparent WebP RGB");
    near(plain.opacity[0], 128.0 / 255, "linear opacity");
    near(plain.opacity[1], 0, "zero opacity");

    auto discrete = tsog::decode(path / "discrete.tsog");
    require(discrete.timeline == tsog::Timeline::Discrete && discrete.frames == 3 &&
            discrete.frameIds == std::vector<std::uint16_t>{0, 2}, "v4 discrete clamped frame IDs");
    near(discrete.duration, .125, "N / legacy FPS");
    require(discrete.velocities.empty(), "no discrete motion");

    auto continuous = tsog::decode(path / "continuous.tsog");
    require(continuous.timeline == tsog::Timeline::Continuous && continuous.frames == 21 &&
            !continuous.loop, "continuous declared timeline");
    near(continuous.duration, 2, "duration");
    near(continuous.fps, 10, "fps");
    near(continuous.rate, 2, "rate");
    near(continuous.centers[0], -.25, "negative temporal center");
    near(continuous.centers[1], 1.5, "post-clip temporal center");
    near(continuous.sigmas[0], .25, "linear sigma");
    vectorNear(continuous.velocities[0], {2,-1,3}, "16-bit velocity");
}

void testProjectedAxes() {
    float major, minor;
    auto axis = tsogProjectedAxes(.30001f, 0, .30001f, major, minor);
    near(major, .30001, "isotropic major variance");
    near(minor, .30001, "isotropic minor variance");
    near(glm::dot(axis,axis), 1, "isotropic axis is finite and normalized");

    axis = tsogProjectedAxes(4, 0, .3f, major, minor);
    near(std::abs(axis.x), 1, "horizontal diagonal covariance");
    near(major, 4, "anisotropic major variance");
    near(minor, .3, "anisotropic minor variance");
    axis = tsogProjectedAxes(.3f, 0, 4, major, minor);
    near(std::abs(axis.y), 1, "vertical diagonal covariance");

    axis = tsogProjectedAxes(1, -.9f, 1, major, minor);
    near(major, 1.9, "rotated major variance");
    near(minor, .1, "rotated minor variance");
    near(axis.x * axis.y, -.5, "rotated covariance orientation");
}

void testClock() {
    tsog::Playback clock(2, 21, 2, false);
    clock.advance(.123);
    near(clock.seconds(), .246, "wall time times rate");
    near(clock.normalized(), .123, "continuous time between frames");
    require(clock.frame() == 2, "continuous display frame");
    clock.advance(2);
    require(clock.seconds() == 2 && !clock.playing() && clock.frame() == 20, "pause at endpoint");
    clock.setPlaying(true);
    require(clock.seconds() == 0 && clock.playing(), "restart at endpoint");
    clock.setLoop(true);
    clock.seek(1.9);
    clock.advance(.2);
    near(clock.seconds(), .3, "wrap in media seconds");
    clock.setPlaying(false);
    clock.advance(.5);
    near(clock.seconds(), .3, "pause");

    tsog::Playback discrete(6, 3, 1, false, true);
    discrete.seek(1.99);
    require(discrete.frame() == 0, "discrete interval 0");
    discrete.seek(2);
    require(discrete.frame() == 1, "discrete boundary");
    discrete.seek(6);
    require(discrete.frame() == 2, "discrete final interval");
    tsog::Playback still(0, 1, 1, true);
    still.setPlaying(true);
    still.advance(10);
    require(!still.playing() && still.normalized() == 0, "untimed static has no advancing clock");
}

// Expected values from the published Python codec, not from the C++ reader.
// Pass the official slop-example.tsog as a second argument for the full-size check.
void testOfficialExample(const std::filesystem::path& path) {
    auto clip = tsog::decode(path);
    require(clip.positions.size() == 2000000 && clip.frames == 121 && clip.fps == 24 &&
            clip.duration == 5 && clip.shDegree == 3 && clip.shPalette.size() == 65536 * 15 &&
            !clip.audioMime.empty(), "official sample metadata");
    vectorNear(clip.positions[0], {-.03447121f,-.6190671f,-.12667166f}, "official first position");
    vectorNear(clip.dc[12345], {-1.3058618f,-1.3400203f,-1.2670196f}, "official DC");
    near(clip.rotations[1000000].x, -.15805916, "official quaternion");
    near(clip.centers.back(), 1.0068301, "official temporal center");
    near(clip.sigmas.back(), .011475102, "official sigma");
    vectorNear(clip.velocities.back(), {.28980064f,-.2966672f,.27807683f}, "official motion");
    require(clip.shLabels.front() == 9438 && clip.shLabels.back() == 58228, "official palette rows");
}
}

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3) throw std::runtime_error("expected fixture directory and optional slop-example.tsog");
    testFixtures(argv[1]);
    testProjectedAxes();
    testClock();
    if (argc == 3) testOfficialExample(argv[2]);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
