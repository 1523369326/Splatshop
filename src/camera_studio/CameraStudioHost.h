#pragma once

#include "CameraPath.h"

#include <cstdint>
#include <vector>

struct CameraStudioViewport {
	glm::mat4 view{1.0f};
	glm::mat4 projection{1.0f};
	glm::vec2 size{0.0f};
};

struct CameraStudioInput {
	double dt = 0;
	// 相机局部坐标：D-A、E-Q、S-W。
	glm::vec3 movement{0.0f};
	bool keyT = false, keyR = false, keyDelete = false;
};

struct CameraStudioAvailability {
	bool desktop = true;
	bool guiVisible = true;
	bool compatibleView = true;
	bool hasActiveAction = false;
};

struct CameraPreviewRequest {
	CameraKeyframe pose;
	int width = 1280, height = 720;
	bool readback = false;
};

struct CameraPreviewFrame {
	// 宿主管理纹理；调整预览尺寸或 shutdown 后旧句柄失效。
	std::uintptr_t texture = 0;
	// 仅 readback 请求返回从上到下、紧密排列的 RGB 像素。
	std::vector<std::uint8_t> rgb;
};

// UI/轨迹层只认识相机与渲染请求，不依赖编辑器、CUDA 或 OpenGL。
class CameraStudioHost {
public:
	virtual ~CameraStudioHost() = default;
	virtual CameraKeyframe camera() const = 0;
	virtual void applyCamera(const CameraKeyframe& camera) = 0;
	virtual CameraStudioViewport viewport() const = 0;
	virtual CameraStudioInput input() const = 0;
	virtual glm::vec3 overviewTarget() const = 0;
	virtual float overviewRadius() const = 0;
	virtual void captureOverview() = 0;
	virtual void restoreOverview() = 0;
	virtual void consumeMouse() = 0;
	virtual void prepareStudio() = 0;
	virtual CameraStudioAvailability availability() const = 0;
	virtual void disableShortcuts() = 0;
	virtual void cancelAction() = 0;
	virtual std::vector<glm::vec3> sampleScenePoints() = 0;
	virtual CameraPreviewFrame renderPreview(const CameraPreviewRequest& request) = 0;
	// 必须在宿主图形上下文销毁前调用；可重复调用，也允许随后重新打开。
	virtual void shutdown() = 0;
};
