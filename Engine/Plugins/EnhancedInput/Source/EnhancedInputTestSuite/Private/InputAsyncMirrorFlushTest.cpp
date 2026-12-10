// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if ALLOW_CONSOLE

#include "Engine/World.h"
#include "EnhancedPlayerInput.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "InputSimulatedKeyForwardingTest.h"
#include "InputTestFramework.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// The input a player input took in since its last evaluation is still waiting to be applied when a flush runs.
// An async input mirror takes its flush in band with the device input queued for it, and the game-thread
// player input can take in a sample in the same frame before the console key. While gameplay input is blocked
// (the developer console is open), the flush has to drop that input: no later event replaces it, and a trigger
// or a button would stay active until the block ends.

constexpr auto FlushDropsQueuedInputTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputFlushDropsQueuedInputTest, "Input.System.FlushDropsQueuedInputWhileGameplayInputBlocked", FlushDropsQueuedInputTestFlags)

bool FInputFlushDropsQueuedInputTest::RunTest(const FString& Parameters)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	UInputTestAsyncMirrorPlayerInput* MirrorPlayerInput = NewObject<UInputTestAsyncMirrorPlayerInput>(Data.Player);
	const TArray<UInputComponent*> EmptyStack;
	const float DeltaTime = 1.0f / 60.0f;

	// 1 - Control: device input that no flush follows is applied by the next evaluation.
	WHEN(MirrorPlayerInput->InputKey(FInputKeyEventArgs(nullptr, INPUTDEVICEID_NONE, EKeys::Gamepad_RightTriggerAxis, IE_Axis, 1.0f, false, 0u)));
	AND(MirrorPlayerInput->InputKey(FInputKeyEventArgs(nullptr, INPUTDEVICEID_NONE, EKeys::Gamepad_FaceButton_Bottom, IE_Pressed, 1.0f, false, 0u)));
	AND(MirrorPlayerInput->ProcessInputStack(EmptyStack, DeltaTime, false));
	TestEqual(TEXT("The trigger value is applied"), MirrorPlayerInput->GetRawKeyValue(EKeys::Gamepad_RightTriggerAxis), 1.0f);
	TestTrue(TEXT("The button press is applied"), MirrorPlayerInput->IsPressed(EKeys::Gamepad_FaceButton_Bottom));

	// 2 - A flush clears what is held.
	WHEN(MirrorPlayerInput->FlushPressedKeys());
	AND(MirrorPlayerInput->ProcessInputStack(EmptyStack, DeltaTime, false));
	TestEqual(TEXT("The flush zeroes the trigger"), MirrorPlayerInput->GetRawKeyValue(EKeys::Gamepad_RightTriggerAxis), 0.0f);
	TestFalse(TEXT("The flush releases the button"), MirrorPlayerInput->IsPressed(EKeys::Gamepad_FaceButton_Bottom));

	// 3 - With no gameplay input block, input taken in ahead of a flush is still applied after it. A later
	//     event replaces it, and the flush is replayed once per channel, so it must not drop newer input.
	WHEN(MirrorPlayerInput->InputKey(FInputKeyEventArgs(nullptr, INPUTDEVICEID_NONE, EKeys::Gamepad_RightTriggerAxis, IE_Axis, 1.0f, false, 0u)));
	AND(MirrorPlayerInput->FlushPressedKeys());
	AND(MirrorPlayerInput->ProcessInputStack(EmptyStack, DeltaTime, false));
	TestEqual(TEXT("Without a block the queued trigger is applied"), MirrorPlayerInput->GetRawKeyValue(EKeys::Gamepad_RightTriggerAxis), 1.0f);
	WHEN(MirrorPlayerInput->FlushPressedKeys());
	AND(MirrorPlayerInput->ProcessInputStack(EmptyStack, DeltaTime, false));

	// 4 - While gameplay input is blocked, input taken in ahead of the flush is dropped by the flush.
	FGenericPlatformInputPump::Get().AddGameplayInputBlock();
	ON_SCOPE_EXIT
	{
		FGenericPlatformInputPump::Get().RemoveGameplayInputBlock();
	};

	WHEN(MirrorPlayerInput->InputKey(FInputKeyEventArgs(nullptr, INPUTDEVICEID_NONE, EKeys::Gamepad_RightTriggerAxis, IE_Axis, 1.0f, false, 0u)));
	AND(MirrorPlayerInput->InputKey(FInputKeyEventArgs(nullptr, INPUTDEVICEID_NONE, EKeys::Gamepad_FaceButton_Bottom, IE_Pressed, 1.0f, false, 0u)));
	AND(MirrorPlayerInput->FlushPressedKeys());
	AND(MirrorPlayerInput->ProcessInputStack(EmptyStack, DeltaTime, false));
	TestEqual(TEXT("The trigger queued ahead of the flush is not applied"), MirrorPlayerInput->GetRawKeyValue(EKeys::Gamepad_RightTriggerAxis), 0.0f);
	TestFalse(TEXT("The button queued ahead of the flush is not applied"), MirrorPlayerInput->IsPressed(EKeys::Gamepad_FaceButton_Bottom));

	// 5 - With no further events (the pump blocks them), the next evaluations stay clear.
	WHEN(MirrorPlayerInput->ProcessInputStack(EmptyStack, DeltaTime, false));
	TestEqual(TEXT("The trigger stays at zero"), MirrorPlayerInput->GetRawKeyValue(EKeys::Gamepad_RightTriggerAxis), 0.0f);
	TestFalse(TEXT("The button stays released"), MirrorPlayerInput->IsPressed(EKeys::Gamepad_FaceButton_Bottom));

	// 6 - The game-thread player input drops its queued input in the same way.
	UEnhancedPlayerInput* PlayerInput = Data.PlayerInput.Get();
	WHEN(PlayerInput->InputKey(FInputKeyEventArgs(nullptr, INPUTDEVICEID_NONE, EKeys::Gamepad_RightTriggerAxis, IE_Axis, 1.0f, false, 0u)));
	AND(PlayerInput->FlushPressedKeys());
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The game-thread trigger queued ahead of the flush is not applied"), PlayerInput->GetRawKeyValue(EKeys::Gamepad_RightTriggerAxis), 0.0f);

	// 7 - Input that arrives after the flush works as before.
	WHEN(MirrorPlayerInput->InputKey(FInputKeyEventArgs(nullptr, INPUTDEVICEID_NONE, EKeys::Gamepad_RightTriggerAxis, IE_Axis, 0.5f, false, 0u)));
	AND(MirrorPlayerInput->ProcessInputStack(EmptyStack, DeltaTime, false));
	TestEqual(TEXT("Input after the flush is applied"), MirrorPlayerInput->GetRawKeyValue(EKeys::Gamepad_RightTriggerAxis), 0.5f);

	return true;
}

#endif // ALLOW_CONSOLE
