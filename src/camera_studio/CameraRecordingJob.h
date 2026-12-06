#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>
#include "CameraPath.h"

// 冻结录制输入，帧号决定采样时刻，不依赖实时帧率或图形上下文。
class CameraRecordingJob {
public:
	CameraRecordingJob();
	~CameraRecordingJob();
	CameraRecordingJob(const CameraRecordingJob&) = delete;
	CameraRecordingJob& operator=(const CameraRecordingJob&) = delete;

	void start(const std::filesystem::path& outputFile, CameraPath snapshot, CameraOutputSettings output);
	void append(const std::vector<uint8_t>& rgb);
	bool stop();
	bool active() const;
	bool completed() const;
	uint32_t frameCount() const;
	uint32_t totalFrames() const;
	float sampleTime() const;
	CameraKeyframe pose() const;
	int width() const;
	int height() const;
	int quality() const;

private:
	struct Impl;
	std::unique_ptr<Impl> impl;
};
