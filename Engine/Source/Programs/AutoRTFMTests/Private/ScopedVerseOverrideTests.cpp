// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Catch2Includes.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "Serialization/LargeMemoryData.h"
#include "VerseVM/VVMVerseHangDetection.h"

#include <thread>

TEST_CASE("VerseHangDetection.ThreadOverride")
{
	using namespace VerseHangDetection;
	const TOptional<FHangDetectionSettings> PreviousOverride = GetThreadOverride();
	ON_SCOPE_EXIT { SetThreadOverride(PreviousOverride); };
	const float DefaultThreshold = VerseHangThreshold();
	const bool bDefaultDetectDuringDebugging = ShouldDetectDuringDebugging();
	{
		SetThreadOverride(FHangDetectionSettings{30.0f, false});
	}
	// Leaving the caller's scope does not clear the override.
	REQUIRE(VerseHangThreshold() == 30.0f);
	REQUIRE(!ShouldDetectDuringDebugging());
	REQUIRE(!IsComputationLimitExceeded(FPlatformTime::Seconds() - 1.0));
	const TOptional<FHangDetectionSettings> Snapshot = GetThreadOverride();
	REQUIRE(Snapshot.IsSet());
	SetThreadOverride(FHangDetectionSettings{0.1f, true});
	REQUIRE(VerseHangThreshold() == 0.1f);
	REQUIRE(ShouldDetectDuringDebugging());
	REQUIRE(IsComputationLimitExceeded(FPlatformTime::Seconds() - 1.0));
	REQUIRE(!IsComputationLimitExceeded(0.0));
	REQUIRE(Snapshot->ThresholdSeconds == 30.0f);
	REQUIRE(!Snapshot->bDetectDuringDebugging);
	SetThreadOverride({});
	REQUIRE(!GetThreadOverride().IsSet());
	REQUIRE(VerseHangThreshold() == DefaultThreshold);
	REQUIRE(ShouldDetectDuringDebugging() == bDefaultDetectDuringDebugging);
}

TEST_CASE("VerseHangDetection.ThreadOverrideIsolation")
{
	using namespace VerseHangDetection;
	const TOptional<FHangDetectionSettings> PreviousOverride = GetThreadOverride();
	ON_SCOPE_EXIT { SetThreadOverride(PreviousOverride); };
	const float DefaultThreshold = VerseHangThreshold();
	SetThreadOverride(FHangDetectionSettings{30.0f, false});
	float Before = 0.0f;
	float During = 0.0f;
	float After = 0.0f;
	bool bWorkerLimitExceeded = false;
	std::thread Worker([&]
	{
		Before = VerseHangThreshold();
		SetThreadOverride(FHangDetectionSettings{0.1f, true});
		During = VerseHangThreshold();
		bWorkerLimitExceeded = IsComputationLimitExceeded(FPlatformTime::Seconds() - 1.0);
		SetThreadOverride({});
		After = VerseHangThreshold();
	});
	Worker.join();
	REQUIRE(Before == DefaultThreshold);
	REQUIRE(During == 0.1f);
	REQUIRE(After == DefaultThreshold);
	REQUIRE(bWorkerLimitExceeded);
	REQUIRE(VerseHangThreshold() == 30.0f);
	REQUIRE(!ShouldDetectDuringDebugging());
}

namespace
{
// Detect buffer reuse by size: pooled buffers keep their size, and new buffers start at zero.
void CheckPoolRetainsBuffer(bool bExpected, int64 Marker)
{
	{
		FPooledLargeMemoryData Buffer;
		REQUIRE(Buffer.Get().Write(nullptr, Marker, 0));
	}
	FPooledLargeMemoryData::FScopedMaxPoolLengthOverride Cleanup(0);
	FPooledLargeMemoryData Probe;
	REQUIRE((Probe.Get().GetSize() == Marker) == bExpected);
}
} // namespace

TEST_CASE("LargeMemoryData.ScopedOverride")
{
	using FOverride = FPooledLargeMemoryData::FScopedMaxPoolLengthOverride;
	FOverride Outer(MAX_int32);
	CheckPoolRetainsBuffer(true, 101);
	{
		FOverride Inner(0);
		CheckPoolRetainsBuffer(false, 102);
		// The worker inherits neither the parent's disabled pooling nor its scope state.
		bool bWorkerRetainedBuffer = false;
		std::thread Worker([&]
		{
			FOverride WorkerOverride(MAX_int32);
			{
				FPooledLargeMemoryData Buffer;
				Buffer.Get().Write(nullptr, 103, 0);
			}
			FOverride Cleanup(0);
			FPooledLargeMemoryData Probe;
			bWorkerRetainedBuffer = Probe.Get().GetSize() == 103;
		});
		Worker.join();
		REQUIRE(bWorkerRetainedBuffer);
		CheckPoolRetainsBuffer(false, 104);
	}
	CheckPoolRetainsBuffer(true, 105);
}

TEST_CASE("LargeMemoryData.ScopedOverrideDeferredRelease")
{
	using FOverride = FPooledLargeMemoryData::FScopedMaxPoolLengthOverride;
	FOverride Outer(MAX_int32);
	for (bool bAbort : {false, true})
	{
		// Destroy the buffer and end the override before transaction callbacks run.
		const int64 Marker = bAbort ? 107 : 106;
		const AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
		{
			{
				FOverride Inner(0);
				FPooledLargeMemoryData Buffer;
				// Keep the marker through rollback to detect an incorrectly pooled buffer.
				AutoRTFM::Open([&] { REQUIRE(Buffer.Get().Write(nullptr, Marker, 0)); });
			}
			if (bAbort)
			{
				AutoRTFM::AbortTransaction();
			}
		});
		REQUIRE(Result == (bAbort ? AutoRTFM::ETransactionResult::AbortedByRequest : AutoRTFM::ETransactionResult::Committed));
		{
			FOverride Cleanup(0);
			FPooledLargeMemoryData Probe;
			REQUIRE(Probe.Get().GetSize() != Marker);
		}
		CheckPoolRetainsBuffer(true, 108);
	}
	AutoRTFM::Testing::Abort([]
	{
		FOverride Inner(0);
		AutoRTFM::AbortTransaction();
	});
	CheckPoolRetainsBuffer(true, 109);
}
