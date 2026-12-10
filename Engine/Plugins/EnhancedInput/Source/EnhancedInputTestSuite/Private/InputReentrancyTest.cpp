// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/InputComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputKeyEventArgs.h"
#include "InputTestFramework.h"
#include "KeyState.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

// Input delegates run game code in the middle of input evaluation. These tests cover delegates that add key states to
// the player input being evaluated.

constexpr auto ReentrancyTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

namespace UE::Input::ReentrancyTest
{
	/** Enough new key states to make the key state map reallocate. */
	constexpr int32 NumKeyStatesToAdd = 64;

	static UPlayerInput* ALegacyPlayerInput(UWorld* World, UInputComponent*& OutInputComponent)
	{
		APlayerController* Controller = NewObject<APlayerController>(World->GetCurrentLevel());
		OutInputComponent = NewObject<UInputComponent>(Controller);
		return NewObject<UPlayerInput>(Controller);
	}

	static void PressKey(UPlayerInput* PlayerInput, const FKey& Key)
	{
		PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.0f));
	}

	static void ReleaseKey(UPlayerInput* PlayerInput, const FKey& Key)
	{
		PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.0f));
	}

	static void ProcessInput(UPlayerInput* PlayerInput, const TArray<UInputComponent*>& InputStack)
	{
		PlayerInput->ProcessInputStack(InputStack, 1.f / 60.f, /*bGamePaused*/ false);
	}

	template<typename LambdaType>
	static void BindKeyPress(UInputComponent* InputComponent, const FKey& Key, LambdaType&& Lambda)
	{
		FInputKeyBinding Binding(FInputChord(Key), IE_Pressed);
		Binding.bConsumeInput = false;
		Binding.KeyDelegate.GetDelegateForManualSet().BindLambda(Forward<LambdaType>(Lambda));
		InputComponent->KeyBindings.Emplace(MoveTemp(Binding));
	}

	static TSharedRef<int32> CountKeyPresses(UInputComponent* InputComponent, const FKey& Key)
	{
		TSharedRef<int32> Count = MakeShared<int32>(0);
		BindKeyPress(InputComponent, Key, [Count]()
		{
			++*Count;
		});
		return Count;
	}

	/** Presses keys that the player input has no state for yet. Returns how many key states that added. */
	static int32 PressKeysWithoutState(UPlayerInput* PlayerInput)
	{
		TArray<FKey> AllKeys;
		EKeys::GetAllKeys(AllKeys);

		int32 NumAdded = 0;
		for (const FKey& Key : AllKeys)
		{
			if (NumAdded == NumKeyStatesToAdd)
			{
				break;
			}
			if (!Key.IsDigital() || Key.IsButtonAxis() || Key.IsTouch() || Key.IsGesture() || Key.IsModifierKey() || Key == EKeys::AnyKey || PlayerInput->GetKeyState(Key))
			{
				continue;
			}
#if !UE_BUILD_SHIPPING
			// Pressing a key with an exec binding runs its console command.
			if (!PlayerInput->GetBind(Key).IsEmpty())
			{
				continue;
			}
#endif
			PressKey(PlayerInput, Key);
			++NumAdded;
		}
		return NumAdded;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputReentrancyLegacyDelegateAddsKeyStatesTest, "Input.Reentrancy.LegacyDelegateAddsKeyStates", ReentrancyTestFlags)

