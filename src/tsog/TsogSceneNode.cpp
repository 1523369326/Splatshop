#include "SplatEditor.h"
#include "tsog/TsogSceneNode.h"

#include <limits>
#include <stdexcept>

namespace {
void checkGpu(CUresult result) {
	if (result == CUDA_SUCCESS) return;
	const char* message = nullptr;
	cuGetErrorString(result, &message);
	throw std::runtime_error(std::string("TSOG GPU upload failed: ") + (message ? message : "CUDA error"));
}

struct DeviceArray {
	CUdeviceptr ptr = 0;
	std::size_t bytes = 0;

	DeviceArray() = default;
	DeviceArray(const DeviceArray&) = delete;
	DeviceArray& operator=(const DeviceArray&) = delete;
	~DeviceArray() { if (ptr) cuMemFree(ptr); }

	void allocate(std::size_t size) {
		if (!size) return;
		checkGpu(cuMemAlloc(&ptr, size));
		bytes = size;
	}
	template<class T> void upload(const std::vector<T>& data) {
		if (data.empty()) return;
		allocate(data.size() * sizeof(T));
		checkGpu(cuMemcpyHtoD(ptr, data.data(), bytes));
	}
};

CudaModularProgram& evaluator() {
	static CudaModularProgram program(std::vector<std::string>{"./src/tsog/evaluate.cu"});
	if (!program.kernels.contains("evaluateTsog")) throw std::runtime_error("TSOG evaluation kernel is unavailable");
	return program;
}
} // namespace

struct TsogSceneNode::Storage {
	explicit Storage(const std::string& name) : view(name) {}
	SNSplats view;
	DeviceArray basePosition, velocity, baseOpacity, centers, sigmas, frames;
	DeviceArray dc, palette, labels, evaluatedOpacity;
	double lastSample = -1.0;
	bool firstUpdate = true;
};

TsogSceneNode::TsogSceneNode(std::string name, const tsog::Clip& source)
    : SceneNode(name), playback(source.duration, source.frames, source.rate, source.loop, source.timeline == tsog::Timeline::Discrete),
      timeline(source.timeline), fps(source.fps), audioMime(source.audioMime), storage(std::make_unique<Storage>(name)) {
	static_assert(sizeof(glm::vec3) == 3 * sizeof(float));
	static_assert(FLAGS_DELETED == 8u);
	const auto count = source.positions.size();
	if (!count || count > std::numeric_limits<int>::max()) throw std::runtime_error("Invalid TSOG Gaussian count");
	auto& gpu = *storage;
	auto& data = gpu.view.dmng.data;
	gpu.view.locked = true;
	data.locked = true;
	data.shDegree = source.shDegree;
	// TSOG retains one SH table on the device, separate from legacy per-point coefficients.
	data.numSHCoefficients = 0;
	gpu.view.dmng.commit(count);
	data.count = data.numUploaded = static_cast<uint32_t>(count);

	checkGpu(cuMemcpyHtoD(reinterpret_cast<CUdeviceptr>(data.position), source.positions.data(), count * sizeof(glm::vec3)));
	checkGpu(cuMemcpyHtoD(reinterpret_cast<CUdeviceptr>(data.scale), source.scales.data(), count * sizeof(glm::vec3)));
	std::vector<glm::vec4> rotations;
	std::vector<Color> colors;
	rotations.reserve(count);
	colors.reserve(count);
	const bool moving = timeline == tsog::Timeline::Continuous && !source.velocities.empty();
	for (std::size_t i = 0; i < count; ++i) {
		const auto& q = source.rotations[i];
		rotations.emplace_back(q.w, q.x, q.y, q.z);
		const glm::vec3 rgb = 0.5f + 0.28209479177387814f * source.dc[i];
		colors.push_back(Color::fromNormalized(glm::vec4(rgb, source.opacity[i])));

		glm::vec3 begin = source.positions[i], end = begin;
		if (moving) {
			// Frame the visible motion envelope. Full-clip extrapolation includes
			// points long before and after their opacity has faded to zero.
			const float center = source.centers[i], span = 3.0f * source.sigmas[i];
			begin += source.velocities[i] * (std::clamp(center - span, 0.0f, 1.0f) - center);
			end += source.velocities[i] * (std::clamp(center + span, 0.0f, 1.0f) - center);
		}
		aabb.min = glm::min(aabb.min, glm::min(begin, end));
		aabb.max = glm::max(aabb.max, glm::max(begin, end));
	}
	data.min = aabb.min; data.max = aabb.max;
	checkGpu(cuMemcpyHtoD(reinterpret_cast<CUdeviceptr>(data.quaternion), rotations.data(), count * sizeof(glm::vec4)));
	checkGpu(cuMemcpyHtoD(reinterpret_cast<CUdeviceptr>(data.color), colors.data(), count * sizeof(Color)));
	checkGpu(cuMemsetD32(reinterpret_cast<CUdeviceptr>(data.color_resolved), 0, count));

	gpu.dc.upload(source.dc);
	gpu.palette.upload(source.shPalette);
	gpu.labels.upload(source.shLabels);
	gpu.baseOpacity.upload(source.opacity);
	data.tsogDC = reinterpret_cast<const glm::vec3*>(gpu.dc.ptr);
	data.tsogShPalette = reinterpret_cast<const glm::vec3*>(gpu.palette.ptr);
	data.tsogShLabels = reinterpret_cast<const uint16_t*>(gpu.labels.ptr);
	if (moving) {
		gpu.basePosition.upload(source.positions);
		gpu.velocity.upload(source.velocities);
	}
	if (timeline == tsog::Timeline::Continuous) {
		gpu.centers.upload(source.centers);
		gpu.sigmas.upload(source.sigmas);
	}
	if (timeline == tsog::Timeline::Discrete) gpu.frames.upload(source.frameIds);
	if (timeline == tsog::Timeline::Static) {
		data.tsogOpacity = reinterpret_cast<const float*>(gpu.baseOpacity.ptr);
		std::vector<uint32_t> flags(count);
		for (std::size_t i = 0; i < count; ++i) flags[i] = source.opacity[i] > 0 ? 0u : FLAGS_DELETED;
		checkGpu(cuMemcpyHtoD(reinterpret_cast<CUdeviceptr>(data.flags), flags.data(), count * sizeof(uint32_t)));
	} else {
		gpu.evaluatedOpacity.allocate(count * sizeof(float));
		data.tsogOpacity = reinterpret_cast<const float*>(gpu.evaluatedOpacity.ptr);
		sample();
	}
}

