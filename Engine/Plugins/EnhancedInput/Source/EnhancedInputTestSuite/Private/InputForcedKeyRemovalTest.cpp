// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "InputTestFramework.h"
#include "Misc/AutomationTest.h"

// Regression coverage for UE-314968: stopping a forced key injection (console Input.-key) must
// return the simulated value for that key to zero, not drive an analog axis in the opposite
// direction.
//
// Root cause being guarded: IEnhancedInputSubsystemInterface::RemoveForcedInput used to inject the
// NEGATION of the last injected value for analog keys (-LastInjectedValue), assuming the release
// needed to "cancel" the injection as a delta. UPlayerInput::InputKey's analog branch instead
// accumulates the raw amount (RawValueAccumulator.X += AmountDepressed) and derives event edges
// from the value alone, so the negated amount is sampled as a real negative axis value and - with
// no further samples arriving once injection stops - the axis then stays negative, walking the
// character in the opposite direction indefinitely. The fix injects zero (a clean release edge),
// gated by CVar EnhancedInput.InjectZeroValueOnForcedKeyRemoval (default true).
//
// This test drives the PRODUCTION ApplyForcedInput/TickForcedInput/RemoveForcedInput flow through
// FInputTestHelper (a friend of the subsystem interface). The mock player controller has no
// ULocalPlayer, which also exercises RemoveForcedInput's owning-controller platform-user fallback
// (the pre-fix code dereferenced GetOwningLocalPlayer() unconditionally and would crash here).

constexpr auto ForcedKeyRemovalTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputForcedKeyRemovalTest, "Input.System.ForcedKeyRemoval", ForcedKeyRemovalTestFlags)

bool FInputForcedKeyRemovalTest::RunTest(const FString& Parameters)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	// The ticket's repro key: the paired 2D gamepad stick, mapped to an Axis2D action. Forced
	// injection splits the paired key into Gamepad_LeftX/Y events, exactly like Input.+Gamepad_Left2D.
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	GIVEN(AnInputAction(Data, TestAction, EInputActionValueType::Axis2D));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::Gamepad_Left2D));

	const FInputActionValue ForcedValue = FInputActionValue(FVector2D(1.0f, 0.0f));

	// 1 - Steady state while "Input.+Gamepad_Left2D" is active: the forced key is injected every
	//     tick and the action reads +1 on X.
	WHEN(FInputTestHelper::ApplyForcedInput(Data, EKeys::Gamepad_Left2D, ForcedValue));
	AND(FInputTestHelper::TickForcedInput(Data));
	AND(InputIsTicked(Data));
	/*THEN*/ TestEqual(TEXT("Forced key drives the axis positive on the first frame"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<FVector2D>().X, 1.0);

	WHEN(FInputTestHelper::TickForcedInput(Data));
	AND(InputIsTicked(Data));
	/*THEN*/ TestEqual(TEXT("Forced key keeps the axis positive while held"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<FVector2D>().X, 1.0);

	// 2 - "Input.-Gamepad_Left2D" with the fix (CVar default true): removal injects a zero-valued
	//     release edge, the axis settles to zero and the forced key stops ticking. This is the core
	//     regression assertion - the legacy negated injection would read -1 here.
	WHEN(FInputTestHelper::RemoveForcedInput(Data, EKeys::Gamepad_Left2D));
	AND(InputIsTicked(Data));
	/*THEN*/ TestEqual(TEXT("Removing the forced key returns the axis to zero (UE-314968)"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<FVector2D>().X, 0.0);

	WHEN(InputIsTicked(Data));
	/*THEN*/ TestEqual(TEXT("Axis stays at zero after removal"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<FVector2D>().X, 0.0);

	// 3 - Re-forcing after removal works (add/remove cycle).
	WHEN(FInputTestHelper::ApplyForcedInput(Data, EKeys::Gamepad_Left2D, ForcedValue));
	AND(FInputTestHelper::TickForcedInput(Data));
	AND(InputIsTicked(Data));
	/*THEN*/ TestEqual(TEXT("Re-applied forced key drives the axis positive again"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<FVector2D>().X, 1.0);

	// 4 - Legacy behavior behind the CVar (false): removal injects -LastInjectedValue, which the
	//     analog accumulator samples as a real negative value - the "opposite direction" symptom of
	//     UE-314968. This pins the behavioral difference the CVar gates.
	IConsoleVariable* InjectZeroCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EnhancedInput.InjectZeroValueOnForcedKeyRemoval"));
	if (TestNotNull(TEXT("EnhancedInput.InjectZeroValueOnForcedKeyRemoval CVar exists"), InjectZeroCVar))
	{
		const bool bOriginalCVarValue = InjectZeroCVar->GetBool();
		InjectZeroCVar->Set(false, ECVF_SetByCode);

		WHEN(FInputTestHelper::RemoveForcedInput(Data, EKeys::Gamepad_Left2D));
		AND(InputIsTicked(Data));
		/*THEN*/ TestEqual(TEXT("Legacy negated removal drives the axis negative (the UE-314968 symptom)"), FInputTestHelper::GetActionData(Data, TestAction).GetValue().Get<FVector2D>().X, -1.0);

		InjectZeroCVar->Set(bOriginalCVarValue, ECVF_SetByCode);
	}

	// 5 - Digital keys: removal always injects zero (unchanged by the fix or the CVar) and produces
	//     a clean release.
	GIVEN(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestKey));

	WHEN(FInputTestHelper::ApplyForcedInput(Data, TestKey, FInputActionValue(1.0f)));
	AND(FInputTestHelper::TickForcedInput(Data));
	AND(InputIsTicked(Data));
	/*THEN*/ TestTrue(TEXT("Forced digital key actuates the boolean action"), FInputTestHelper::GetActionData(Data, TestAction2).GetValue().Get<bool>());

	WHEN(FInputTestHelper::RemoveForcedInput(Data, TestKey));
	AND(InputIsTicked(Data));
	/*THEN*/ TestFalse(TEXT("Removing the forced digital key releases the boolean action"), FInputTestHelper::GetActionData(Data, TestAction2).GetValue().Get<bool>());

	WHEN(InputIsTicked(Data));
	/*THEN*/ TestFalse(TEXT("Boolean action stays released after removal"), FInputTestHelper::GetActionData(Data, TestAction2).GetValue().Get<bool>());

	return true;
}
