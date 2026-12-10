// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/InputComponent.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "Framework/Commands/InputChord.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputTestFramework.h"
#include "InputTestTypes.h"
#include "InputTriggers.h"
#include "Misc/AutomationTest.h"

#include <type_traits>

// Tests for UEnhancedInputComponent bindings: value bindings, removal, blocking, legacy key consumption and debug keys.

constexpr auto BindingExtTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;
constexpr auto BindingExtKnownBugTestFlags = BindingExtTestFlags | InputKnownBugTestFlags;

static UControllablePlayer& BindingExtTest_APlayerWithAction(FAutomationTestBase* Test, EInputActionValueType ValueType)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, ValueType));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	return Data;
}

template<class InputComponentClass>
static InputComponentClass* BindingExtTest_AnInputComponent(UControllablePlayer& Data, int32 Priority)
{
	InputComponentClass* Component = NewObject<InputComponentClass>(Data.Player);
	Component->Priority = Priority;
	Data.Player->PushInputComponent(Component);
	return Component;
}

/** Finds the action's value binding. Unlike BindActionValue, never creates one. */
static const FEnhancedInputActionValueBinding* BindingExtTest_FindValueBinding(const UEnhancedInputComponent& Component, const UInputAction* Action)
{
	for (const FEnhancedInputActionValueBinding& Binding : Component.GetAllActionValueBindings())
	{
		if (Binding.GetAction() == Action)
		{
			return &Binding;
		}
	}
	return nullptr;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingValueBindingTracksTest, "Input.Binding.ActionValueBindingTracksAndResets", BindingExtTestFlags)

bool FInputBindingValueBindingTracksTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Axis1D));
	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);

	const FEnhancedInputActionValueBinding& Binding = Data.InputComponent->BindActionValue(Action);
	const FEnhancedInputActionValueBinding& SecondBinding = Data.InputComponent->BindActionValue(Action);
	TestTrue(TEXT("Binding the same action twice returns the same binding"), &Binding == &SecondBinding);
	TestEqual(TEXT("One value binding"), Data.InputComponent->GetAllActionValueBindings().Num(), 1);

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The bound value follows the action"), Data.InputComponent->GetBoundActionValue(Action).Get<float>(), 1.f);

	WHEN(AnInputContextIsRemovedFromAPlayer(Data, TestContext));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	AND(InputIsTicked(Data));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The bound value resets once the action is unmapped"), Data.InputComponent->GetBoundActionValue(Action).Get<float>(), 0.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingUnbindInsideCallbackTest, "Input.Binding.UnbindInsideCallbackIsSafe", BindingExtTestFlags)

bool FInputBindingUnbindInsideCallbackTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Boolean));
	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	UEnhancedInputComponent* Component = Data.InputComponent.Get();
	if (!TestNotNull(TEXT("Input component"), Component) || !TestNotNull(TEXT("Action"), Action))
	{
		return false;
	}
	const int32 NumBindingsBefore = Component->GetActionEventBindings().Num();

	int32 SelfRemovingCount = 0;
	int32 OtherCount = 0;
	uint32 SelfRemovingHandle = 0;
	SelfRemovingHandle = Component->BindActionValueLambda(Action, ETriggerEvent::Triggered, [&SelfRemovingCount, &SelfRemovingHandle, Component](const FInputActionValue&)
	{
		++SelfRemovingCount;
		Component->RemoveBindingByHandle(SelfRemovingHandle);
	}).GetHandle();
	Component->BindActionValueLambda(Action, ETriggerEvent::Triggered, [&OtherCount](const FInputActionValue&)
	{
		++OtherCount;
	});

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The self removing binding fired once"), SelfRemovingCount, 1);
	TestEqual(TEXT("The other binding still fired in the same tick"), OtherCount, 1);
	TestEqual(TEXT("The self removing binding is gone"), Component->GetActionEventBindings().Num(), NumBindingsBefore + 1);

	WHEN(InputIsTicked(Data));
	TestEqual(TEXT("The removed binding does not fire again"), SelfRemovingCount, 1);
	TestEqual(TEXT("The other binding keeps firing"), OtherCount, 2);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingBlockInputTest, "Input.Binding.BlockInputStopsLowerComponents", BindingExtTestFlags)

