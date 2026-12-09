// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/IConsoleManager.h"
#include "InputMappingContext.h"
#include "InputTestFramework.h"
#include "Misc/AutomationTest.h"
#include "PlayerMappableKeySettings.h"
#include "UserSettings/EnhancedInputUserSettings.h"
#include "Algo/Count.h"

// Tests focused Player Remappable Keys

namespace UE::Input
{
	static FKey TestKeyA = EKeys::A;
	static FKey TestKeyB = EKeys::B;
	static FKey TestKeyC = EKeys::C;

	static FKey TestKeyQ = EKeys::Q;
	static FKey TestKeyX = EKeys::X;
	static FKey TestKeyY = EKeys::Y;
	static FKey TestKeyZ = EKeys::Z;
	
	static FName TestContext_2 = TEXT("TestContext_2");
}

#define REMAPPABLEKEY_SUBTEST(DESC) \
	for(FString ScopedSubTestDescription = TEXT(DESC);ScopedSubTestDescription.Len();ScopedSubTestDescription = "")	// Bodge to create a scoped test description. Usage: REMAPPABLEKEY_SUBTEST("My Test Description") { TestCode... TriggerStateIs(ETriggerState::Triggered); }

constexpr auto BasicPlayerMappableKeysTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

UControllablePlayer& ABasicPlayerMappableKeysTest(FAutomationTestBase* Test)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	Test->TestNotNull("Mocked User Settings", Settings);

	return Data;
}

// Provides a test player with a single input action (TestAction) added to it mapped to X
UControllablePlayer& APlayerMappableKeysTest_WithAction(FAutomationTestBase* Test, const FKey& DefaultKeyMapping = UE::Input::TestKeyX)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	Test->TestNotNull("Mocked User Settings", Settings);

	// Test context
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	
	TObjectPtr<UInputMappingContext>* IMC = Data.InputContext.Find(TestContext);
	Test->TestNotNull("Mock Mapping Context", IMC);

	// Add a simple mapping from test action to the given default key
	UInputAction* Action1 =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Axis2D));

	Test->TestNotNull("Mock Input Action", Action1);

	// Test mapping to X
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, DefaultKeyMapping));
	
	const bool bRes = Settings->RegisterInputMappingContext(*IMC);
	Test->TestTrue("Registered Mock IMC", bRes);

	return Data;
}

