// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

struct FWindowsGPUInfo
{
	uint32 VendorId = 0;
	uint32 DeviceId = 0;
	uint64 DedicatedVideoMemory = 0;
	FString AdapterName;
};

class FWindowsD3D
{
public:
	static WINDOWSD3D_API FWindowsGPUInfo GetExpectedGPUInfo();
	static WINDOWSD3D_API FWindowsGPUInfo GetGPUInfoByDedicatedMemory();
	static WINDOWSD3D_API uint64 ChooseD3D11Adapter(uint64 DesiredAdapterLuid);
	static WINDOWSD3D_API uint64 ChooseD3D12Adapter(uint64 DesiredAdapterLuid);
};
