// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/GameEngine.h"
#include "Misc/AutomationTest.h"
#include "RHIGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGPUCrashHandlerTest,
	"System.Engine.GPUCrashHandler",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FGPUCrashHandlerTest::RunTest(const FString& Parameters)
{
	// Without the handler, a GPU crash is reported without the screenshot of the game window.
	if (!TestTrue(TEXT("The engine handles GPU crashes"), GRHIGlobals.OnGPUCrash != nullptr))
	{
		return false;
	}

	// Only a game engine has a game window to capture, any other engine must ignore the crash.
	if (!Cast<UGameEngine>(GEngine))
	{
		GRHIGlobals.NotifyGPUCrash();
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
