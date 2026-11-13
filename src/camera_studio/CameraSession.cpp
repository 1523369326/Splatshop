#include "CameraSession.h"

#include <cstdint>
#include <utility>

void CameraSession::checkpoint() {
	undoStack.push_back({path, output});
	if(undoStack.size() > 100) undoStack.erase(undoStack.begin());
	redoStack.clear();
}

void CameraSession::select(int index) {
	selected = index;
	timelinePreview = playing = false;
}

void CameraSession::changed() {
	playing = timelinePreview = false;
	playhead = std::min(playhead, path.duration());
}

void CameraSession::history(bool redo) {
	auto& from = redo ? redoStack : undoStack;
	auto& to = redo ? undoStack : redoStack;
	if(from.empty()) return;
	to.push_back({path, output});
	path = std::move(from.back().path);
	output = from.back().output;
	from.pop_back();
	selected = path.keys.empty() ? -1 : std::clamp(selected, 0, int(path.keys.size()) - 1);
	changed();
}

bool CameraSession::validSelection() const {
	return selected >= 0 && selected < int(path.keys.size());
}

bool CameraSession::canUndo() const { return !undoStack.empty(); }
bool CameraSession::canRedo() const { return !redoStack.empty(); }

void CameraSession::update(float dt) {
	if(!playing || !std::isfinite(dt) || dt < 0) return;
	playhead += dt * playbackSpeed;
	float duration = path.duration();
	if(playhead >= duration) {
		if(loopPlayback && duration > 0) playhead = std::fmod(playhead, duration);
		else { playhead = duration; playing = false; }
	}
}

bool CameraSession::add(CameraKeyframe key, bool insertAfterSelected) {
	if(path.keys.size() >= 512) return false;
	checkpoint();
	int index = insertAfterSelected && validSelection() ? selected + 1 : int(path.keys.size());
	path.keys.insert(path.keys.begin() + index, std::move(key));
	select(index);
	changed();
	return true;
}

void CameraSession::clear() {
	if(path.keys.empty()) return;
	checkpoint();
	path.keys.clear();
	select(-1);
	changed();
}

void CameraSession::eraseSelected() {
	if(!validSelection()) return;
	checkpoint();
	path.keys.erase(path.keys.begin() + selected);
	select(path.keys.empty() ? -1 : std::min(selected, int(path.keys.size()) - 1));
	changed();
}

void CameraSession::duplicateSelected() {
	if(!validSelection() || path.keys.size() >= 512) return;
	add(path.keys[selected], true);
}

void CameraSession::moveSelected(int offset) {
	if(!validSelection()) return;
	auto destination = int64_t(selected) + offset;
	if(destination < 0 || destination >= int64_t(path.keys.size()) || destination == selected) return;
	checkpoint();
	std::swap(path.keys[selected], path.keys[size_t(destination)]);
	select(int(destination));
	changed();
}

void CameraSession::replaceDocument(CameraPath newPath, CameraOutputSettings newOutput) {
	checkpoint();
	path = std::move(newPath);
	output = newOutput;
	select(path.keys.empty() ? -1 : 0);
	playhead = 0;
	changed();
}

void CameraSession::straighten() {
	if(path.keys.size() <= 2) return;
	checkpoint();
	auto start = path.keys.front().position, end = path.keys.back().position;
	for(size_t i = 0; i < path.keys.size(); ++i)
		path.keys[i].position = glm::mix(start, end, float(i) / (path.keys.size() - 1));
	path.closed = false;
	changed();
}