struct FMockKeyMappingData
{
	FName ActionName;
	FName ContextName;
	FKey DefaultKey;
	EInputActionValueType ValueType;
	EPlayerMappableKeySlot ExpectedSlot;
	FName HardwareDeviceId;
};


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRegisterIMCTest, "Input.PlayerMappableKeys.Registration", BasicPlayerMappableKeysTestFlags)
bool FRegisterIMCTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(ABasicPlayerMappableKeysTest(this));

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);

	static const TArray<FMockKeyMappingData> IMC_Mappings =
	{
		// TestContext
		{ TestAction,  TestContext,  UE::Input::TestKeyX, EInputActionValueType::Axis1D, EPlayerMappableKeySlot::First },
		{ TestAction2, TestContext,  UE::Input::TestKeyY, EInputActionValueType::Axis2D, EPlayerMappableKeySlot::First },
		{ TestAction3, TestContext,  UE::Input::TestKeyZ, EInputActionValueType::Axis3D, EPlayerMappableKeySlot::First },
		{ TestAction3, TestContext,  UE::Input::TestKeyQ, EInputActionValueType::Axis3D, EPlayerMappableKeySlot::Second },

		// UE::Input::TestContext_2
		{ TestAction4, UE::Input::TestContext_2,  UE::Input::TestKeyA, EInputActionValueType::Axis1D, EPlayerMappableKeySlot::First },
		{ TestAction5, UE::Input::TestContext_2,  UE::Input::TestKeyB, EInputActionValueType::Axis2D, EPlayerMappableKeySlot::First },
		{ TestAction6, UE::Input::TestContext_2,  UE::Input::TestKeyC, EInputActionValueType::Axis3D, EPlayerMappableKeySlot::First },
	};
	
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputContextIsAppliedToAPlayer(Data, UE::Input::TestContext_2, 0));

	for (const FMockKeyMappingData& KeyData : IMC_Mappings)
	{
		// TestContext
		UInputAction* Action1 =
		AND(AnInputAction(Data, KeyData.ActionName, KeyData.ValueType));
		AND(AnActionIsMappedToAKey(Data, KeyData.ContextName, KeyData.ActionName, KeyData.DefaultKey));
	}
	
	// Ensure the state of the key is correct by default.
	TObjectPtr<UInputMappingContext>* IMC_1 = Data.InputContext.Find(TestContext);
	TestNotNull("Mock Mapping Context 1", IMC_1);

	TObjectPtr<UInputMappingContext>* IMC_2 = Data.InputContext.Find(UE::Input::TestContext_2);
	TestNotNull("Mock Mapping Context 2", IMC_2);

	// You can register one IMC
	REMAPPABLEKEY_SUBTEST("Register Mapping Context")
	{
		const bool bRes = Settings->RegisterInputMappingContext(*IMC_1);
		TestTrue("Register Mock Input Mapping Context", bRes);

		// We only expect one context to be registered at this time
		const TSet<TObjectPtr<const UInputMappingContext>>& RegisteredContexts = Settings->GetRegisteredInputMappingContexts();
		TestEqual("Num Registered Contexts", RegisteredContexts.Num(), 1);

		// We should have 3 registered key mappings here, one for each action that was mapped in the IMC
		const UEnhancedPlayerMappableKeyProfile* Profile = Settings->GetActiveKeyProfile();
		TestNotNull("Current Key Profile", Profile);

		// We expect 3 mapping rows, one for each mapping in the IMC
		const TMap<FName, FKeyMappingRow>& Rows = Profile->GetPlayerMappingRows();
		TestEqual("Key Mapping Rows", Rows.Num(), 3);
	}

	// You cannot register that IMC over again
	REMAPPABLEKEY_SUBTEST("Cannot re-register a context")
	{
		const bool bRes = Settings->RegisterInputMappingContext(*IMC_1);
		TestFalse("Re-registering the same IMC should be false", bRes);

		// We only expect one context to be registered at this time
		const TSet<TObjectPtr<const UInputMappingContext>>& RegisteredContexts = Settings->GetRegisteredInputMappingContexts();
		TestEqual("Num Registered Contexts", RegisteredContexts.Num(), 1);
	}
	
	REMAPPABLEKEY_SUBTEST("Register Multiple Mapping Contexts")
	{
		const bool bRes = Settings->RegisterInputMappingContext(*IMC_2);
		TestTrue("Register Mock Input Mapping Context 2", bRes);

		const TSet<TObjectPtr<const UInputMappingContext>>& RegisteredContexts = Settings->GetRegisteredInputMappingContexts();
		TestEqual("Num Registered Contexts", RegisteredContexts.Num(), 2);

		UEnhancedPlayerMappableKeyProfile* Profile = Settings->GetActiveKeyProfile();
		TestNotNull("Current Key Profile", Profile);
		
		const TMap<FName, FKeyMappingRow>& Rows = Profile->GetPlayerMappingRows();

		// We should have 6 rows, one for each test action
		TestEqual("Key Mapping Rows", Rows.Num(), 6);
	}
	
	REMAPPABLEKEY_SUBTEST("Key Mappings Have Correct Number or registered mappings")
	{
		UEnhancedPlayerMappableKeyProfile* Profile = Settings->GetActiveKeyProfile();
		TestNotNull("Current Key Profile", Profile);
		
		for (const FMockKeyMappingData& KeyData : IMC_Mappings)
		{
			const FKeyMappingRow* Row = Profile->FindKeyMappingRow(KeyData.ActionName);
			TestNotNull("Mapping Row", Row);

			UInputMappingContext* IMC = FInputTestHelper::FindContext(Data, KeyData.ContextName);
			UInputAction* Action = FInputTestHelper::FindAction(Data, KeyData.ActionName);

			// The row should have the same number of player mappings as there are mappings for each input action
			auto IsCorrectAction = [&Action](const FEnhancedActionKeyMapping& Mapping) { return Mapping.Action == Action; };
			const int32 NumMappingsToAction = Algo::CountIf(IMC->GetMappings(), IsCorrectAction);
			TestEqual("Correct Number of Rows", Row->Mappings.Num(), NumMappingsToAction);
			
			// Test that the query results are as expected
			FPlayerMappableKeyQueryOptions Opts = {};
			Opts.MappingName = KeyData.ActionName;
			Opts.KeyToMatch = KeyData.DefaultKey;
			Opts.SlotToMatch = KeyData.ExpectedSlot;
			Opts.bMatchBasicKeyTypes = true;
			Opts.bMatchKeyAxisType = true;

			TArray<FKey> MappedKeys;
			Profile->QueryPlayerMappedKeys(Opts, MappedKeys);

			TestEqual("Number of mapped keys", MappedKeys.Num(), 1);
			if (!MappedKeys.IsEmpty())
			{
				TestEqual("Mapped to the correct key", MappedKeys[0], KeyData.DefaultKey);
			}
		}
	}
	
	// Unregister the IMC's
	REMAPPABLEKEY_SUBTEST("Unregister IMC_1")
	{
		const bool bRes = Settings->UnregisterInputMappingContext(*IMC_1);
		TestTrue("Register Mock Input Mapping Context 1", bRes);

		const TSet<TObjectPtr<const UInputMappingContext>>& RegisteredContexts = Settings->GetRegisteredInputMappingContexts();
		TestEqual("Num Registered Contexts", RegisteredContexts.Num(), 1);

		UEnhancedPlayerMappableKeyProfile* Profile = Settings->GetActiveKeyProfile();
		TestNotNull("Current Key Profile", Profile);

		// Unregistering a mapping context shouldn't actually remove it's mapping rows because they will be saved
		const TMap<FName, FKeyMappingRow>& Rows = Profile->GetPlayerMappingRows();
		TestEqual("Key Mapping Rows", Rows.Num(), 6);
	}

	REMAPPABLEKEY_SUBTEST("Unregister IMC_2")
	{
		const bool bRes = Settings->UnregisterInputMappingContext(*IMC_2);
		TestTrue("Register Mock Input Mapping Context 2", bRes);

		const TSet<TObjectPtr<const UInputMappingContext>>& RegisteredContexts = Settings->GetRegisteredInputMappingContexts();
		TestEqual("Num Registered Contexts", RegisteredContexts.Num(), 0);

		UEnhancedPlayerMappableKeyProfile* Profile = Settings->GetActiveKeyProfile();
		TestNotNull("Current Key Profile", Profile);
		
		const TMap<FName, FKeyMappingRow>& Rows = Profile->GetPlayerMappingRows();
		TestEqual("Key Mapping Rows", Rows.Num(), 6);
	}
	
	return true;
}