bool FInputBindingBlockInputTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Boolean));
	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);

	UEnhancedInputComponent* BlockingComponent = BindingExtTest_AnInputComponent<UEnhancedInputComponent>(Data, 10);
	BlockingComponent->bBlockInput = true;
	UEnhancedInputComponent* LowerComponent = BindingExtTest_AnInputComponent<UEnhancedInputComponent>(Data, -10);

	int32 BlockingCount = 0;
	int32 LowerCount = 0;
	BlockingComponent->BindActionValueLambda(Action, ETriggerEvent::Triggered, [&BlockingCount](const FInputActionValue&) { ++BlockingCount; });
	LowerComponent->BindActionValueLambda(Action, ETriggerEvent::Triggered, [&LowerCount](const FInputActionValue&) { ++LowerCount; });

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The blocking component fires"), BlockingCount, 1);
	TestEqual(TEXT("Components below a blocking component do not fire"), LowerCount, 0);

	BlockingComponent->bBlockInput = false;
	WHEN(InputIsTicked(Data));
	TestEqual(TEXT("Unblocked, the lower component fires"), LowerCount, 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingConsumesLegacyKeyTest, "Input.Binding.ConsumingActionHidesLegacyKeyBinding", BindingExtTestFlags)

bool FInputBindingConsumesLegacyKeyTest::RunTest(const FString& Parameters)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));

	UInputAction* ConsumingAction =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	ConsumingAction->bConsumesActionAndAxisMappings = true;
	ConsumingAction->TriggerEventsThatConsumeLegacyKeys = static_cast<int32>(ETriggerEvent::Triggered);
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestKey2));

	// Legacy bindings below the player controller's Enhanced Input component.
	UInputComponent* LegacyComponent = BindingExtTest_AnInputComponent<UInputComponent>(Data, -10);
	UInputTestEventCounter* ConsumedKeyCounter = NewObject<UInputTestEventCounter>(Data.Player);
	UInputTestEventCounter* FreeKeyCounter = NewObject<UInputTestEventCounter>(Data.Player);
	LegacyComponent->BindKey(TestKey, IE_Pressed, ConsumedKeyCounter, &UInputTestEventCounter::OnLegacyKey);
	LegacyComponent->BindKey(TestKey2, IE_Pressed, FreeKeyCounter, &UInputTestEventCounter::OnLegacyKey);

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(AKeyIsActuated(Data, TestKey2));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	ANDALSO(PressingKeyTriggersAction(Data, TestAction2));
	TestEqual(TEXT("The consuming action hides its key from legacy bindings"), ConsumedKeyCounter->LegacyKeyCount, 0);
	TestEqual(TEXT("A non-consuming action leaves its key to legacy bindings"), FreeKeyCounter->LegacyKeyCount, 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingRemoveByHandleTest, "Input.Binding.RemoveBindingByHandleAcrossTypes", BindingExtTestFlags)

bool FInputBindingRemoveByHandleTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Boolean));
	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	UEnhancedInputComponent* Component = BindingExtTest_AnInputComponent<UEnhancedInputComponent>(Data, 5);

	const uint32 EventHandle = Component->BindActionValueLambda(Action, ETriggerEvent::Triggered, [](const FInputActionValue&) {}).GetHandle();
	const uint32 ValueHandle = Component->BindActionValue(Action).GetHandle();
	TestNotEqual(TEXT("Event and value bindings have different handles"), EventHandle, ValueHandle);

	TestTrue(TEXT("Removing the value binding succeeds"), Component->RemoveBindingByHandle(ValueHandle));
	TestFalse(TEXT("Removing it again fails"), Component->RemoveBindingByHandle(ValueHandle));
	TestEqual(TEXT("No value bindings remain"), Component->GetAllActionValueBindings().Num(), 0);
	TestEqual(TEXT("The event binding is untouched"), Component->GetActionEventBindings().Num(), 1);

	TestTrue(TEXT("Removing the event binding succeeds"), Component->RemoveBindingByHandle(EventHandle));
	TestFalse(TEXT("The component has no bindings left"), Component->HasBindings());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingValueBindingSurvivesMoreBindingsTest, "Input.Binding.ActionValueBindingSurvivesMoreBindings", BindingExtTestFlags)

bool FInputBindingValueBindingSurvivesMoreBindingsTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Axis1D));
	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);

	const FEnhancedInputActionValueBinding* const KeptBinding = &Data.InputComponent->BindActionValue(Action);
	const uint32 KeptHandle = KeptBinding->GetHandle();

	// Enough value bindings for other actions to grow the binding storage several times.
	constexpr int32 NumOtherActions = 64;
	for (int32 Index = 0; Index < NumOtherActions; ++Index)
	{
		Data.InputComponent->BindActionValue(NewObject<UInputAction>(Data.Player));
	}
	TestEqual(TEXT("Every action has its own value binding"), Data.InputComponent->GetAllActionValueBindings().Num(), NumOtherActions + 1);

	// Compare addresses before reading through KeptBinding, which dangles if the storage moved the binding.
	if (!TestTrue(TEXT("The action's value binding is still the kept binding"), BindingExtTest_FindValueBinding(*Data.InputComponent, Action) == KeptBinding))
	{
		return false;
	}
	TestEqual(TEXT("The kept binding keeps its handle"), KeptBinding->GetHandle(), KeptHandle);

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The kept binding follows the action"), KeptBinding->GetValue().Get<float>(), 1.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingValueBindingSurvivesRemovalTest, "Input.Binding.ActionValueBindingSurvivesRemovingAnother", BindingExtTestFlags)

