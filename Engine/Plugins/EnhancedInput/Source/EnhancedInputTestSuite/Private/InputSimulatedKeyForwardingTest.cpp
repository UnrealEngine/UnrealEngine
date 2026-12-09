// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputSimulatedKeyForwardingTest.h"

#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "InputTestFramework.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InputSimulatedKeyForwardingTest)

// Async input mirrors (PhysicsAsyncInput) receive device input through the platform input pump, but
// code-generated key input such as synthetic touch-button keys enters the authoritative player
// input directly and has to be handed over through IEnhancedPlayerInputAsyncMirror.

constexpr auto SimulatedKeyForwardingTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

namespace UE::Input::SimulatedKeyForwardingTest
{
	static bool HasReceived(const UInputTestAsyncMirrorPlayerInput& Mirror, const FKey& Key, const EInputEvent Event)
	{
		return Mirror.ReceivedKeyEvents.ContainsByPredicate(
			[&Key, Event](const UInputTestAsyncMirrorPlayerInput::FReceivedKeyEvent& Received)
			{
				return Received.Key == Key && Received.Event == Event;
			});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputSimulatedKeyForwardingTest, "Input.System.SimulatedKeyForwarding", SimulatedKeyForwardingTestFlags)

bool FInputSimulatedKeyForwardingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Input::SimulatedKeyForwardingTest;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	UEnhancedPlayerInput* SourcePlayerInput = Data.PlayerInput.Get();
	UInputTestAsyncMirrorPlayerInput* MirrorPlayerInput = NewObject<UInputTestAsyncMirrorPlayerInput>(World);
	IEnhancedPlayerInputAsyncMirror* Mirror = MirrorPlayerInput;

	AND(Mirror->StartForwardingSimulatedKeys(SourcePlayerInput));
	ON_SCOPE_EXIT
	{
		Mirror->StopForwardingSimulatedKeys(SourcePlayerInput);
	};

	// 1 - A simulated press and release through the player controller, the path synthetic touch keys
	//     take, are queued and only reach the mirror when the async evaluation applies them.
	WHEN(AKeyIsActuated(Data, EKeys::SpaceBar));
	AND(AKeyIsReleased(Data, EKeys::SpaceBar));
	TestTrue(TEXT("Nothing reaches the mirror before the queue is applied"), MirrorPlayerInput->ReceivedKeyEvents.IsEmpty());

	WHEN(Mirror->ApplySimulatedKeyEvents());
	TestEqual(TEXT("The press and release are both forwarded"), MirrorPlayerInput->ReceivedKeyEvents.Num(), 2);
	TestTrue(TEXT("The press is forwarded"), HasReceived(*MirrorPlayerInput, EKeys::SpaceBar, IE_Pressed));
	TestTrue(TEXT("The release is forwarded"), HasReceived(*MirrorPlayerInput, EKeys::SpaceBar, IE_Released));
	TestTrue(TEXT("Forwarded events stay flagged as simulated"), MirrorPlayerInput->ReceivedKeyEvents[0].bIsSimulated);
	MirrorPlayerInput->ReceivedKeyEvents.Reset();

	// 2 - Simulated analog input is forwarded.
	WHEN(AKeyIsActuated(Data, EKeys::Gamepad_LeftX, 0.5f));
	AND(Mirror->ApplySimulatedKeyEvents());
	TestTrue(TEXT("Simulated axis input is forwarded"), HasReceived(*MirrorPlayerInput, EKeys::Gamepad_LeftX, IE_Axis));
	MirrorPlayerInput->ReceivedKeyEvents.Reset();

	// 3 - Device events already reach the mirror through the pump, so forwarding them would double them.
	WHEN(SourcePlayerInput->InputKey(FInputKeyEventArgs(nullptr, INPUTDEVICEID_NONE, EKeys::Enter, IE_Pressed, 1.0f, false, 0u)));
	AND(Mirror->ApplySimulatedKeyEvents());
	TestTrue(TEXT("Device-sourced key events are not forwarded"), MirrorPlayerInput->ReceivedKeyEvents.IsEmpty());

	// 4 - A simulated release for a key whose press was not forwarded (what UPlayerInput synthesizes for
	//     every held key when it flushes) must not release a key a device holds in the mirror.
	WHEN(SourcePlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Enter, IE_Released, 0.0f)));
	AND(Mirror->ApplySimulatedKeyEvents());
	TestTrue(TEXT("A release without a forwarded press is not forwarded"), MirrorPlayerInput->ReceivedKeyEvents.IsEmpty());

	// 5 - Stopping discards anything still queued and ends forwarding.
	WHEN(AKeyIsActuated(Data, EKeys::SpaceBar));
	AND(Mirror->StopForwardingSimulatedKeys(SourcePlayerInput));
	AND(Mirror->ApplySimulatedKeyEvents());
	TestTrue(TEXT("Stopping discards queued events"), MirrorPlayerInput->ReceivedKeyEvents.IsEmpty());

	WHEN(AKeyIsReleased(Data, EKeys::SpaceBar));
	AND(AKeyIsActuated(Data, EKeys::SpaceBar));
	AND(Mirror->ApplySimulatedKeyEvents());
	TestTrue(TEXT("Nothing is forwarded after stopping"), MirrorPlayerInput->ReceivedKeyEvents.IsEmpty());

	return true;
}
