// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Catch2 global group bootstrap for the GrpcCoreNghttp2 tests. Like GrpcCoreTests / ProtoCoreTests,
// this target links neither the engine nor CoreUObject, so the minimal platform-file-stub init is all
// that is required for FString / UTF-8 conversion and TArray allocation to work. The FTSTicker the
// nghttp2 connection pumps on is part of Core and works without any further setup.

#include "TestCommon/CoreUtilities.h"
#include "TestCommon/Initialization.h"

#include "HAL/PlatformMisc.h"

#include "Harness/TestWorkerThread.h"

#include <catch2/catch_test_macros.hpp>

GROUP_BEFORE_GLOBAL(Catch::DefaultGroup)
{
	UsePlatformFileStubIfRequired();
	// The project directory is computed lazily and its first computation must run on the game thread
	// (FPaths::OnProjectDirChanged checks it). In TransportThread mode the first log line can come from the
	// transport thread, and creating the log file writer there would compute it off the game thread.
	FPlatformMisc::ProjectDir();
}

GROUP_AFTER_GLOBAL(Catch::DefaultGroup)
{
	UE::Grpc::TestThreads::JoinAllTestThreads();
	CleanupLocalization();
}