bool FInputBindingValueBindingSurvivesRemovalTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Axis1D));
	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);

	// The removed binding comes before the kept one, so removing it would shift the kept one in contiguous storage.
	const uint32 RemovedHandle = Data.InputComponent->BindActionValue(NewObject<UInputAction>(Data.Player)).GetHandle();
	const FEnhancedInputActionValueBinding* const KeptBinding = &Data.InputComponent->BindActionValue(Action);
	const uint32 KeptHandle = KeptBinding->GetHandle();
	Data.InputComponent->BindActionValue(NewObject<UInputAction>(Data.Player));

	TestTrue(TEXT("Removing the earlier value binding succeeds"), Data.InputComponent->RemoveBindingByHandle(RemovedHandle));

	// Compare addresses before reading through KeptBinding, which dangles if the removal moved or deleted the binding.
	if (!TestTrue(TEXT("The action's value binding is still the kept binding"), BindingExtTest_FindValueBinding(*Data.InputComponent, Action) == KeptBinding))
	{
		return false;
	}
	TestEqual(TEXT("The kept binding keeps its handle"), KeptBinding->GetHandle(), KeptHandle);

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The kept binding follows the action"), KeptBinding->GetValue().Get<float>(), 1.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingDeprecatedValueBindingsGetterTest, "Input.Binding.DeprecatedGetActionValueBindingsReturnsCopies", BindingExtTestFlags)

bool FInputBindingDeprecatedValueBindingsGetterTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Axis1D));
	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);

	const FEnhancedInputActionValueBinding& Binding = Data.InputComponent->BindActionValue(Action);
	UInputAction* OtherAction = NewObject<UInputAction>(Data.Player);
	const uint32 OtherHandle = Data.InputComponent->BindActionValue(OtherAction).GetHandle();

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	static_assert(std::is_same_v<decltype(Data.InputComponent->GetActionValueBindings()), TArray<FEnhancedInputActionValueBinding>>,
		"GetActionValueBindings must return copies, not a reference to the bindings");
	const TArray<FEnhancedInputActionValueBinding> BindingCopies = Data.InputComponent->GetActionValueBindings();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	if (!TestEqual(TEXT("There is a copy of every value binding"), BindingCopies.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("The copy is not the binding itself"), &BindingCopies[0] != &Binding);
	TestTrue(TEXT("The copy has the binding's action"), BindingCopies[0].GetAction() == Action);
	TestEqual(TEXT("The copy has the binding's handle"), BindingCopies[0].GetHandle(), Binding.GetHandle());
	TestEqual(TEXT("The copy has the binding's value"), BindingCopies[0].GetValue().Get<float>(), 1.f);
	TestTrue(TEXT("The second copy has the other binding's action"), BindingCopies[1].GetAction() == OtherAction);
	TestEqual(TEXT("The second copy has the other binding's handle"), BindingCopies[1].GetHandle(), OtherHandle);

	TestTrue(TEXT("A copy can remove its binding"), Data.InputComponent->RemoveBinding(BindingCopies[1]));
	if (TestEqual(TEXT("One binding remains"), Data.InputComponent->GetAllActionValueBindings().Num(), 1))
	{
		TestTrue(TEXT("The binding that remains is the first one"), &Data.InputComponent->GetAllActionValueBindings()[0] == &Binding);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingClearForObjectTest,"Input.Binding.ClearBindingsForObjectRemovesOnlyThatObject", BindingExtTestFlags)

bool FInputBindingClearForObjectTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Boolean));
	UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	UEnhancedInputComponent* Component = BindingExtTest_AnInputComponent<UEnhancedInputComponent>(Data, 5);

	UInputTestEventCounter* ClearedOwner = NewObject<UInputTestEventCounter>(Data.Player);
	UInputTestEventCounter* KeptOwner = NewObject<UInputTestEventCounter>(Data.Player);
	Component->BindAction(Action, ETriggerEvent::Triggered, ClearedOwner, &UInputTestEventCounter::OnLegacyKey);
	Component->BindAction(Action, ETriggerEvent::Started, ClearedOwner, &UInputTestEventCounter::OnLegacyKey);
	Component->BindAction(Action, ETriggerEvent::Triggered, KeptOwner, &UInputTestEventCounter::OnLegacyKey);

	WHEN(Component->ClearBindingsForObject(ClearedOwner));
	TestEqual(TEXT("Only the other object's binding remains"), Component->GetActionEventBindings().Num(), 1);

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The cleared object is not called"), ClearedOwner->LegacyKeyCount, 0);
	TestEqual(TEXT("The other object is still called"), KeptOwner->LegacyKeyCount, 1);

	return true;
}