//////////////////////////////////////////////////////////////
// Mapping Keys

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapPlayerKeyTest, "Input.PlayerMappableKeys.Map", BasicPlayerMappableKeysTestFlags)
bool FMapPlayerKeyTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(APlayerMappableKeysTest_WithAction(this));

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);

	UEnhancedPlayerMappableKeyProfile* Profile = Settings->GetActiveKeyProfile();
	TestNotNull("Current Key Profile", Profile);

	FGameplayTagContainer ErrorReason;
	
	// Remap the action in slot 1 from x to z
	FMapPlayerKeyArgs Args = {};
	Args.MappingName = TestAction;
	Args.NewKey = UE::Input::TestKeyZ;
	Args.Slot = EPlayerMappableKeySlot::First;
	
	Settings->MapPlayerKey(Args, OUT ErrorReason);

	TestTrue("No Error Reason", ErrorReason.IsEmpty());

	// Query this key now and make sure it was remapped correctly
	FPlayerMappableKeyQueryOptions Opts = {};
	Opts.MappingName = Args.MappingName;
	Opts.KeyToMatch = Args.NewKey;
	Opts.SlotToMatch = Args.Slot;

	TArray<FKey> MappedKeys;
	Profile->QueryPlayerMappedKeys(Opts, MappedKeys);

	TestEqual("Number of mapped keys", MappedKeys.Num(), 1);
	if (!MappedKeys.IsEmpty())
	{
		TestEqual("re-mapped to the correct key", MappedKeys[0], Args.NewKey);
	}

	// If we call map player key on a slot that doesn't exist then it should create one
	Args.Slot = EPlayerMappableKeySlot::Third;
	Args.NewKey = UE::Input::TestKeyA;
	Args.bCreateMatchingSlotIfNeeded = true;
	
	Settings->MapPlayerKey(Args, OUT ErrorReason);
	TestTrue("No Error Reason", ErrorReason.IsEmpty());

	Opts.MappingName = Args.MappingName;
	Opts.KeyToMatch = Args.NewKey;
	Opts.SlotToMatch = Args.Slot;
	Profile->QueryPlayerMappedKeys(Opts, MappedKeys);

	TestEqual("Number of mapped keys", MappedKeys.Num(), 1);
	if (!MappedKeys.IsEmpty())
	{
		TestEqual("Added a new slot correctly", MappedKeys[0], Args.NewKey);
	}
	
	return true;
}

// Unmapping keys
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnmapKeyTest, "Input.PlayerMappableKeys.Unmap", BasicPlayerMappableKeysTestFlags)
bool FUnmapKeyTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(APlayerMappableKeysTest_WithAction(this));

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);

	UEnhancedPlayerMappableKeyProfile* Profile = Settings->GetActiveKeyProfile();
	TestNotNull("Current Key Profile", Profile);

	FGameplayTagContainer ErrorReason;
	
	// Add a second key mapping to Z
	FMapPlayerKeyArgs Args = {};
	Args.MappingName = TestAction;
	Args.NewKey = UE::Input::TestKeyZ;
	Args.Slot = EPlayerMappableKeySlot::Second;
	
	Settings->MapPlayerKey(Args, OUT ErrorReason);
	TestTrue("Successful Remap", ErrorReason.IsEmpty());


	// Unmap this key now
	Settings->UnMapPlayerKey(Args, ErrorReason);
	TestTrue("No Error Reason during unmap", ErrorReason.IsEmpty());

	// Query this key now and make sure it was remapped correctly
	FPlayerMappableKeyQueryOptions Opts = {};
	Opts.MappingName = Args.MappingName;
	Opts.KeyToMatch = Args.NewKey;
	Opts.SlotToMatch = Args.Slot;

	TArray<FKey> MappedKeys;
	Profile->QueryPlayerMappedKeys(Opts, MappedKeys);

	// The key was unmapped, so it should be set to Invalid because it is not on by default
	TestEqual("Number of mapped keys", MappedKeys.Num(), 1);
	if (!MappedKeys.IsEmpty())
	{
		TestEqual("Added a new slot correctly", MappedKeys[0], EKeys::Invalid);
	}

	return true;
}

