// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include <atomic>

/** Shared across codec replacements during ordinary stream draining; invalidated by seek/resume/close. */
struct FElectraCpuYuvGeneration
{
	std::atomic<uint64> Value {0};
};

/** A dequeued hardware decoder output. Validity is checked at copy and at conversion; a sample invalidated in between may render once before the player discards it. */
class IElectraCpuYuvOutput
{
public:
	struct FPlaneDestination
	{
		uint8* Data = nullptr;
		uint64 ByteCount = 0;
		uint32 Stride = 0;
	};

	enum class ECopyResult
	{
		Succeeded,
		Cancelled,
		Failed
	};
	virtual ~IElectraCpuYuvOutput() = default;
	virtual FIntPoint GetDim() const = 0;
	/** True while this playback generation is valid, including after its pixels have been copied. */
	virtual bool IsValid() const = 0;
	/** Consumes the output once. No decoder-owned pointer survives this call. */
	virtual ECopyResult CopyTo(const FPlaneDestination (&Destinations)[3]) = 0;
	/** Releases an unconsumed output, or ignores one invalidated by flush. */
	virtual void Discard() = 0;
	/** Report upload failure to the decoder thread and release an unconsumed output. */
	virtual void Fail(const TCHAR* Message) = 0;
};
