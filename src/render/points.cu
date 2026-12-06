
#define CUB_DISABLE_BF16_SUPPORT

#define GLM_FORCE_CUDA
#define CUDA_VERSION 12000

namespace std{
	using size_t = ::size_t;
};


#include <curand_kernel.h>

#include "./libs/glm/glm/glm.hpp"
#include "./libs/glm/glm/gtc/matrix_transform.hpp"
#include "./libs/glm/glm/gtc/matrix_access.hpp"
#include "./libs/glm/glm/gtx/transform.hpp"
#include "./libs/glm/glm/gtc/quaternion.hpp"

#include "../utils.cuh"

// #include "./include/OrbitControls.h"
// #include "./include/DesktopVRControls.h"

#include "../HostDeviceInterface.h"

extern "C" __global__
void kernel_drawPoints(PointData points, RenderTarget target) {
	uint32_t index = cg::this_grid().thread_rank();
	if (index >= points.count) return;
	uint32_t flags = points.flags[index];
	if (flags & FLAGS_DELETED) return;

	vec4 view = target.view * (points.transform * vec4(points.position[index], 1.0f));
	float depth = -view.z;
	if (!(depth > 0.0f)) return;
	vec4 clip = target.proj * view;
	vec2 screen = (vec2(clip) / clip.w * 0.5f + 0.5f) * vec2(target.width, target.height);
	int size = clamp(points.pixelSize, 1, 16);
	if (!(screen.x >= -size && screen.x < target.width + size &&
		screen.y >= -size && screen.y < target.height + size)) return;

	uint32_t color = points.color[index] | 0xff000000u;
	if ((flags & FLAGS_SELECTED) && !target.cameraPreview) {
		uint32_t red = min(uint32_t((color & 255u) * 1.5f + 50.1f), 255u);
		color = (color & 0xffffff00u) | red;
	}
	uint64_t pixel = (uint64_t(__float_as_uint(depth)) << 32) | color;
	ivec2 first(int(ceilf(screen.x - 0.5f * size)), int(ceilf(screen.y - 0.5f * size)));
	for (int y = max(first.y, 0); y < min(first.y + size, target.height); ++y) {
		for (int x = max(first.x, 0); x < min(first.x + size, target.width); ++x) {
			atomicMin(&target.framebuffer[x + y * target.width], pixel);
		}
	}
}
extern "C" __global__
void kernel_compute_boundingbox(CommonLaunchArgs args, PointData model, vec3& min, vec3& max){

	int index = cg::this_grid().thread_rank();

	if(index >= model.count) return;

	vec3 pos = vec3(model.transform * vec4(model.position[index], 1.0f));

	// should probably do warp&block level reduce before atomic min/max
	// the ifs are hacky but still improve perf from 15 to 4 ms
	if(pos.x < min.x) atomicMinFloat(&min.x, pos.x);
	if(pos.y < min.y) atomicMinFloat(&min.y, pos.y);
	if(pos.z < min.z) atomicMinFloat(&min.z, pos.z);
	if(pos.x > max.x) atomicMaxFloat(&max.x, pos.x);
	if(pos.y > max.y) atomicMaxFloat(&max.y, pos.y);
	if(pos.z > max.z) atomicMaxFloat(&max.z, pos.z);

}

