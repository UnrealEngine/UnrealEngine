// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnhancedActionKeyMapping.h"
#include "EnhancedPlayerInput.h"
#include "GameplayTagContainer.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "InputTestFramework.h"
#include "InputTestTypes.h"
#include "Misc/AutomationTest.h"

// Tests for how mapping contexts are merged: priority, key consumption, duplicate mappings and input mode filtering.

constexpr auto ContextTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;
constexpr auto ContextKnownBugTestFlags = ContextTestFlags | InputKnownBugTestFlags;

// Input mode tag for the filter tests. A native tag must not be defined in this module: it is UncookedOnly, and
// native tags in non-Runtime modules cause an ensure at editor startup. The tests clear the input mode before they
// use this tag, so the default mode tag works as well as a test-only tag.
static FGameplayTag ContextTest_InputModeTag()
{
	return UE::EnhancedInput::InputMode_Default.GetTag();
}

static const FName ContextTest_HighContext(TEXT("HighPriorityContext"));
static const FName ContextTest_LowContext(TEXT("LowPriorityContext"));

static UControllablePlayer& ContextTest_APlayer(FAutomationTestBase* Test)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());
	return Data;
}

static float ContextTest_GetActionValue(UControllablePlayer& Data, FName ActionName)
{
	return Data.PlayerInput->GetActionValue(FInputTestHelper::FindAction(Data, ActionName)).Get<float>();
}

static int32 ContextTest_CountLiveMappings(UControllablePlayer& Data, FName ActionName, const FKey& Key)
{
	int32 Count = 0;
	for (const FEnhancedActionKeyMapping& Mapping : Data.PlayerInput->GetEnhancedActionMappingsView())
	{
		if (Mapping.Action && Mapping.Action->GetFName() == ActionName && Mapping.Key == Key)
		{
			++Count;
		}
	}
	return Count;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextNonConsumingLetsLowerFireTest, "Input.Contexts.NonConsumingHigherPriorityLetsLowerFire", ContextTestFlags)

bool FInputContextNonConsumingLetsLowerFireTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_HighContext, 10));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_LowContext, 0));

	UInputAction* HighAction =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	HighAction->bConsumeInput = false;
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, ContextTest_HighContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, ContextTest_LowContext, TestAction2, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	ANDALSO(PressingKeyTriggersAction(Data, TestAction2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextSameContextSameKeyBothFireTest, "Input.Contexts.SameContextSameKeyBothFire", ContextTestFlags)

bool FInputContextSameContextSameKeyBothFireTest::RunTest(const FString& Parameters)
{
	// Consuming actions only hide the key from lower priority contexts, not from other mappings in their own context.
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction2, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	ANDALSO(PressingKeyTriggersAction(Data, TestAction2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextIdenticalMappingNotDoubledTest, "Input.Contexts.IdenticalMappingNotDoubleCounted", ContextTestFlags)

bool FInputContextIdenticalMappingNotDoubledTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_HighContext, 10));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_LowContext, 0));

	UInputAction* Action =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Axis1D));
	Action->bConsumeInput = false;
	Action->AccumulationBehavior = EInputActionAccumulationBehavior::Cumulative;
	AND(AnActionIsMappedToAKey(Data, ContextTest_HighContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, ContextTest_LowContext, TestAction, TestKey));

	TestEqual(TEXT("The identical mapping is merged into one live mapping"), ContextTest_CountLiveMappings(Data, TestAction, TestKey), 1);

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("A cumulative action counts the key once"), ContextTest_GetActionValue(Data, TestAction), 1.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextHigherPriorityModifiersWinTest, "Input.Contexts.HigherPriorityModifiersWinForIdenticalMapping", ContextKnownBugTestFlags)

