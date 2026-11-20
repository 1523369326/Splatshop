#pragma once

#include <string>

#include "SceneNode.h"
#include "HostDeviceInterface.h"
#include "Points.h"
#include "PointsManagement.h"

using std::string;

struct SNPoints : public SceneNode{

	shared_ptr<Points> points;
	PointDataManager manager;

	SNPoints(string name, shared_ptr<Points> points)
		: SceneNode(name)
	{
		this->points = points;
		transform = points->world;
		manager.data.transform = transform;
		aabb = {points->min, points->max};
	}

	SNPoints(string name)
		: SNPoints(name, make_shared<Points>()) {}

	uint64_t getGpuMemoryUsage(){
		return manager.getGpuMemoryUsage();
	}

	Box3 getBoundingBox() override {
		return worldBounds(aabb);
	}

};
