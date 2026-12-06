#include "TsogClip.h"
#include "TsogArchive.h"

#include "json/json.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <string_view>

namespace tsog {
namespace {

using Json = nlohmann::json;
using detail::Archive;
using detail::Image;

void require(bool valid, const char* reason) {
    if (!valid) throw std::runtime_error(std::string("TSOG: ")+reason);
}

double number(const Json& j) {
    require(j.is_number(), "expected numeric metadata");
    const double n = j.get<double>();
    require(std::isfinite(n), "non-finite metadata number");
    return n;
}

constexpr double maxSafeInteger = 9007199254740991.0;

std::uint64_t integer(const Json& j, double min, double max) {
    const double n = number(j);
    require(n >= min && n <= max && n == std::floor(n), "integer metadata outside permitted range");
    return static_cast<std::uint64_t>(n);
}

float checkedFloat(double n) {
    require(std::abs(n) <= std::numeric_limits<float>::max(), "attribute exceeds finite float32 range");
    return static_cast<float>(n);
}

double positive(const Json& j) {
    const double value = number(j);
    require(value > 0, "expected positive playback time or frequency");
    return value;
}

std::vector<double> numericArray(const Json& j, size_t min, size_t max) {
    require(j.is_array() && j.size() >= min && j.size() <= max, "invalid attribute range or codebook");
    std::vector<double> result;
    for (auto& v : j) {
        const double n = number(v);
        checkedFloat(n);
        result.push_back(n);
    }
    return result;
}

struct Range {
    std::vector<double> lo, hi;
    double interpolate(size_t channel, unsigned q, unsigned maximum = 65535) const {
        return lo[channel]+(hi[channel]-lo[channel])*(double(q)/maximum);
    }
};

Range readRange(const Json& group, size_t count, bool nested = false) {
    auto read = [&](const char* key) {
        const auto& array = group.at(key);
        if (!nested) return numericArray(array, count, count);
        require(array.is_array() && array.size() == 1, "expected first-order translation ranges [1][3]");
        return numericArray(array.at(0), count, count);
    };
    Range result{read("mins"), read("maxs")};
    for (size_t i = 0; i < count; ++i) require(result.lo[i] <= result.hi[i], "reversed attribute range");
    return result;
}

class Decoder {
public:
    explicit Decoder(Archive& archive) : archive(archive) {}
    Clip run();
private:
    Archive& archive;
    std::set<std::string> references;
    unsigned width = 0, height = 0;
    std::size_t count = 0;
    Clip clip;
    std::vector<std::string> files(const Json& group, size_t min, size_t max);
    Image pointImage(const std::string& name);
    void spatial(const Json& meta);
    void timeline(const Json& meta);
    void harmonics(const Json& group);
    void media(const Json& meta);
};

std::vector<std::string> Decoder::files(const Json& group, size_t min, size_t max) {
    const auto& names = group.at("files");
    require(names.is_array() && names.size() >= min && names.size() <= max, "incorrect number of attribute images");
    std::vector<std::string> result;
    for (auto& value : names) {
        const auto name = value.get<std::string>();
        require(name != "meta.json" && std::find(result.begin(), result.end(), name) == result.end(),
                "invalid or duplicate image reference");
        archive.size(name); // All names in the ZIP index were validated.
        references.insert(name);
        result.push_back(name);
    }
    return result;
}

Image Decoder::pointImage(const std::string& name) {
    auto image = detail::readImage(archive, name);
    require(size_t(image.width)*image.height >= count &&
        (!width || (width == image.width && height == image.height)), "per-splat image dimension mismatch");
    width = image.width;
    height = image.height;
    return image;
}

unsigned code(const Image& low, const Image& high, size_t i, unsigned channel) {
    const size_t p = 4*i+channel;
    return low.pixels[p] + 256u*high.pixels[p];
}

float lookup(const std::vector<double>& book, unsigned index) {
    require(index < book.size(), "codebook index out of bounds");
    return checkedFloat(book[index]);
}

void Decoder::spatial(const Json& meta) {
    {
        const auto& group = meta.at("means");
        const auto names = files(group,2,2);
        const auto range = readRange(group,3);
        const auto low = pointImage(names[0]), high = pointImage(names[1]);
        clip.positions.resize(count);
        // The inverse signed log is shared by all splats with the same quantized code.
        std::vector<double> table(65536);
        for (unsigned axis = 0; axis < 3; ++axis) {
            for (unsigned q = 0; q < table.size(); ++q) {
                const double n = range.interpolate(axis,q);
                table[q] = std::copysign(std::expm1(std::abs(n)), n);
            }
            for (size_t i = 0; i < count; ++i) clip.positions[i][axis] = checkedFloat(table[code(low,high,i,axis)]);
        }
    }
    {
        const auto& group = meta.at("scales");
        const auto pixels = pointImage(files(group,1,1).front());
        auto book = numericArray(group.at("codebook"),1,256);
        for (double& value : book) value = std::exp(value);
        clip.scales.resize(count);
        for (size_t i = 0; i < count; ++i) for (int a = 0; a < 3; ++a) {
            auto s = lookup(book, pixels.pixels[4*i+a]);
            require(s > 0, "nonpositive decoded spatial scale");
            clip.scales[i][a] = s;
        }
    }
    {
        const auto pixels = pointImage(files(meta.at("quats"),1,1).front());
        clip.rotations.reserve(count);
        std::array<double,256> values;
        for (int c = 0; c < 256; ++c) values[c] = (2.0*c/255.0-1.0)/std::sqrt(2.0);
        const double covarianceThreshold = std::sqrt(double(std::numeric_limits<float>::max())/4.0);
        for (size_t i = 0; i < count; ++i) {
            const auto* rgb = &pixels.pixels[4*i];
            const int omitted = int(rgb[3])-252;
            require(omitted >= 0, "invalid smallest-three quaternion tag");
            std::array<double,4> q{};
            double square = 0;
            int c = 0;
            for (int k = 0; k < 4; ++k) if (k != omitted) {
                q[k] = values[rgb[c++]];
                square += q[k]*q[k];
            }
            q[omitted] = std::sqrt(std::max(0.0,1.0-square));
            double factor = 1.0/std::sqrt(square+q[omitted]*q[omitted]);
            clip.rotations.emplace_back(float(q[0]*factor),float(q[1]*factor),float(q[2]*factor),float(q[3]*factor));
            const auto& s = clip.scales[i];
            if (std::max({s.x,s.y,s.z}) > covarianceThreshold) {
                const auto r = glm::mat3_cast(glm::dquat(clip.rotations.back()));
                // Covariance is positive semidefinite: finite diagonal bounds the off-diagonal entries.
                for (int row = 0; row < 3; ++row) {
                    double variance = 0;
                    for (int a = 0; a < 3; ++a) { const double rs = r[a][row]*s[a]; variance += rs*rs; }
                    checkedFloat(variance);
                }
            }
        }
    }
    {
        const auto& group = meta.at("sh0");
        const auto pixels = pointImage(files(group,1,1).front());
        const auto book = numericArray(group.at("codebook"),1,256);
        clip.dc.resize(count);
        clip.opacity.resize(count);
        for (size_t i = 0; i < count; ++i) {
            for (int a = 0; a < 3; ++a) clip.dc[i][a] = lookup(book,pixels.pixels[4*i+a]);
            clip.opacity[i] = pixels.pixels[4*i+3]/255.0f;
        }
    }
}

void Decoder::harmonics(const Json& group) {
    const auto names = files(group,2,2);
    const auto book = numericArray(group.at("codebook"),1,256);
    clip.shDegree = static_cast<int>(integer(group.at("bands"),1,3));
    const unsigned k = (clip.shDegree+1)*(clip.shDegree+1)-1;
    const auto paletteCount = integer(group.at("count"),1,65536);
    {
        const auto image = detail::readImage(archive,names[0]);
        require(image.width == 64*k && image.height == (paletteCount+63)/64, "incorrect SH centroid image dimensions");
        clip.shPalette.resize(paletteCount*k);
        for (size_t i = 0; i < clip.shPalette.size(); ++i)
            for (int a = 0; a < 3; ++a) clip.shPalette[i][a] = lookup(book,image.pixels[4*i+a]);
    }
    const auto labels = pointImage(names[1]);
    clip.shLabels.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        auto label = labels.pixels[4*i]+256u*labels.pixels[4*i+1];
        require(label < paletteCount, "SH palette label out of bounds");
        clip.shLabels.push_back(static_cast<std::uint16_t>(label));
    }
}

void Decoder::timeline(const Json& meta) {
    if (meta.contains("timeline")) {
        const auto& group = meta.at("timeline");
        const auto type = integer(group.at("type"),0,1);
        const auto names = files(group,2,2);
        const auto low = pointImage(names[0]), high = pointImage(names[1]);
        if (type == 0) {
            clip.timeline = Timeline::Discrete;
            clip.frames = integer(group.at("N"),1,65536);
            const auto delta = integer(group.at("delta"),1,65536);
            require(delta == 65536/clip.frames, "invalid discrete timeline delta");
            clip.frameIds.reserve(count);
            for (size_t i = 0; i < count; ++i)
                clip.frameIds.push_back(static_cast<std::uint16_t>(std::min(clip.frames-1,code(low,high,i,0)/delta)));
        } else {
            clip.timeline = Timeline::Continuous;
            const auto range = readRange(group,2);
            require(checkedFloat(range.lo[1]) > 0, "nonpositive temporal standard deviation");
            clip.centers.resize(count);
            clip.sigmas.resize(count);
            for (size_t i = 0; i < count; ++i) {
                clip.centers[i] = checkedFloat(range.interpolate(0,code(low,high,i,0)));
                clip.sigmas[i] = checkedFloat(range.interpolate(1,code(low,high,i,1)));
            }
        }
    }
    if (meta.contains("temporal")) {
        const auto& temporal = meta.at("temporal");
        require(clip.timeline != Timeline::Static && temporal.is_object() && temporal.size() == 1 && temporal.contains("means"),
                "unsupported temporal attributes (only first-order translation is supported)");
        const auto& motion = temporal.at("means");
        const auto names = files(motion,1,2);
        const auto range = readRange(motion,3,true);
        const auto low = pointImage(names[0]);
        const bool wide = names.size() == 2;
        const auto high = wide ? pointImage(names[1]) : Image{};
        if (clip.timeline == Timeline::Continuous) clip.velocities.resize(count);
        for (size_t i = 0; i < count; ++i) for (unsigned a = 0; a < 3; ++a) {
            const unsigned q = wide ? code(low,high,i,a) : low.pixels[4*i+a];
            const float v = checkedFloat(range.interpolate(a,q,wide ? 65535 : 255));
            if (!clip.velocities.empty()) clip.velocities[i][a] = v;
        }
    }
}

std::string mimeType(const Json& audio, const std::string& name) {
    if (audio.contains("mimeType")) {
        auto mime = audio.at("mimeType").get<std::string>();
        std::string lower = mime;
        for (auto& c : lower) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
        require(lower.starts_with("audio/") && lower.size() > 6 && lower.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyz0123456789.+-",6) == std::string::npos, "invalid audio MIME");
        return mime;
    }
    auto suffix = std::filesystem::path(name).extension().string();
    for (auto& c : suffix) if (c >= 'A' && c <= 'Z') c += 'a'-'A';
    static const std::map<std::string,std::string> types = {{".mp3","mpeg"},{".m4a","mp4"},{".aac","aac"},
        {".ogg","ogg"},{".oga","ogg"},{".opus","ogg"},{".wav","wav"},{".flac","flac"},{".webm","webm"}};
    auto type = types.find(suffix);
    require(type != types.end(), "unknown audio extension requires an explicit MIME");
    return "audio/"+type->second;
}

void Decoder::media(const Json& meta) {
    const auto p = meta.value("playback",Json::object());
    require(p.is_object(), "playback must be an object");
    if (meta.contains("fps")) clip.fps = positive(meta.at("fps"));
    if (p.contains("fps")) clip.fps = positive(p.at("fps"));
    if (p.contains("duration")) clip.duration = positive(p.at("duration"));
    if (p.contains("rate")) {
        clip.rate = number(p.at("rate"));
        require(clip.rate >= 0.25 && clip.rate <= 4, "playback rate outside [0.25,4]");
    }
    if (p.contains("loop")) clip.loop = p.at("loop").get<bool>();
    if (clip.timeline == Timeline::Discrete) {
        if (clip.duration) {
            if (p.contains("fps")) require(std::abs(clip.duration*clip.fps-clip.frames) <= 1e-6*clip.frames,
                                          "discrete duration and FPS disagree");
            clip.fps = clip.frames/clip.duration;
        } else clip.duration = clip.frames/clip.fps;
    } else if (clip.timeline == Timeline::Continuous) {
        if (clip.duration) {
            const double intervals = clip.duration*clip.fps;
            require(intervals <= maxSafeInteger-1, "derived frame count exceeds resource range");
            clip.frames = std::max<std::uint64_t>(2,static_cast<std::uint64_t>(std::floor(intervals+0.5))+1);
        } else {
            clip.frames = 300;
            clip.duration = (clip.frames-1)/clip.fps;
        }
    }
    require(std::isfinite(clip.duration) && std::isfinite(clip.fps) && clip.fps > 0 &&
            (clip.timeline == Timeline::Static || clip.duration > 0), "invalid derived media timing");
    if (meta.contains("audio")) {
        const auto& a = meta.at("audio");
        const auto name = a.at("file").get<std::string>();
        require(name != "meta.json" && !references.contains(name) && archive.size(name) > 0 &&
                archive.size(name) <= (128u<<20), "invalid embedded audio reference");
        require(clip.duration > 0, "audio requires a timed presentation");
        clip.audioMime = mimeType(a,name);
        if (a.contains("volume")) {
            const auto volume = number(a.at("volume"));
            require(volume >= 0 && volume <= 1, "invalid audio volume");
            clip.volume = static_cast<float>(volume);
        }
    }
}

Clip Decoder::run() {
    const auto bytes = archive.read("meta.json",4u<<20);
    // Stop excessive recursion before constructing the metadata document.
    const auto meta = Json::parse(bytes.begin(), bytes.end(), [](int depth, Json::parse_event_t, Json&) {
        require(depth <= 128, "metadata nesting exceeds resource limit");
        return true;
    });
    require(meta.is_object(), "metadata must be an object");
    auto version = integer(meta.at("version"),1,4);
    require(version == 1 || version == 4, "unsupported TSOG version");
    if (version == 1 || meta.contains("profile")) {
        const auto& profile = meta.at("profile");
        require(profile.at("id") == "org.opsiclear.tsog-playback" && integer(profile.at("version"),1,1) == 1,
                "unsupported TSOG playback profile");
    }
    count = static_cast<size_t>(integer(meta.at("count"),1,maxSafeInteger));
    require(count <= 10000000, "point count exceeds the 10M splat decoder resource limit");
    spatial(meta);
    if (meta.contains("shN")) harmonics(meta.at("shN"));
    timeline(meta);
    media(meta);
    return std::move(clip);
}

}

Clip decode(const std::filesystem::path& path) {
    Archive archive(path);
    return Decoder(archive).run();
}

}