bool FInputContextHigherPriorityModifiersWinTest::RunTest(const FString& Parameters)
{
	// Known bug: for a non-consuming action, AddMapping merges the identical lower priority mapping into the higher
	// priority one (Equals ignores modifier values), then the rebuild copies the lower priority modifiers over it.
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_HighContext, 10));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_LowContext, 0));

	UInputAction* Action =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Axis1D));
	Action->bConsumeInput = false;
	AND(AnActionIsMappedToAKey(Data, ContextTest_HighContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, ContextTest_LowContext, TestAction, TestKey));

	UInputModifierScalar* HighScalar = NewObject<UInputModifierScalar>();
	HighScalar->Scalar = FVector(2.0);
	UInputModifierScalar* LowScalar = NewObject<UInputModifierScalar>();
	LowScalar->Scalar = FVector(3.0);
	AND(AModifierIsAppliedToAnActionMapping(Data, HighScalar, ContextTest_HighContext, TestAction, TestKey));
	AND(AModifierIsAppliedToAnActionMapping(Data, LowScalar, ContextTest_LowContext, TestAction, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	TestEqual(TEXT("The higher priority context's modifier is used"), ContextTest_GetActionValue(Data, TestAction), 2.f);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextReAddUntrackedUpdatesPriorityTest, "Input.Contexts.ReAddUntrackedUpdatesPriority", ContextTestFlags)

bool FInputContextReAddUntrackedUpdatesPriorityTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_HighContext, 10));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_LowContext, 5));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, ContextTest_HighContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, ContextTest_LowContext, TestAction2, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));
	ANDALSO(FInputTestHelper::TestNoTrigger(Data, TestAction2));

	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));

	WHEN(AnInputContextIsReappliedToAPlayer(Data, ContextTest_LowContext, 20));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	int32 FoundPriority = INDEX_NONE;
	THEN(Data.Subsystem->HasMappingContext(FInputTestHelper::FindContext(Data, ContextTest_LowContext), FoundPriority));
	TestEqual(TEXT("Re-adding an untracked context updates its priority"), FoundPriority, 20);

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction2));
	ANDALSO(!FInputTestHelper::TestTriggered(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextReAddCountedUpdatesPriorityTest, "Input.Contexts.ReAddCountedUpdatesPriority", ContextKnownBugTestFlags)

bool FInputContextReAddCountedUpdatesPriorityTest::RunTest(const FString& Parameters)
{
	// Known bug: re-adding a CountRegistrations context at a new priority only increments its count, and silently
	// keeps the old priority (an Untracked context takes the new one).
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	UInputMappingContext* Context =
	AND(AnInputContextWithTrackingModeIsAppliedToAPlayer(Data, TestContext, 5, EMappingContextRegistrationTrackingMode::CountRegistrations));
	AND(AnInputContextIsReappliedToAPlayer(Data, TestContext, 20));

	int32 FoundPriority = INDEX_NONE;
	THEN(Data.Subsystem->HasMappingContext(Context, FoundPriority));
	TestEqual(TEXT("Re-adding a counted context updates its priority"), FoundPriority, 20);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextQueryKeysMappedToActionTest, "Input.Contexts.QueryKeysMappedToActionIsUnique", ContextTestFlags)

bool FInputContextQueryKeysMappedToActionTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_HighContext, 10));
	AND(AnInputContextIsAppliedToAPlayer(Data, ContextTest_LowContext, 0));
	UInputAction* Action =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	Action->bConsumeInput = false;
	AND(AnActionIsMappedToAKey(Data, ContextTest_HighContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, ContextTest_LowContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, ContextTest_LowContext, TestAction, TestKey2));

	const TArray<FKey> MappedKeys = Data.Subsystem->QueryKeysMappedToAction(Action);
	TestEqual(TEXT("Each key is reported once"), MappedKeys.Num(), 2);
	TestTrue(TEXT("The shared key is reported"), MappedKeys.Contains(TestKey));
	TestTrue(TEXT("The second key is reported"), MappedKeys.Contains(TestKey2));

	WHEN(AnInputContextIsRemovedFromAPlayer(Data, ContextTest_HighContext));
	AND(AnInputContextIsRemovedFromAPlayer(Data, ContextTest_LowContext));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	TestEqual(TEXT("No keys once the contexts are removed"), Data.Subsystem->QueryKeysMappedToAction(Action).Num(), 0);
	TestEqual(TEXT("A null action has no keys"), Data.Subsystem->QueryKeysMappedToAction(nullptr).Num(), 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextPlayerMappableMappingsTest, "Input.Contexts.PlayerMappableMappingsExcludeNonMappable", ContextTestFlags)

