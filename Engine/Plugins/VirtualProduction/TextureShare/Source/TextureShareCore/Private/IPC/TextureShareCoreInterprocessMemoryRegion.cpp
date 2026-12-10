// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IPC/TextureShareCoreInterprocessMemoryRegion.h"
#include "IPC/Containers/TextureShareCoreInterprocessMemory.h"

#include "Module/TextureShareCoreLog.h"

#include "Windows/WindowsPlatformProcess.h"
#include "Logging/LogScopedVerbosityOverride.h"

//////////////////////////////////////////////////////////////////////////////////////////////
// FTextureShareCoreInterprocessMemoryRegion
//////////////////////////////////////////////////////////////////////////////////////////////
FTextureShareCoreInterprocessMemoryRegion::FTextureShareCoreInterprocessMemoryRegion(const FString& InSharedMemoryRegionName)
	: SharedMemoryRegionName(InSharedMemoryRegionName)
{ }

FTextureShareCoreInterprocessMemoryRegion::~FTextureShareCoreInterprocessMemoryRegion()
{
	ReleaseInterprocessObjects();
}

bool FTextureShareCoreInterprocessMemoryRegion::Initialize()
{
	if (PlatformMemoryRegion)
	{
		return false;
	}

	uint32 AccessMode = FPlatformMemory::ESharedMemoryAccess::Read | FPlatformMemory::ESharedMemoryAccess::Write;
	SIZE_T SharedMemorySize = sizeof(FTextureShareCoreInterprocessMemory);

	LOG_SCOPE_VERBOSITY_OVERRIDE(LogHAL, ELogVerbosity::Error);

	// Open existing shared memory region:
	FPlatformMemory::FSharedMemoryRegion* SharedMemoryRegion = FPlatformMemory::MapNamedSharedMemoryRegion(*SharedMemoryRegionName, false, AccessMode, SharedMemorySize);
	if (SharedMemoryRegion)
	{
		UE_TS_LOG(LogTextureShareCore, Log, "Open exist shared memory region '%ls'.", *SharedMemoryRegionName);

		// Use exist shared memory
		PlatformMemoryRegion = SharedMemoryRegion;

		return true;
	}
	else
	{
		// Open new shared memory region
		SharedMemoryRegion = FPlatformMemory::MapNamedSharedMemoryRegion(*SharedMemoryRegionName, true, AccessMode, SharedMemorySize);
		if (SharedMemoryRegion)
		{
			UE_TS_LOG(LogTextureShareCore, Log, "Create new shared memory region '%ls'. Memory cleared.", *SharedMemoryRegionName);

			// initialize memory with zeroes
			check(SharedMemoryRegion->GetAddress());
			FMemory::Memzero(SharedMemoryRegion->GetAddress(), SharedMemoryRegion->GetSize());

			PlatformMemoryRegion = SharedMemoryRegion;

			return true;
		}
	}

	UE_TS_LOG(LogTextureShareCore, Error, "Failed to open shared memory area '%ls'", *SharedMemoryRegionName);

	return false;
}

FTextureShareCoreInterprocessMemory* FTextureShareCoreInterprocessMemoryRegion::GetInterprocessMemory() const
{
	if (FPlatformMemory::FSharedMemoryRegion* SharedMemoryRegion = static_cast<FPlatformMemory::FSharedMemoryRegion*>(PlatformMemoryRegion))
	{
		return static_cast<FTextureShareCoreInterprocessMemory*>(SharedMemoryRegion->GetAddress());
	}

	return nullptr;
}

bool FTextureShareCoreInterprocessMemoryRegion::CleanupInterprocessObjects() const
{
	// NOT IMPLEMENTED
	return false;
}

void FTextureShareCoreInterprocessMemoryRegion::ReleaseInterprocessObjects()
{
	if (FPlatformMemory::FSharedMemoryRegion* SharedMemoryRegion = static_cast<FPlatformMemory::FSharedMemoryRegion*>(PlatformMemoryRegion))
	{
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogHAL, ELogVerbosity::Error);

		UE_TS_LOG(LogTextureShareCore, Log, "Release shared memory area '%ls'", *SharedMemoryRegionName);

		FPlatformMemory::UnmapNamedSharedMemoryRegion(SharedMemoryRegion);
		SharedMemoryRegion = nullptr;
	}
}