extern "C" __global__
void kernel_update_model(CommonLaunchArgs args, RenderTarget target, PointData model){

	auto grid = cg::this_grid();

	auto uniforms = args.uniforms;
	// auto controls = args.controls;
	auto& mouse = args.mouseEvents;
	auto keys = args.keys;
	// auto desktopVrControls = args.desktopVrControls;
	auto state = args.state;
	auto& keyEvents = args.keyEvents;

	uint64_t t_start = nanotime();

	// if(grid.thread_rank() == 0){
	// 	if(state->counter == 0){
	// 		state->vr_transform = mat4(1.0f);
	// 		state->vr_controller_neutral = mat4(1.0f);
	// 	}
	// }

	// bool noInput = mouse.action == 0 && mouse.button == 0 && keys->mods == 0;
	bool thereIsInput = mouse.buttonPressed != 0 || mouse.action != 0 || mouse.button != 0 || keys->mods != 0;
	thereIsInput = thereIsInput || keys->isCtrlDown();
	thereIsInput = thereIsInput || keys->isAltDown();
	thereIsInput = thereIsInput || keys->isShiftDown();
	thereIsInput = thereIsInput || keyEvents.numEvents > 0;
	thereIsInput = thereIsInput || mouse.isMiddleDown;
	thereIsInput = thereIsInput || args.brush.mode != BRUSHMODE::NONE;

	grid.sync();

	// prepare rays
	vec3 origin = vec3(inverse(target.view) * vec4(0.0, 0.0, 0.0, 1.0));

	vec4 dir_00_projspace = vec4{-1.0f, -1.0f, 1.0f, 1.0f};
	vec4 dir_01_projspace = vec4{-1.0f,  1.0f, 1.0f, 1.0f};
	vec4 dir_10_projspace = vec4{ 1.0f, -1.0f, 1.0f, 1.0f};
	vec4 dir_11_projspace = vec4{ 1.0f,  1.0f, 1.0f, 1.0f};

	float right = 1.0f / target.proj[0][0];
	float up = 1.0f / target.proj[1][1];
	vec4 dir_00_worldspace = inverse(target.view) * vec4(-right, -up, -1.0f, 1.0f);
	vec4 dir_01_worldspace = inverse(target.view) * vec4(-right,  up, -1.0f, 1.0f);
	vec4 dir_10_worldspace = inverse(target.view) * vec4( right, -up, -1.0f, 1.0f);
	vec4 dir_11_worldspace = inverse(target.view) * vec4( right,  up, -1.0f, 1.0f);

	auto getRayDir = [&](float u, float v){
		float A_00 = (1.0f - u) * (1.0f - v);
		float A_01 = (1.0f - u) *         v;
		float A_10 =         u  * (1.0f - v);
		float A_11 =         u  *         v;

		vec3 dir = (
			A_00 * dir_00_worldspace + 
			A_01 * dir_01_worldspace + 
			A_10 * dir_10_worldspace + 
			A_11 * dir_11_worldspace - vec4(origin, 1.0));
		dir = normalize(dir);

		return dir;
	};

	grid.sync();

	vec3 brushPos = args.state->hovered_pos;
	float distToPos = length(origin - brushPos);
	float brushRadius = distToPos / 15.0f;

	// handle selection / deselection
	mat4 transform = target.proj * target.view;

	float u = float(mouse.pos_x) / target.width;
	float v = float(mouse.pos_y) / target.height;
	vec3 dir = getRayDir(u, v);

	if(thereIsInput)
	process(model.count, [&](int index){
		uint32_t flag = model.flags[index];
		vec3 pos = model.position[index];
		vec3 worldPos = vec3(model.transform * vec4(pos, 1.0f));

		vec3 camToPoint = worldPos - origin;

		float t = glm::dot(dir, camToPoint);

		vec3 pointOnLine = origin + t * dir;
		float pointToLineDistance = length(pointOnLine - worldPos);

		vec4 ndc = transform * vec4(worldPos, 1.0f);
		vec2 imgCoords = vec2(
			(0.5f * (ndc.x / ndc.w) + 0.5f) * target.width,
			(0.5f * (ndc.y / ndc.w) + 0.5f) * target.height
		);

		vec2 mpos = vec2(mouse.pos_x, mouse.pos_y);
		float d = length(imgCoords - mpos);

		if(t < 0.0f){
			d = Infinity;
		}

		bool isHighlighted = d < args.brush.size;
		if(isHighlighted){
			flag = flag | FLAGS_HIGHLIGHTED;
		}else{
			flag = flag & (~FLAGS_HIGHLIGHTED);
		}

		if(args.brush.mode == BRUSHMODE::SELECT){
			
			bool isSelected = isHighlighted && mouse.isLeftDown;

			if(isSelected){
				flag = flag | FLAGS_SELECTED;
			}
		}else if(args.brush.mode == BRUSHMODE::REMOVE_FLAGS){
			bool isSelected = isHighlighted && mouse.isLeftDown;

			if(isSelected){
				flag = flag & (~0b1001);
			}
		}else if(args.brush.mode == BRUSHMODE::ERASE){
			bool isSelected = isHighlighted && mouse.isLeftDown;

			if(isHighlighted){
				flag = flag | 0b010;
			}else{
				flag = flag & (~0b010);
			}

			if(isSelected){
				flag = flag | 0b1000;
			}
		}

		model.flags[index] = flag;

		// // TRANSLATION
		// if(mouse.isMiddleDown && (flag & FLAGS_SELECTED)){

		// 	vec2 diff = {
		// 		mouse.pos_x - args.mouseEvents_prev.pos_x,
		// 		mouse.pos_y - args.mouseEvents_prev.pos_y
		// 	};

		// 	auto ux = -diff.x / 1000.0f;
		// 	auto uy = diff.y / 1000.0f;

		// 	float x = -ux * controls.radius;
		// 	float y = uy * controls.radius;
		// 	float z = 0.0f;

		// 	mat4 world = controls.world;

		// 	vec3 _pos     = vec3(world * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
		// 	vec3 _right   = vec3(world * glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
		// 	vec3 _forward = vec3(world * glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));
		// 	vec3 _up      = vec3(world * glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));

		// 	_right   = glm::normalize(_right   - _pos) * x;
		// 	_forward = glm::normalize(_forward - _pos) * y;
		// 	_up      = glm::normalize(_up      - _pos) * (-z);

		// 	model.position[index] += _right + _forward + _up;
			
		// }
	});

}