TsogSceneNode::~TsogSceneNode() = default;

SNSplats& TsogSceneNode::renderView() {
	auto& view = storage->view;
	view.visible = visible;
	view.hidden = hidden;
	view.transform_global = transform_global;
	return view;
}

std::uint64_t TsogSceneNode::getGpuMemoryUsage() {
	auto& gpu = *storage;
	return gpu.view.getGpuMemoryUsage() + gpu.basePosition.bytes + gpu.velocity.bytes + gpu.baseOpacity.bytes
	    + gpu.centers.bytes + gpu.sigmas.bytes + gpu.frames.bytes + gpu.dc.bytes + gpu.palette.bytes
	    + gpu.labels.bytes + gpu.evaluatedOpacity.bytes;
}

void TsogSceneNode::update(double elapsed) {
	// Exclude time spent importing the clip itself from its first displayed frame.
	if (!storage->firstUpdate) playback.advance(elapsed);
	storage->firstUpdate = false;
	if (visible) sample();
}

void TsogSceneNode::sample() {
	if (timeline == tsog::Timeline::Static) return;
	auto& gpu = *storage;
	auto& data = gpu.view.dmng.data;
	float t = static_cast<float>(playback.normalized());
	uint32_t frame = timeline == tsog::Timeline::Discrete ? static_cast<uint32_t>(playback.frame()) : 0;
	double sampleKey = timeline == tsog::Timeline::Discrete ? double(frame) : double(t);
	if (sampleKey == gpu.lastSample) return;
	CUdeviceptr base = gpu.basePosition.ptr ? gpu.basePosition.ptr : reinterpret_cast<CUdeviceptr>(data.position);
	evaluator().launch("evaluateTsog", {&data.count, &t, &frame, &base, &gpu.velocity.ptr, &gpu.baseOpacity.ptr,
	                  &gpu.centers.ptr, &gpu.sigmas.ptr, &gpu.frames.ptr, &data.position, &gpu.evaluatedOpacity.ptr,
	                  &data.flags}, data.count);
	gpu.lastSample = sampleKey;
	++gpu.view.contentRevision;
}