bool FInputReentrancyLegacyDelegateAddsKeyStatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Input::ReentrancyTest;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	// The bottom component must be evaluated after the delegate of the top component has run.
	FScopedInputConsoleVariable DelegateOrderCVar(TEXT("Input.bMaintainLegacyDelegateExecutionOrder"), 0);

	UInputComponent* TopComponent = nullptr;
	UPlayerInput* PlayerInput = ALegacyPlayerInput(World, TopComponent);
	UInputComponent* BottomComponent = NewObject<UInputComponent>(PlayerInput->GetOuter());

	// The top component adds the key states. The bottom component and the end of the processing then use the state
	// of the pressed key.
	TSharedRef<bool> bAddKeyStates = MakeShared<bool>(false);
	TSharedRef<int32> NumAdded = MakeShared<int32>(0);
	TWeakObjectPtr<UPlayerInput> WeakPlayerInput(PlayerInput);
	BindKeyPress(TopComponent, TestKey, [bAddKeyStates, NumAdded, WeakPlayerInput]()
	{
		if (*bAddKeyStates && WeakPlayerInput.IsValid())
		{
			*NumAdded += PressKeysWithoutState(WeakPlayerInput.Get());
		}
	});
	TSharedRef<int32> BottomPresses = CountKeyPresses(BottomComponent, TestKey);

	WHEN(PressKey(PlayerInput, TestKey));
	AND(ProcessInput(PlayerInput, { BottomComponent, TopComponent }));

	// A key that is pressed again while it was down gets its modifier snapshot after the delegates have run.
	*bAddKeyStates = true;
	WHEN(ReleaseKey(PlayerInput, TestKey));
	AND(PressKey(PlayerInput, EKeys::LeftShift));
	AND(PressKey(PlayerInput, TestKey));
	AND(ProcessInput(PlayerInput, { BottomComponent, TopComponent }));

	TestEqual(TEXT("The delegate added the key states"), *NumAdded, NumKeyStatesToAdd);
	TestEqual(TEXT("The bottom component saw both presses"), *BottomPresses, 2);
	TestTrue(TEXT("The key is down"), PlayerInput->IsPressed(TestKey));
	const FKeyState* const KeyState = PlayerInput->GetKeyState(TestKey);
	TestTrue(TEXT("The second press recorded that Shift was down"), KeyState && KeyState->bShiftPressedAtLastPressEvent);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputReentrancyEnhancedInputDelegateAddsKeyStatesTest, "Input.Reentrancy.EnhancedInputDelegateAddsKeyStates", ReentrancyTestFlags)

bool FInputReentrancyEnhancedInputDelegateAddsKeyStatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Input::ReentrancyTest;

	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	// The legacy bindings of a component are evaluated after its Enhanced Input delegates, so after the key states
	// have been added.
	TSharedRef<bool> bAddKeyStates = MakeShared<bool>(false);
	TSharedRef<int32> NumAdded = MakeShared<int32>(0);
	TWeakObjectPtr<UEnhancedPlayerInput> WeakPlayerInput(Data.PlayerInput.Get());
	Data.InputComponent->BindActionInstanceLambda(FInputTestHelper::FindAction(Data, TestAction), ETriggerEvent::Triggered,
		[bAddKeyStates, NumAdded, WeakPlayerInput](const FInputActionInstance&)
		{
			if (*bAddKeyStates && WeakPlayerInput.IsValid())
			{
				*NumAdded += PressKeysWithoutState(WeakPlayerInput.Get());
			}
		});
	TSharedRef<int32> LegacyPresses = CountKeyPresses(Data.InputComponent.Get(), TestKey);

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));

	// A key that is pressed again while it was down gets its modifier snapshot after the delegates have run.
	*bAddKeyStates = true;
	WHEN(AKeyIsReleased(Data, TestKey));
	AND(AKeyIsActuated(Data, EKeys::LeftShift));
	AND(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));

	TestEqual(TEXT("The delegate added the key states"), *NumAdded, NumKeyStatesToAdd);
	TestEqual(TEXT("The legacy key binding saw both presses"), *LegacyPresses, 2);
	TestTrue(TEXT("The key is down"), Data.PlayerInput->IsPressed(TestKey));
	const FKeyState* const KeyState = Data.PlayerInput->GetKeyState(TestKey);
	TestTrue(TEXT("The second press recorded that Shift was down"), KeyState && KeyState->bShiftPressedAtLastPressEvent);

	return true;
}
