// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Catch2 global group bootstrap for the GrpcCore tests. Like ProtoCoreTests, this target
// links neither the engine nor CoreUObject, so the minimal platform-file-stub init (matching
// MathCoreTests / ProtoCoreTests) is all that is required for FString / UTF-8 conversion and
// TArray allocation to work.

#include "TestCommon/CoreUtilities.h"
#include "TestCommon/Initialization.h"
#include "Containers/Ticker.h"

#include "TestWorkerThread.h"

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	UsePlatformFileStubIfRequired();
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	// Loopback/call tickers leave one-shot delegates (and removed-but-unticked ones) in the function-local
	// core ticker. Their captures hold TPromise/TFuture states that return pooled events to a
	// TLazySingleton on destruction, so drop them now or they die in static destruction after the
	// singleton is gone (LazySingleton.h Ptr assert on exit on some platforms).
	UE::Grpc::TestThreads::JoinAllTestThreads();
	FTSTicker::GetCoreTicker().Reset();
	CleanupLocalization();
}
