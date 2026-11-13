#pragma once

#include "CameraStudioHost.h"

#include <memory>

struct SplatEditor;

// 主编辑器的适配层独占所有宿主状态与 GPU 资源访问。
class EditorCameraStudioHost final : public CameraStudioHost {
public:
	explicit EditorCameraStudioHost(SplatEditor& editor);
	~EditorCameraStudioHost() override;
	CameraKeyframe camera() const override;
	void applyCamera(const CameraKeyframe& camera) override;
	CameraStudioViewport viewport() const override;
	CameraStudioInput input() const override;
	glm::vec3 overviewTarget() const override;
	float overviewRadius() const override;
	void captureOverview() override;
	void restoreOverview() override;
	void consumeMouse() override;
	void prepareStudio() override;
	CameraStudioAvailability availability() const override;
	void disableShortcuts() override;
	void cancelAction() override;
	std::vector<glm::vec3> sampleScenePoints() override;
	CameraPreviewFrame renderPreview(const CameraPreviewRequest& request) override;
	void shutdown() override;

private:
	struct Impl;
	std::unique_ptr<Impl> impl;
};
