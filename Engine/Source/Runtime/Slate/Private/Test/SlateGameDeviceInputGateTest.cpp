// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER && PLATFORM_DESKTOP

#include "CoreGlobals.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Slate::Test::GameDeviceInputGate
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::ProgramContext | EAutomationTestFlags::LowPriority | EAutomationTestFlags::EngineFilter;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlateGameDeviceInputGateTest, "Slate.Input.GameDeviceInputGate.FollowsPoll", TestFlags)

	bool FSlateGameDeviceInputGateTest::RunTest(const FString& Parameters)
	{
		if (!FSlateApplication::IsInitialized())
		{
			AddInfo(TEXT("Skipped: needs an initialized FSlateApplication."));
			return true;
		}

		FSlateApplication& SlateApplication = FSlateApplication::Get();
		if (SlateApplication.GetActiveModalWindow().IsValid())
		{
			AddInfo(TEXT("Skipped: a modal window is open."));
			return true;
		}

		// The focus rule depends on the desktop, so the test sets it to off.
		IConsoleVariable* RequireFocus = IConsoleManager::Get().FindConsoleVariable(TEXT("Slate.RequireFocusForGamepadInput"));
		if (!TestNotNull(TEXT("Slate.RequireFocusForGamepadInput is registered"), RequireFocus))
		{
			return false;
		}
		const bool bRequireFocusBefore = RequireFocus->GetBool();
		RequireFocus->Set(false, ECVF_SetByCode);
		ON_SCOPE_EXIT
		{
			RequireFocus->Set(bRequireFocusBefore, ECVF_SetByCode);
			// The last poll of the test gives the published value its correct state.
			SlateApplication.PollGameDeviceState();
		};

		SlateApplication.PollGameDeviceState();
		TestTrue(TEXT("The gate is open after a poll with no blocker"), FSlateApplication::IsGameDeviceInputAllowed_AnyThread());

#if WITH_EDITOR
		{
			TGuardValue<bool> DebuggingGuard(GIntraFrameDebuggingGameThread, true);
			SlateApplication.PollGameDeviceState();
			TestFalse(TEXT("The gate is closed while the Blueprint debugger holds the game thread"), FSlateApplication::IsGameDeviceInputAllowed_AnyThread());
		}

		SlateApplication.PollGameDeviceState();
		TestTrue(TEXT("The gate opens again on the next poll"), FSlateApplication::IsGameDeviceInputAllowed_AnyThread());
#endif // WITH_EDITOR

		return true;
	}
}

#endif // WITH_AUTOMATION_WORKER && PLATFORM_DESKTOP
