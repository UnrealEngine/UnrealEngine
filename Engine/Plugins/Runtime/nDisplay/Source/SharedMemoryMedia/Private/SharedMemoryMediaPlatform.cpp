// Copyright Epic Games, Inc. All Rights Reserved.

#include "SharedMemoryMediaPlatform.h"


// Declare the CVar to control GPU fence waiting method
TAutoConsoleVariable<int32> CVarSharedMemoryMediaFenceWaitingMethod(
	TEXT("SharedMemoryMedia.FenceWaitingMethod"),
	static_cast<int32>(ESharedMemoryMediaFenceWaitingMethod::Poll),
	TEXT("Choose how GPU fences are waited on in shared memory media.\n")
	TEXT("0: Poll Fence for completion\n")
	TEXT("1: Use Fence->Wait. It is experimental, adds a variable amount of latency, but is more CPU efficient."),
	ECVF_Default
);

FString FSharedMemoryMediaPlatformFactory::GetRhiTypeString(const ERHIInterfaceType RhiType)
{
	static TMap<ERHIInterfaceType, FString> Rhis;

	if (!Rhis.Num())
	{
		Rhis.Emplace(ERHIInterfaceType::Hidden, TEXT("Hidden"));
		Rhis.Emplace(ERHIInterfaceType::Null, TEXT("Null"));
		Rhis.Emplace(ERHIInterfaceType::D3D11, TEXT("D3D11"));
		Rhis.Emplace(ERHIInterfaceType::D3D12, TEXT("D3D12"));
		Rhis.Emplace(ERHIInterfaceType::Vulkan, TEXT("Vulkan"));
		Rhis.Emplace(ERHIInterfaceType::Metal, TEXT("Metal"));
		Rhis.Emplace(ERHIInterfaceType::Agx, TEXT("Agx"));
		Rhis.Emplace(ERHIInterfaceType::OpenGL, TEXT("OpenGL"));
	};

	const FString* RhiString = Rhis.Find(RhiType);

	return RhiString ? *RhiString : TEXT("Unknown");
}

bool FSharedMemoryMediaPlatformFactory::RegisterPlatformForRhi(ERHIInterfaceType RhiType, CreateSharedMemoryMediaPlatform PlatformCreator)
{
	PlatformCreators.Add(RhiType, PlatformCreator);
	return true;
}

TSharedPtr<FSharedMemoryMediaPlatform, ESPMode::ThreadSafe> FSharedMemoryMediaPlatformFactory::CreateInstanceForRhi(ERHIInterfaceType RhiType)
{
	if (const CreateSharedMemoryMediaPlatform* Creator = PlatformCreators.Find(RhiType))
	{
		return (*Creator)();
	}

	return nullptr;
}

FSharedMemoryMediaPlatformFactory* FSharedMemoryMediaPlatformFactory::Get()
{
	static FSharedMemoryMediaPlatformFactory Instance;
	return &Instance;
}


void FSharedMemoryMediaPlatform::GPUFenceWait_AnyThread(FGPUFenceRHIRef Fence, const FRHIGPUMask GpuMask)
{
	while (Fence && !Fence->Poll())
	{
		FPlatformProcess::SleepNoStats(0);
	}
}