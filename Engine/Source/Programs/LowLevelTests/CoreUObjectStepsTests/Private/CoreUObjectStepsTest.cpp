// Copyright Epic Games, Inc. All Rights Reserved.

#define UE_ENGINELOOP_COREUOBJECT_STEPS 1
#define UE_ENGINELOOP_APPLICATION_STEPS 1
#include "EngineLoopSteps.inl"

#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectBase.h"
#include "TestRunner.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::EngineLoop
{

// Starts and stops the process, which can be done once, so this is the only test of its target.
TEST_CASE("EngineLoop::Process::UObjectRegistration", "[EngineLoop][Process]")
{
	FContext Context;
	{
		const FOutputDeviceError* BroadcastError = nullptr;
		const FFeedbackContext* BroadcastWarn = nullptr;
		const FDelegateHandle Handle = FCoreDelegates::OnOutputDevicesInit.AddLambda([&]
		{
			BroadcastError = GError;
			BroadcastWarn = GWarn;
		});

		FLoop Loop(Context);
		Loop.Add(GetProcessSteps());
		Loop.Add(GetCoreSteps());
		Loop.Add(GetCoreUObjectSteps());
		Loop.Add(GetApplicationSteps());
		Loop.Require({ Steps::UObjectRegistration, Steps::Application });
		REQUIRE(Loop.Init());
		FCoreDelegates::OnOutputDevicesInit.Remove(Handle);
		CHECK(BroadcastError == FPlatformApplicationMisc::GetErrorOutputDevice());
		CHECK(BroadcastWarn == FPlatformApplicationMisc::GetFeedbackContext());
		CHECK(GError == BroadcastError);
		CHECK(GWarn == BroadcastWarn);
		CHECK(GConfig != nullptr);
		CHECK(UObjectInitialized());
		CHECK(!GUObjectArray.IsOpenForDisregardForGC());
		CHECK(UObject::StaticClass()->GetDefaultObject() != nullptr);
	}
	CHECK(GConfig == nullptr);
	CHECK(!Context.IsExitRequested());
}

} // namespace UE::EngineLoop

LLT_MAIN