// Unregistering a mapping context reports whether it was actually registered
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnregisterIMCReturnValueTest, "Input.PlayerMappableKeys.UnregisterReturnValue", BasicPlayerMappableKeysTestFlags)
bool FUnregisterIMCReturnValueTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(APlayerMappableKeysTest_WithAction(this));

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);
	if (!Settings)
	{
		return false;
	}

	UInputMappingContext* RegisteredIMC = FInputTestHelper::FindContext(Data, TestContext);
	TestNotNull("Registered Mock IMC", RegisteredIMC);

	// A context that has never been registered with the user settings
	UInputMappingContext* UnregisteredIMC = NewObject<UInputMappingContext>(Data.Player, TEXT("NeverRegisteredContext"));
	TestNotNull("Unregistered Mock IMC", UnregisteredIMC);

	REMAPPABLEKEY_SUBTEST("Unregistering a context that was never registered returns false")
	{
		TestFalse("Unregistering a never registered IMC", Settings->UnregisterInputMappingContext(UnregisteredIMC));
		TestTrue("The registered IMC is still registered", Settings->IsMappingContextRegistered(RegisteredIMC));
	}

	REMAPPABLEKEY_SUBTEST("Unregistering a context twice returns true and then false")
	{
		TestTrue("First unregister of a registered IMC", Settings->UnregisterInputMappingContext(RegisteredIMC));
		TestFalse("The IMC is no longer registered", Settings->IsMappingContextRegistered(RegisteredIMC));
		TestFalse("Second unregister of the same IMC", Settings->UnregisterInputMappingContext(RegisteredIMC));
	}

	REMAPPABLEKEY_SUBTEST("Unregistering multiple contexts that are not registered returns false")
	{
		const TSet<UInputMappingContext*> Contexts = { RegisteredIMC, UnregisteredIMC };
		TestFalse("Unregistering only unregistered IMCs", Settings->UnregisterInputMappingContexts(Contexts));
	}

	REMAPPABLEKEY_SUBTEST("Unregistering multiple contexts returns true if any of them was registered")
	{
		TestTrue("Re-register the IMC", Settings->RegisterInputMappingContext(RegisteredIMC));

		const TSet<UInputMappingContext*> Contexts = { RegisteredIMC, UnregisteredIMC };
		TestTrue("Unregistering a set containing a registered IMC", Settings->UnregisterInputMappingContexts(Contexts));
		TestTrue("No contexts are registered", Settings->GetRegisteredInputMappingContexts().IsEmpty());
	}

	return true;
}

namespace
{
	// Returns the number of live action mappings on the player that are bound to an invalid key
	int32 CountLiveMappingsOnInvalidKeys(UControllablePlayer& Data)
	{
		const UEnhancedPlayerInput* PlayerInput = Data.PlayerInput.Get();
		if (!PlayerInput)
		{
			return 0;
		}

		return Algo::CountIf(PlayerInput->GetEnhancedActionMappingsView(), [](const FEnhancedActionKeyMapping& Mapping) { return !Mapping.Key.IsValid(); });
	}
}

// Unmapping a player added slot must not leave a live mapping on an invalid key after the control mappings are rebuilt
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnmapAddedSlotRebuildTest, "Input.PlayerMappableKeys.UnmapAddedSlotRebuild", BasicPlayerMappableKeysTestFlags)
bool FUnmapAddedSlotRebuildTest::RunTest(const FString& Parameters)
{
	// Player mapped keys are only applied during a rebuild when user settings are enabled
	FScopedEnhancedInputDeveloperSettings DeveloperSettings;
	DeveloperSettings.SetEnableUserSettings(true);

	UControllablePlayer& Data =
	GIVEN(APlayerMappableKeysTest_WithAction(this, EKeys::F));

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);

	const UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	TestNotNull("Mock Input Action", Action);
	if (!Settings || !Action)
	{
		return false;
	}

	FGameplayTagContainer ErrorReason;

	// Add R in the second slot, which has no authored mapping
	FMapPlayerKeyArgs Args = {};
	Args.MappingName = TestAction;
	Args.NewKey = EKeys::R;
	Args.Slot = EPlayerMappableKeySlot::Second;

	WHEN(Settings->MapPlayerKey(Args, OUT ErrorReason));
	AND(ControlMappingsAreRebuilt(Data));
	TestTrue("Successful Remap", ErrorReason.IsEmpty());

	REMAPPABLEKEY_SUBTEST("Both the authored key and the player added key are mapped")
	{
		const TArray<FKey> MappedKeys = Data.Subsystem->QueryKeysMappedToAction(Action);
		TestEqual("Number of keys mapped to the action", MappedKeys.Num(), 2);
		TestTrue("The authored key is mapped", MappedKeys.Contains(EKeys::F));
		TestTrue("The player added key is mapped", MappedKeys.Contains(EKeys::R));
	}

	// Unmap the player added slot again
	WHEN(Settings->UnMapPlayerKey(Args, OUT ErrorReason));
	AND(ControlMappingsAreRebuilt(Data));
	TestTrue("No Error Reason during unmap", ErrorReason.IsEmpty());

	REMAPPABLEKEY_SUBTEST("Only the authored key is mapped after unmapping the player added slot")
	{
		const TArray<FKey> MappedKeys = Data.Subsystem->QueryKeysMappedToAction(Action);
		TestEqual("Number of keys mapped to the action", MappedKeys.Num(), 1);
		if (MappedKeys.Num() == 1)
		{
			TestEqual("The authored key is mapped", MappedKeys[0], EKeys::F);
		}

		TestEqual("Live mappings on an invalid key", CountLiveMappingsOnInvalidKeys(Data), 0);
	}

	return true;
}

