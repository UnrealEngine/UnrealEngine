// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "HAL/PlatformOutputDevices.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "TestRunner.h"

#include <catch2/catch_test_macros.hpp>
#define UE_MAINLOOP_PROJECT_STEPS 0
#include "MainLoopSteps.inl"

namespace UE::MainLoop
{

// Starts and stops the process, which can be done once, so this is the only test of its target.
TEST_CASE("MainLoop::Process::Config", "[MainLoop][Process]")
{
	FContext Context;
	{
		const FOutputDeviceError* BroadcastError = nullptr;
		const FDelegateHandle Handle = FCoreDelegates::OnOutputDevicesInit.AddLambda([&BroadcastError] { BroadcastError = GError; });

		FLoop Loop(Context);
		Loop.Add(GetProcessSteps());
		Loop.Add(GetCoreSteps());
		Loop.Require({ Steps::Config });
		REQUIRE(Loop.Init());
		FCoreDelegates::OnOutputDevicesInit.Remove(Handle);
		CHECK(BroadcastError == FPlatformOutputDevices::GetError());
		REQUIRE(GConfig != nullptr);
		CHECK(GConfig->IsReadyForUse());
		CHECK(FCoreDelegates::GetOnPakFileMounted2().IsBound());
	}
	CHECK(GConfig == nullptr);
	CHECK(!Context.IsExitRequested());
}

} // namespace UE::MainLoop

LLT_MAIN