bool FInputContextPlayerMappableMappingsTest::RunTest(const FString& Parameters)
{
	const FName PlainActionName(TEXT("PlainAction"));

	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	UInputAction* MappableAction =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));

	// A plain input action has no player mappable key settings.
	UInputAction* PlainAction = NewObject<UInputAction>(Data.Player, PlainActionName);
	Data.InputAction.Emplace(PlainActionName, PlainAction);

	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));
	AND(AnActionIsMappedToAKey(Data, TestContext, PlainActionName, TestKey2));

	const TArray<FEnhancedActionKeyMapping> MappableMappings = Data.Subsystem->GetAllPlayerMappableActionKeyMappings();
	TestEqual(TEXT("Only the player mappable mapping is returned"), MappableMappings.Num(), 1);
	if (MappableMappings.Num() == 1)
	{
		TestTrue(TEXT("The returned mapping is for the mappable action"), MappableMappings[0].Action == MappableAction);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextIsKeyHandledByActionTest, "Input.Contexts.IsKeyHandledByActionFollowsLiveMappings", ContextTestFlags)

bool FInputContextIsKeyHandledByActionTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey2));

	TestTrue(TEXT("A mapped key is handled"), FInputTestHelper::IsKeyHandledByAction(Data, TestKey2));

	WHEN(AnInputContextIsRemovedFromAPlayer(Data, TestContext));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	TestFalse(TEXT("The key is no longer handled once its context is removed"), FInputTestHelper::IsKeyHandledByAction(Data, TestKey2));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextUnmapKeyPreservesOrderTest, "Input.Contexts.UnmapKeyPreservesAuthoredOrder", ContextTestFlags)

bool FInputContextUnmapKeyPreservesOrderTest::RunTest(const FString& Parameters)
{
	// UnmapKey keeps the order of the remaining mappings, which is their evaluation order (UE-406774).
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	UInputMappingContext* Context =
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	UInputAction* FirstAction =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	UInputAction* SecondAction =
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	UInputAction* ThirdAction =
	AND(AnInputAction(Data, TestAction3, EInputActionValueType::Boolean));

	Context->MapKey(FirstAction, TestKey);
	Context->MapKey(SecondAction, TestKey2);
	Context->MapKey(ThirdAction, TestKey3);

	WHEN(Context->UnmapKey(FirstAction, TestKey));

	const TArray<FEnhancedActionKeyMapping>& Mappings = Context->GetMappings();
	TestEqual(TEXT("Two mappings remain"), Mappings.Num(), 2);
	if (Mappings.Num() == 2)
	{
		TestTrue(TEXT("The second authored mapping is now first"), Mappings[0].Action == SecondAction);
		TestTrue(TEXT("The third authored mapping is now second"), Mappings[1].Action == ThirdAction);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextUnmapAllKeysFromActionPreservesOrderTest, "Input.Contexts.UnmapAllKeysFromActionPreservesAuthoredOrder", ContextTestFlags)

bool FInputContextUnmapAllKeysFromActionPreservesOrderTest::RunTest(const FString& Parameters)
{
	// UnmapAllKeysFromAction removes every mapping of the action and keeps the order of the others (UE-406774).
	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));
	UInputMappingContext* Context =
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	UInputAction* FirstAction =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	UInputAction* SecondAction =
	AND(AnInputAction(Data, TestAction2, EInputActionValueType::Boolean));
	UInputAction* ThirdAction =
	AND(AnInputAction(Data, TestAction3, EInputActionValueType::Boolean));

	Context->MapKey(FirstAction, TestKey);
	Context->MapKey(SecondAction, TestKey2);
	Context->MapKey(FirstAction, TestKey3);
	Context->MapKey(ThirdAction, TestKey);
	Context->MapKey(SecondAction, TestKey3);

	WHEN(Context->UnmapAllKeysFromAction(FirstAction));

	const TArray<FEnhancedActionKeyMapping>& Mappings = Context->GetMappings();
	TestEqual(TEXT("Three mappings remain"), Mappings.Num(), 3);
	if (Mappings.Num() == 3)
	{
		TestTrue(TEXT("The first remaining mapping is the second authored one"), Mappings[0].Action == SecondAction && Mappings[0].Key == TestKey2);
		TestTrue(TEXT("The second remaining mapping is the fourth authored one"), Mappings[1].Action == ThirdAction && Mappings[1].Key == TestKey);
		TestTrue(TEXT("The third remaining mapping is the fifth authored one"), Mappings[2].Action == SecondAction && Mappings[2].Key == TestKey3);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextInputModeFilterTest, "Input.Contexts.InputModeFilterGatesContext", ContextTestFlags)