// Before the fix, the invalid key of an unmapped player added slot was a consumed key of its context.
// That blocked mappings on the invalid key in lower priority contexts. Without it, those mappings are added,
// but a mapping on an invalid key has no key state, so it must never trigger.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FUnmapAddedSlotLowerPriorityUnboundMappingTest, "Input.PlayerMappableKeys.UnmapAddedSlotLowerPriorityUnboundMapping", BasicPlayerMappableKeysTestFlags)
bool FUnmapAddedSlotLowerPriorityUnboundMappingTest::RunTest(const FString& Parameters)
{
	// Player mapped keys are only applied during a rebuild when user settings are enabled
	FScopedEnhancedInputDeveloperSettings DeveloperSettings;
	DeveloperSettings.SetEnableUserSettings(true);

	UControllablePlayer& Data =
	GIVEN(APlayerMappableKeysTest_WithAction(this, EKeys::F));

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);

	const UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	TestNotNull("Mock Input Action", Action);
	if (!Settings || !Action)
	{
		return false;
	}
	TestTrue("The higher priority action consumes its keys", Action->bConsumeInput);

	// A lower priority context with an action that is mapped to the invalid key
	static const FName LowPriorityContext = TEXT("LowPriorityUnboundContext");
	AND(AnInputContextIsAppliedToAPlayer(Data, LowPriorityContext, -10));
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, LowPriorityContext, TestAction2, EKeys::Invalid));

	FGameplayTagContainer ErrorReason;

	// Add R in the second slot of the higher priority action, then unmap it again
	FMapPlayerKeyArgs Args = {};
	Args.MappingName = TestAction;
	Args.NewKey = EKeys::R;
	Args.Slot = EPlayerMappableKeySlot::Second;

	WHEN(Settings->MapPlayerKey(Args, OUT ErrorReason));
	AND(ControlMappingsAreRebuilt(Data));
	AND(Settings->UnMapPlayerKey(Args, OUT ErrorReason));
	AND(ControlMappingsAreRebuilt(Data));
	TestTrue("No Error Reason during map and unmap", ErrorReason.IsEmpty());

	REMAPPABLEKEY_SUBTEST("The lower priority mapping on the invalid key is no longer blocked")
	{
		const UInputAction* UnboundAction = FInputTestHelper::FindAction(Data, TestAction2);
		const UEnhancedPlayerInput* PlayerInput = Data.PlayerInput.Get();
		TestNotNull("Player Input", PlayerInput);
		if (PlayerInput)
		{
			const int32 NumUnboundMappings = Algo::CountIf(PlayerInput->GetEnhancedActionMappingsView(), [UnboundAction](const FEnhancedActionKeyMapping& Mapping)
			{
				return Mapping.Action == UnboundAction && !Mapping.Key.IsValid();
			});
			TestEqual("Live mappings of the lower priority action on the invalid key", NumUnboundMappings, 1);
		}
	}

	REMAPPABLEKEY_SUBTEST("Idle input does not trigger the lower priority unbound action")
	{
		WHEN(InputIsTicked(Data));
		THEN(FInputTestHelper::TestNoTrigger(Data, TestAction2));
	}

	REMAPPABLEKEY_SUBTEST("Pressing and releasing the mapped and unmapped keys does not trigger the lower priority unbound action")
	{
		for (const FKey& Key : { EKeys::F, EKeys::R })
		{
			WHEN(AKeyIsActuated(Data, Key));
			AND(InputIsTicked(Data));
			THEN(FInputTestHelper::TestNoTrigger(Data, TestAction2));

			WHEN(AKeyIsReleased(Data, Key));
			AND(InputIsTicked(Data));
			THEN(FInputTestHelper::TestNoTrigger(Data, TestAction2));
		}
	}

	return true;
}

// If every player mapped key for an action is invalid then the player has unbound the action.
// The rebuild must not apply the authored default mapping again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOnlyInvalidPlayerKeysRebuildTest, "Input.PlayerMappableKeys.OnlyInvalidPlayerKeysStayUnbound", BasicPlayerMappableKeysTestFlags)
bool FOnlyInvalidPlayerKeysRebuildTest::RunTest(const FString& Parameters)
{
	// Player mapped keys are only applied during a rebuild when user settings are enabled
	FScopedEnhancedInputDeveloperSettings DeveloperSettings;
	DeveloperSettings.SetEnableUserSettings(true);

	UControllablePlayer& Data =
	GIVEN(APlayerMappableKeysTest_WithAction(this, EKeys::F));

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);

	const UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
	TestNotNull("Mock Input Action", Action);
	if (!Settings || !Action)
	{
		return false;
	}

	FGameplayTagContainer ErrorReason;

	// Set the authored slot to an invalid key, so the only player mapped key for the action is invalid
	FMapPlayerKeyArgs Args = {};
	Args.MappingName = TestAction;
	Args.NewKey = EKeys::Invalid;
	Args.Slot = EPlayerMappableKeySlot::First;

	WHEN(Settings->MapPlayerKey(Args, OUT ErrorReason));
	AND(ControlMappingsAreRebuilt(Data));
	TestTrue("Successful Remap", ErrorReason.IsEmpty());

	const TArray<FKey> MappedKeys = Data.Subsystem->QueryKeysMappedToAction(Action);
	TestFalse("The authored default key is not mapped", MappedKeys.Contains(EKeys::F));
	TestFalse("No valid key is mapped", MappedKeys.ContainsByPredicate([](const FKey& Key) { return Key.IsValid(); }));

	return true;
}

