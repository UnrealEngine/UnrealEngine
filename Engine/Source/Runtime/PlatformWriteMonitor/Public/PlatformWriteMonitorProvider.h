// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeatures.h"

enum class EPlatformWriteQuota : uint8
{
	Normal,
	Caution,
	Exceeded,
};

struct FPlatformWriteInfo
{
	// Length of the tracking window in milliseconds.
	uint64 WindowMS = 0;

	// Bytes of write budget remaining in the current tracking window.
	uint64 BytesRemaining = 0;

	// Hard byte limit for the current tracking window (0 if not tracked by this platform).
	uint64 ByteLimit = 0;

	// Write operation budget remaining in the current tracking window (0 if ops not tracked by this platform).
	uint32 OpsRemaining = 0;

	// Hard operation limit for the tracking window (0 if not tracked by this platform).
	uint32 OpsLimit = 0;

	// Recommended sustained write rate in bytes/second to stay within safe operating margins.
	uint64 AdvisedBytesPerSec = MAX_uint64;

	// Recommended ops rate per minute to avoid hitting the ops limit (0 if ops not tracked).
	uint32 AdvisedOpsPerMin = 0;

	// Maximum instantaneous write rate in bytes/second before hitting platform write limits (MAX_uint64 if unconstrained).
	uint64 MaxBytesPerSec = MAX_uint64;

	// Maximum ops rate per minute that a Burst write may use (0 if ops are not tracked or the platform offers no burst above AdvisedOpsPerMin).
	uint32 MaxOpsPerMin = 0;

	// Byte quota state as judged by the active platform provider (Normal if not tracked by this platform).
	EPlatformWriteQuota ByteQuota = EPlatformWriteQuota::Normal;

	// Ops quota state as judged by the active platform provider (Normal if not tracked by this platform).
	EPlatformWriteQuota OpsQuota = EPlatformWriteQuota::Normal;

	// timestamp when this data was captured by the provider
	uint64 SnapshotCycles64 = 0;

};

class IPlatformWriteMonitorProvider : public IModularFeature
{
public:
	virtual ~IPlatformWriteMonitorProvider() = default;

	// get the raw platform-specific snapshot
	virtual FPlatformWriteInfo GetLatestWriteInfo() = 0;

	// estimate how many real platform write operations a write of this size will cost. Used for ops-budget accounting on supported platforms.
	virtual uint32 EstimateOpsForWrite(uint64 BytesToWrite) { return 1; }

	// for extending PlatformWrite.DebugShow
	virtual void GetDebugLines(TArray<FString>& OutLines) {}


	static FName GetModularFeatureName()
	{
		return FName("PlatformWriteMonitorProvider"); 
	}
};