#if DEV_ONLY_KEY_BINDINGS_AVAILABLE

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputBindingClearForObjectDebugKeysTest, "Input.Binding.ClearBindingsForObjectRemovesDebugKeys", BindingExtKnownBugTestFlags)

bool FInputBindingClearForObjectDebugKeysTest::RunTest(const FString& Parameters)
{
	// Known bug: ClearBindingsForObject only removes action event bindings. Debug key bindings to the same object stay.
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Boolean));
	UEnhancedInputComponent* Component = BindingExtTest_AnInputComponent<UEnhancedInputComponent>(Data, 5);

	UInputTestEventCounter* Owner = NewObject<UInputTestEventCounter>(Data.Player);
	Component->BindDebugKey(FInputChord(EKeys::J), IE_Pressed, Owner, &UInputTestEventCounter::OnDebugKey);

	WHEN(Component->ClearBindingsForObject(Owner));
	TestEqual(TEXT("The object's debug key binding is removed"), Component->GetDebugKeyBindings().Num(), 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDebugKeysExactChordTest, "Input.DebugKeys.ExactChordOnly", BindingExtTestFlags)

bool FInputDebugKeysExactChordTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Boolean));

	UInputTestEventCounter* PlainCounter = NewObject<UInputTestEventCounter>(Data.Player);
	UInputTestEventCounter* CtrlCounter = NewObject<UInputTestEventCounter>(Data.Player);
	Data.InputComponent->BindDebugKey(FInputChord(EKeys::J), IE_Pressed, PlainCounter, &UInputTestEventCounter::OnDebugKey);
	Data.InputComponent->BindDebugKey(FInputChord(EKeys::J, false, true, false, false), IE_Pressed, CtrlCounter, &UInputTestEventCounter::OnDebugKey);

	WHEN(AKeyIsActuated(Data, EKeys::J));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("J fires the plain binding"), PlainCounter->DebugKeyCount, 1);
	TestEqual(TEXT("J does not fire the Ctrl+J binding"), CtrlCounter->DebugKeyCount, 0);

	// FInputChord::bCtrl is satisfied by the Command key on Mac (see UPlayerInput::IsCtrlPressed).
#if PLATFORM_MAC
	const FKey CtrlChordKey = EKeys::LeftCommand;
#else
	const FKey CtrlChordKey = EKeys::LeftControl;
#endif

	WHEN(AKeyIsReleased(Data, EKeys::J));
	AND(InputIsTicked(Data));
	AND(AKeyIsActuated(Data, CtrlChordKey));
	AND(InputIsTicked(Data));
	AND(AKeyIsActuated(Data, EKeys::J));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("Ctrl+J fires the Ctrl+J binding"), CtrlCounter->DebugKeyCount, 1);
	TestEqual(TEXT("Ctrl+J does not fire the plain binding"), PlainCounter->DebugKeyCount, 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDebugKeysPausedTest, "Input.DebugKeys.PausedRespectsExecuteWhenPaused", BindingExtTestFlags)

bool FInputDebugKeysPausedTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(BindingExtTest_APlayerWithAction(this, EInputActionValueType::Boolean));

	UInputTestEventCounter* PausedCounter = NewObject<UInputTestEventCounter>(Data.Player);
	UInputTestEventCounter* UnpausedCounter = NewObject<UInputTestEventCounter>(Data.Player);
	Data.InputComponent->BindDebugKey(FInputChord(EKeys::J), IE_Pressed, PausedCounter, &UInputTestEventCounter::OnDebugKey, true);
	Data.InputComponent->BindDebugKey(FInputChord(EKeys::K), IE_Pressed, UnpausedCounter, &UInputTestEventCounter::OnDebugKey, false);

	// A zero delta is a paused tick.
	WHEN(AKeyIsActuated(Data, EKeys::J));
	AND(AKeyIsActuated(Data, EKeys::K));
	AND(InputIsTicked(Data, 0.f));
	TestEqual(TEXT("bExecuteWhenPaused fires while paused"), PausedCounter->DebugKeyCount, 1);
	TestEqual(TEXT("Other debug keys do not fire while paused"), UnpausedCounter->DebugKeyCount, 0);

	return true;
}

#endif // DEV_ONLY_KEY_BINDINGS_AVAILABLE