// Reset to default
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FResetToDefaultTest, "Input.PlayerMappableKeys.ResetToDefault", BasicPlayerMappableKeysTestFlags)

bool FResetToDefaultTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(APlayerMappableKeysTest_WithAction(this));

	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);

	UEnhancedPlayerMappableKeyProfile* Profile = Settings->GetActiveKeyProfile();
	TestNotNull("Current Key Profile", Profile);

	FGameplayTagContainer ErrorReason;
	
	// Remap the action in slot 1 from x to z
	FMapPlayerKeyArgs Args = {};
	Args.MappingName = TestAction;
	Args.NewKey = UE::Input::TestKeyZ;
	Args.Slot = EPlayerMappableKeySlot::First;
	
	Settings->MapPlayerKey(Args, OUT ErrorReason);
	TestTrue("Successful Remap", ErrorReason.IsEmpty());

	// Reset the mapping back to default
	Profile->ResetMappingToDefault(TestAction);

	// Confirm this key has been reset!
	FPlayerMappableKeyQueryOptions Opts = {};
	Opts.MappingName = Args.MappingName;
	Opts.SlotToMatch = Args.Slot;

	// Query the key mapping and make sure it is back to the default of X
	TArray<FKey> MappedKeys;
	Profile->QueryPlayerMappedKeys(Opts, MappedKeys);

	TestEqual("Number of mapped keys", MappedKeys.Num(), 1);
	if (!MappedKeys.IsEmpty())
	{
		TestEqual("reset to default correctly!", MappedKeys[0], UE::Input::TestKeyX);
	}
	
	return true;
}

// A test to create multiple key mapping profiles
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMultipleKeyProfilesTest, "Input.PlayerMappableKeys.MultipleProfiles", BasicPlayerMappableKeysTestFlags)
bool FMultipleKeyProfilesTest::RunTest(const FString& Parameters)
{
	// Set up the test
	UControllablePlayer& Data =
		GIVEN(APlayerMappableKeysTest_WithAction(this));
	
	UEnhancedInputUserSettings* Settings = Data.Subsystem->GetUserSettings();
	TestNotNull("Mock Settings", Settings);
	
	UEnhancedPlayerMappableKeyProfile* Profile_A = Settings->GetActiveKeyProfile();
	TestNotNull("Current Key Profile", Profile_A);	
	
	const FString Profile_A_ID = Profile_A->GetProfileIdString();
	TestFalse("Current Key Profile has a valid string ID", Profile_A_ID.IsEmpty());

	// Map the "Z" key to the test action on the default profile
	{
		FGameplayTagContainer ErrorReason;

		// Remap the action in slot 1 from x to z
		FMapPlayerKeyArgs Args = {};
		Args.MappingName = TestAction;
		Args.NewKey = UE::Input::TestKeyZ;
		Args.Slot = EPlayerMappableKeySlot::First;

		Settings->MapPlayerKey(Args, OUT ErrorReason);
		TestTrue("Successful Remap", ErrorReason.IsEmpty());

		TArray<FKey> MappedKeys;

		FPlayerMappableKeyQueryOptions Opts = {};
		Opts.MappingName = TestAction;

		Profile_A->QueryPlayerMappedKeys(Opts, OUT MappedKeys);
		TestTrue("Query Mapped Keys populated the array of keys", !MappedKeys.IsEmpty());

		TestTrue("Default profile correctly mapped key to TestKeyZ", MappedKeys[0] == UE::Input::TestKeyZ);

		// Ensure that the mapping is now mapped to the Z key
		const FKeyMappingRow* Row = Profile_A->FindKeyMappingRow(TestAction);
		TestTrue("Row has mappings", Row->Mappings.Num() == 1);

		const FPlayerKeyMapping& SingleMapping = *Row->Mappings.CreateConstIterator();
		
		TestTrue("Mapping is correctly marked as dirty", SingleMapping.IsDirty());
		TestTrue("Mapping is in the correct slot", SingleMapping.GetSlot() == EPlayerMappableKeySlot::First);
		TestTrue("Mapping has the right custom FKey", SingleMapping.GetCurrentKey() == UE::Input::TestKeyZ);
		TestTrue("Mapping has the right default FKey", SingleMapping.GetDefaultKey() == UE::Input::TestKeyX);
	}

	// Create a new key profile and set it as the currently active one.
	UEnhancedPlayerMappableKeyProfile* Profile_B = nullptr;
	const FString Profile_B_Requested_ID = TEXT("input.test.profile.b");
	{
		FPlayerMappableKeyProfileCreationArgs Args = {};
		Args.ProfileStringIdentifier = Profile_B_Requested_ID;
		Args.bSetAsCurrentProfile = true;
		// use the default profile type in case there is a custom one set for the project these tests are run in.
		Args.ProfileType = UEnhancedPlayerMappableKeyProfile::StaticClass();
		Profile_B = Settings->CreateNewKeyProfile(Args);

		TestNotNull("Profile B is valid", Profile_B);
		TestTrue("Profile B has the correct String Identifier", Profile_B->GetProfileIdString().Equals(Profile_B_Requested_ID));
		
		const UEnhancedPlayerMappableKeyProfile* ActiveProfile = Settings->GetActiveKeyProfile();
		TestTrue("Profile B was set as the active profile", Profile_B == ActiveProfile);	

		// Ensure that the state of the new profiles key mappings are correct
		// Profile B should have the default key mappings set up because the customization was done on the default profile			
		TArray<FKey> MappedKeys;

		FPlayerMappableKeyQueryOptions Opts = {};
		Opts.MappingName = TestAction;

		Profile_B->QueryPlayerMappedKeys(Opts, OUT MappedKeys);
		TestTrue("Profile B: Query Mapped Keys populated the array of keys", !MappedKeys.IsEmpty());
		TestTrue("Profile B:correctly reset its mapping mapped key to TestKeyX", MappedKeys[0] == UE::Input::TestKeyX);

		// Ensure that the mapping is reset back to the default X key
		const FKeyMappingRow* Row = Profile_B->FindKeyMappingRow(TestAction);
		TestTrue("Profile B: Row has mappings", Row->Mappings.Num() == 1);

		const FPlayerKeyMapping& SingleMapping = *Row->Mappings.CreateConstIterator();

		TestFalse("Profile B: Mapping is correctly not marked as dirty", SingleMapping.IsDirty());
		TestTrue("Profile B: Mapping is in the correct slot", SingleMapping.GetSlot() == EPlayerMappableKeySlot::First);
		TestTrue("Profile B: Mapping has the right custom FKey", SingleMapping.GetCurrentKey() == UE::Input::TestKeyX);
		TestTrue("Profile B: Mapping has the right default FKey", SingleMapping.GetDefaultKey() == UE::Input::TestKeyX);
	}

	// Ensure that you can still query the keys from a non-active key profile
	{		
		TArray<FKey> MappedKeys;

		FPlayerMappableKeyQueryOptions Opts = {};
		Opts.MappingName = TestAction;

		Profile_A->QueryPlayerMappedKeys(Opts, OUT MappedKeys);
		TestTrue("Profile A: Query Mapped Keys populated the array of keys", !MappedKeys.IsEmpty());
		TestTrue("Profile A:correctly reset its mapping mapped key to TestKeyX", MappedKeys[0] == UE::Input::TestKeyZ);

		// Ensure that the mapping is reset back to the default X key
		const FKeyMappingRow* Row = Profile_A->FindKeyMappingRow(TestAction);
		TestTrue("Profile A: Row has mappings", Row->Mappings.Num() == 1);

		const FPlayerKeyMapping& SingleMapping = *Row->Mappings.CreateConstIterator();

		TestTrue("Profile A: Mapping is correctly not marked as dirty", SingleMapping.IsDirty());
		TestTrue("Profile A: Mapping is in the correct slot", SingleMapping.GetSlot() == EPlayerMappableKeySlot::First);
		TestTrue("Profile A: Mapping has the right custom FKey", SingleMapping.GetCurrentKey() == UE::Input::TestKeyZ);
		TestTrue("Profile A: Mapping has the right default FKey", SingleMapping.GetDefaultKey() == UE::Input::TestKeyX);
	}
	
	// Ensure that both profiles are registered
	{
		const TMap<FString, TObjectPtr<UEnhancedPlayerMappableKeyProfile>> ProfileMap = Settings->GetAllAvailableKeyProfiles();

		TestTrue("Profile A is in the map", ProfileMap.Contains(Profile_A_ID));
		TestTrue("Profile B is in the map", ProfileMap.Contains(Profile_B_Requested_ID));
	}

	return true;
}

