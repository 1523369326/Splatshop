#pragma once

#include "HostDeviceInterface.h"
#include "CudaVirtualMemory.h"



struct PointDataManager{

	shared_ptr<CudaVirtualMemory> vm_position = nullptr;
	shared_ptr<CudaVirtualMemory> vm_color = nullptr;
	shared_ptr<CudaVirtualMemory> vm_flags = nullptr;

	PointData data;

	PointDataManager(){
		vm_position   = CudaVirtualMemory::create();
		vm_color      = CudaVirtualMemory::create();
		vm_flags      = CudaVirtualMemory::create();

		data.position      = (vec3*)vm_position->cptr;
		data.color         = (uint32_t*)vm_color->cptr;
		data.flags         = (uint32_t*)vm_flags->cptr;
	}

	void commit(uint64_t numPoints){
		vm_position->commit(sizeof(*data.position) * numPoints);
		vm_color->commit(sizeof(*data.color) * numPoints);
		vm_flags->commit(sizeof(*data.flags) * numPoints);
		// Growing a virtual allocation may move its base address.
		data.position = reinterpret_cast<vec3*>(vm_position->cptr);
		data.color = reinterpret_cast<uint32_t*>(vm_color->cptr);
		data.flags = reinterpret_cast<uint32_t*>(vm_flags->cptr);
	}

	uint64_t getGpuMemoryUsage(){
		uint64_t usage = 0;
		
		usage += vm_position->comitted;
		usage += vm_color->comitted;
		usage += vm_flags->comitted;
		
		return usage;
	}

};