bool FInputContextInputModeFilterTest::RunTest(const FString& Parameters)
{
	FScopedEnhancedInputDeveloperSettings DeveloperSettings;
	DeveloperSettings.SetEnableInputModeFiltering(true);

	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));

	UTestInputModeMappingContext* Context = NewObject<UTestInputModeMappingContext>(Data.Player, TestContext);
	Context->SetCustomInputModeQuery(FGameplayTagQuery::MakeQuery_MatchTag(ContextTest_InputModeTag()));
	Data.InputContext.Emplace(TestContext, Context);
	Data.Subsystem->AddMappingContext(Context, 0);

	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	{
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->SetInputMode(FGameplayTagContainer(), Options);
	}
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(FInputTestHelper::TestNoTrigger(Data, TestAction));

	WHEN(AKeyIsReleased(Data, TestKey));
	AND(InputIsTicked(Data));
	{
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->AddTagToInputMode(ContextTest_InputModeTag(), Options);
	}
	TestTrue(TEXT("The input mode now has the tag"), Data.Subsystem->GetInputMode().HasTagExact(ContextTest_InputModeTag()));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputContextInputModeFilterOffTest, "Input.Contexts.InputModeFilterOffIgnoresQuery", ContextTestFlags)

bool FInputContextInputModeFilterOffTest::RunTest(const FString& Parameters)
{
	FScopedEnhancedInputDeveloperSettings DeveloperSettings;

	UControllablePlayer& Data =
	GIVEN(ContextTest_APlayer(this));

	{
		// Clear the input mode so that the context query fails if it is evaluated. SetInputMode does nothing while
		// filtering is disabled, so clear it before filtering is disabled.
		DeveloperSettings.SetEnableInputModeFiltering(true);
		FModifyContextOptions Options;
		Options.bForceImmediately = true;
		Data.Subsystem->SetInputMode(FGameplayTagContainer(), Options);
		TestFalse(TEXT("The input mode does not have the tag"), Data.Subsystem->GetInputMode().HasTagExact(ContextTest_InputModeTag()));
		DeveloperSettings.SetEnableInputModeFiltering(false);
	}

	UTestInputModeMappingContext* Context = NewObject<UTestInputModeMappingContext>(Data.Player, TestContext);
	Context->SetCustomInputModeQuery(FGameplayTagQuery::MakeQuery_MatchTag(ContextTest_InputModeTag()));
	Data.InputContext.Emplace(TestContext, Context);
	Data.Subsystem->AddMappingContext(Context, 0);

	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, TestKey));

	WHEN(AKeyIsActuated(Data, TestKey));
	AND(InputIsTicked(Data));
	THEN(PressingKeyTriggersAction(Data, TestAction));

	return true;
}