//////////////////////////////////////////////////////////////
// Rebuilding control mappings must not stomp an IMC's overridden Player Mappable Key settings

namespace
{
	// FEnhancedActionKeyMapping keeps SettingBehavior / PlayerMappableKeySettings protected; its only
	// friends are UInputMappingContext and the editor customization. This derived helper sets those two
	// fields on its own instance so the test can copy-assign it back over a live template mapping (the
	// base copy-assignment operator writes the protected fields) without needing friend access.
	struct FOverrideSettingsMappingSetter : public FEnhancedActionKeyMapping
	{
		void SetOverrideSettings(UPlayerMappableKeySettings* InSettings)
		{
			SettingBehavior = EPlayerMappableKeySettingBehaviors::OverrideSettings;
			PlayerMappableKeySettings = InSettings;
		}
	};

	// Applies IMC_A (inherit-from-action settings) mapping TestAction->SpaceBar on a fresh player, then in
	// a single rebuild removes IMC_A and adds IMC_B, which maps the same action/key but overrides its
	// Player Mappable Key settings with OverrideName. Returns the name reported by the resulting live
	// mapping's settings (NAME_None if no live mapping/settings survived the rebuild), so the caller can
	// assert whether the override was preserved or reverted.
	FName RunOverrideSettingsSwapAndGetLiveName(FAutomationTestBase& Test, const FName OverrideName)
	{
		const FName ContextA = TEXT("OverrideSettingsContextA");
		const FName ContextB = TEXT("OverrideSettingsContextB");
		const FKey MappedKey = EKeys::SpaceBar;

		UWorld* World = AnEmptyWorld();
		UControllablePlayer& Data = AControllablePlayer(World);
		if (!Data.IsValid())
		{
			Test.AddError(TEXT("Controllable Player is not valid"));
			return NAME_None;
		}

		// IMC_A maps the action to the key with the default (inherit-from-action) settings behavior.
		AnInputContextIsAppliedToAPlayer(Data, ContextA, 0);
		AnInputAction(Data, TestAction, EInputActionValueType::Boolean);
		AnActionIsMappedToAKey(Data, ContextA, TestAction, MappedKey);

		UInputAction* Action = FInputTestHelper::FindAction(Data, TestAction);
		if (!Action)
		{
			Test.AddError(TEXT("Test action was not created"));
			return NAME_None;
		}

		// IMC_B maps the SAME action to the SAME key, but overrides the Player Mappable Key settings. It is
		// created but not applied yet, so IMC_A's live mapping still exists when IMC_B is added and therefore
		// lands in the "old mappings" set that RebuildControlMappings tries to reuse.
		UInputMappingContext* MappingContextB = NewObject<UTestInputMappingContext>(Data.Player, ContextB);
		Data.InputContext.Emplace(ContextB, MappingContextB);

		UPlayerMappableKeySettings* OverrideSettings = NewObject<UPlayerMappableKeySettings>(MappingContextB, TEXT("OverrideSettings"));
		OverrideSettings->Name = OverrideName;

		FEnhancedActionKeyMapping& TemplateMapping = MappingContextB->MapKey(Action, MappedKey);
		{
			// Copy the mapping's existing fields (Action, Key, ...) into the helper first so the write-back
			// preserves them, then apply the override settings and copy the helper over the template mapping.
			FOverrideSettingsMappingSetter ConfiguredMapping;
			static_cast<FEnhancedActionKeyMapping&>(ConfiguredMapping) = TemplateMapping;
			ConfiguredMapping.SetOverrideSettings(OverrideSettings);
			TemplateMapping = ConfiguredMapping;
		}

		// Remove IMC_A and add IMC_B, then rebuild once so IMC_A's mapping is the "old" mapping the rebuild
		// evaluates for reuse against IMC_B's new mapping.
		AnInputContextIsRemovedFromAPlayer(Data, ContextA);
		Data.Subsystem->AddMappingContext(MappingContextB, 1);
		{
			FModifyContextOptions Options;
			Options.bForceImmediately = true;
			Data.Subsystem->RequestRebuildControlMappings(Options);
		}

		FEnhancedActionKeyMapping* LiveMapping = FInputTestHelper::FindLiveActionMapping(Data, TestAction, MappedKey);
		if (!LiveMapping)
		{
			Test.AddError(TEXT("No live action mapping exists after rebuild"));
			return NAME_None;
		}

		UPlayerMappableKeySettings* LiveSettings = LiveMapping->GetPlayerMappableKeySettings();
		return LiveSettings ? LiveSettings->Name : NAME_None;
	}
}

