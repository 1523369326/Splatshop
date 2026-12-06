#pragma once

#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "SceneNode.h"
#include "HostDeviceInterface.h"
#include "CURuntime.h"

struct SNTriangles : public SceneNode {
	TriangleData data;
	TriangleMaterial material;

	explicit SNTriangles(std::string name) : SceneNode(name) {}
	SNTriangles(const SNTriangles&) = delete;
	SNTriangles& operator=(const SNTriangles&) = delete;

	~SNTriangles() {
		release(data.position);
		release(data.uv);
		release(data.colors);
		release(material.texture.data);
	}

	void set(const std::vector<vec3>& positions, const std::vector<vec2>& uvs,
	         const std::vector<uint32_t>& colors = {}) {
		if (positions.size() % 3 != 0 || positions.size() > std::numeric_limits<int>::max()
		    || (!uvs.empty() && uvs.size() != positions.size())
		    || (!colors.empty() && colors.size() != positions.size())) {
			throw std::invalid_argument("Invalid triangle vertex buffers");
		}

		upload(data.position, positions, "SNTriangles.position");
		upload(data.uv, uvs, "SNTriangles.uv");
		upload(data.colors, colors, "SNTriangles.colors");
		data.count = static_cast<uint32_t>(positions.size() / 3);
		aabb = {};
		for (const auto& pos : positions) {
			aabb.min = glm::min(aabb.min, pos);
			aabb.max = glm::max(aabb.max, pos);
		}
		localBounds = aabb;
		data.min = aabb.min;
		data.max = aabb.max;
	}

	void setTexture(glm::ivec2 size, const void* pixels) {
		if (!pixels || size.x <= 0 || size.y <= 0) {
			throw std::invalid_argument("Invalid mesh texture");
		}
		release(material.texture.data);
		const auto bytes = static_cast<int64_t>(size.x) * size.y * 4;
		auto cptr = CURuntime::alloc("SNTriangles.texture", bytes);
		CURuntime::check(cuMemcpyHtoD(cptr, pixels, bytes));
		material.texture.width = size.x;
		material.texture.height = size.y;
		material.texture.data = reinterpret_cast<uint8_t*>(cptr);
		material.mode = MATERIAL_MODE_TEXTURED;
	}

	uint64_t getGpuMemoryUsage() override {
		uint64_t bytes = 0;
		auto add = [&](const void* ptr) {
			if (ptr) bytes += CURuntime::getSize(reinterpret_cast<CUdeviceptr>(ptr));
		};
		add(data.position);
		add(data.uv);
		add(data.colors);
		add(data.indices);
		add(material.texture.data);
		return bytes;
	}

	Box3 getBoundingBox() override {
		return worldBounds(localBounds);
	}

private:
	Box3 localBounds;

	template<typename T>
	static void release(T*& ptr) {
		if (ptr) CURuntime::free(reinterpret_cast<CUdeviceptr>(ptr));
		ptr = nullptr;
	}

	template<typename T>
	static void upload(T*& ptr, const std::vector<T>& values, const char* label) {
		release(ptr);
		if (values.empty()) return;
		const auto bytes = sizeof(T) * values.size();
		auto cptr = CURuntime::alloc(label, bytes);
		CURuntime::check(cuMemcpyHtoD(cptr, values.data(), bytes));
		ptr = reinterpret_cast<T*>(cptr);
	}
};
