#pragma once

#include "CameraPath.h"

// 编辑状态与界面无关；历史同时保存轨迹和输出设置。
class CameraSession {
public:
	CameraPath path;
	CameraOutputSettings output;
	int selected = -1;
	bool playing = false;
	bool timelinePreview = false;
	bool loopPlayback = false;
	float playhead = 0;
	float playbackSpeed = 1;

	void checkpoint();
	void select(int index);
	void changed();
	void history(bool redo);
	bool validSelection() const;
	bool canUndo() const;
	bool canRedo() const;
	void update(float dt);
	bool add(CameraKeyframe key, bool insertAfterSelected);
	void clear();
	void eraseSelected();
	void duplicateSelected();
	void moveSelected(int offset);
	void replaceDocument(CameraPath newPath, CameraOutputSettings newOutput);
	void straighten();

private:
	struct Snapshot {
		CameraPath path;
		CameraOutputSettings output;
	};
	std::vector<Snapshot> undoStack, redoStack;
};