// Regression test for FEnhancedActionKeyMapping::Equals ignoring the settings fields: swapping from an
// IMC with inherited settings to one that overrides them used to revert the override on rebuild, because
// Equals() matched the two mappings and RebuildControlMappings moved the old struct over the new one.
// Also exercises the EnhancedInput.Mappings.bIncludeSettingsInEquality rollback CVar in both states.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputRebuildPreservesOverrideSettingsTest, "Input.PlayerMappableKeys.RebuildPreservesOverrideSettings", BasicPlayerMappableKeysTestFlags)
bool FInputRebuildPreservesOverrideSettingsTest::RunTest(const FString& Parameters)
{
	const FName OverrideName = TEXT("TestOverrideName");

	IConsoleVariable* IncludeSettingsCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("EnhancedInput.Mappings.bIncludeSettingsInEquality"));
	TestNotNull(TEXT("EnhancedInput.Mappings.bIncludeSettingsInEquality CVar exists"), IncludeSettingsCVar);
	if (!IncludeSettingsCVar)
	{
		return false;
	}

	// Force the CVar for the duration of the test so the result is independent of any project override,
	// then restore it so we don't leak state into other tests in the session.
	const bool bPreviousValue = IncludeSettingsCVar->GetBool();

	// Enabled (default): the mappings compare unequal, so RebuildControlMappings keeps IMC_B's override.
	IncludeSettingsCVar->Set(TEXT("1"), ECVF_SetByConsole);
	REMAPPABLEKEY_SUBTEST("Override preserved when settings participate in equality")
	{
		const FName LiveName = RunOverrideSettingsSwapAndGetLiveName(*this, OverrideName);
		TestEqual(TEXT("Live mapping kept IMC_B's overriding settings"), LiveName, OverrideName);
	}

	// Disabled (rollback): the mappings compare equal, so the old IMC_A mapping is reused and the live
	// mapping reverts to the action's inherited settings, whose name is the action's own name.
	IncludeSettingsCVar->Set(TEXT("0"), ECVF_SetByConsole);
	REMAPPABLEKEY_SUBTEST("Override reverts to inherited settings when the CVar is disabled")
	{
		const FName LiveName = RunOverrideSettingsSwapAndGetLiveName(*this, OverrideName);
		TestEqual(TEXT("Live mapping reverted to the action's inherited settings"), LiveName, TestAction);
	}

	IncludeSettingsCVar->Set(bPreviousValue ? TEXT("1") : TEXT("0"), ECVF_SetByConsole);

	return true;
}