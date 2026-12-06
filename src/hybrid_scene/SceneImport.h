#pragma once

#include <filesystem>

struct SplatEditor;

// Adds an asset to the current scene. Reports unsupported or unreadable input by exception.
void importSceneAsset(SplatEditor& editor, const std::filesystem::path& path);
