// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnhancedPlayerInput.h"
#include "GameplayTagContainer.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputTestFramework.h"
#include "InputTestTypes.h"
#include "Misc/AutomationTest.h"
#include "PlayerMappableKeySettings.h"
#include "UserSettings/EnhancedInputUserSettings.h"

// Tests for player mappable keys beyond the basic map/unmap cases: remapped keys driving actions, key profiles,
// failure reasons and query options.

constexpr auto UserSettingsExtTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;
constexpr auto UserSettingsExtKnownBugTestFlags = UserSettingsExtTestFlags | InputKnownBugTestFlags;

static const FString UserSettingsExtTest_SecondProfileId(TEXT("input.test.profile.second"));

// A player with TestAction (Boolean) mapped to X in TestContext, and TestContext registered with the user settings.
static UControllablePlayer& UserSettingsExtTest_APlayerWithMappableAction(FAutomationTestBase* Test)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());

	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	Test->TestTrue(TEXT("Controllable Player is valid"), Data.IsValid());

	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::X));
	Test->TestTrue(TEXT("Registered the context with the user settings"), Data.UserSettings->RegisterInputMappingContext(FInputTestHelper::FindContext(Data, TestContext)));
	return Data;
}

static FMapPlayerKeyArgs UserSettingsExtTest_MakeArgs(FName MappingName, EPlayerMappableKeySlot Slot, const FKey& NewKey)
{
	FMapPlayerKeyArgs Args;
	Args.MappingName = MappingName;
	Args.Slot = Slot;
	Args.NewKey = NewKey;
	return Args;
}

static UEnhancedPlayerMappableKeyProfile* UserSettingsExtTest_CreateProfile(UControllablePlayer& Data, const FString& ProfileId, bool bSetAsCurrent)
{
	FPlayerMappableKeyProfileCreationArgs Args;
	Args.ProfileStringIdentifier = ProfileId;
	Args.bSetAsCurrentProfile = bSetAsCurrent;
	Args.ProfileType = UEnhancedPlayerMappableKeyProfile::StaticClass();
	return Data.UserSettings->CreateNewKeyProfile(Args);
}

static bool UserSettingsExtTest_HasSingleFailure(const FGameplayTagContainer& FailureReason, const TCHAR* ExpectedTagName)
{
	return FailureReason.Num() == 1 && FailureReason.First().GetTagName() == FName(ExpectedTagName);
}

static bool UserSettingsExtTest_IsTriggeredByKey(UControllablePlayer& Data, const FKey& Key)
{
	AKeyIsActuated(Data, Key);
	InputIsTicked(Data);
	const bool bTriggered = FInputTestHelper::TestTriggered(Data, TestAction);
	AKeyIsReleased(Data, Key);
	InputIsTicked(Data);
	return bTriggered;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsRemappedKeyDrivesActionTest, "Input.PlayerMappableKeys.RemappedKeyDrivesAction", UserSettingsExtTestFlags)

bool FInputUserSettingsRemappedKeyDrivesActionTest::RunTest(const FString& Parameters)
{
	FScopedEnhancedInputDeveloperSettings DeveloperSettings;
	DeveloperSettings.SetEnableUserSettings(true);

	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));
	TestTrue(TEXT("The default key drives the action"), UserSettingsExtTest_IsTriggeredByKey(Data, EKeys::X));

	FGameplayTagContainer FailureReason;
	WHEN(Data.UserSettings->MapPlayerKey(UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::First, EKeys::Z), FailureReason));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	TestTrue(TEXT("Remapping succeeded"), FailureReason.IsEmpty());

	TestTrue(TEXT("The remapped key drives the action"), UserSettingsExtTest_IsTriggeredByKey(Data, EKeys::Z));
	TestFalse(TEXT("The default key no longer drives the action"), UserSettingsExtTest_IsTriggeredByKey(Data, EKeys::X));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsProfileSwitchTest, "Input.PlayerMappableKeys.ProfileSwitchChangesLiveKeys", UserSettingsExtTestFlags)

bool FInputUserSettingsProfileSwitchTest::RunTest(const FString& Parameters)
{
	FScopedEnhancedInputDeveloperSettings DeveloperSettings;
	DeveloperSettings.SetEnableUserSettings(true);

	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));
	const FString FirstProfileId = Data.UserSettings->GetActiveKeyProfileId();

	FGameplayTagContainer FailureReason;
	WHEN(Data.UserSettings->MapPlayerKey(UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::First, EKeys::Z), FailureReason));
	AND(UserSettingsExtTest_CreateProfile(Data, UserSettingsExtTest_SecondProfileId, true));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	TestEqual(TEXT("The second profile is active"), Data.UserSettings->GetActiveKeyProfileId(), UserSettingsExtTest_SecondProfileId);
	TestTrue(TEXT("The second profile uses the default key"), UserSettingsExtTest_IsTriggeredByKey(Data, EKeys::X));
	TestFalse(TEXT("The first profile's key is not live"), UserSettingsExtTest_IsTriggeredByKey(Data, EKeys::Z));

	WHEN(Data.UserSettings->SetActiveKeyProfile(FirstProfileId));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	TestTrue(TEXT("Switching back restores the remapped key"), UserSettingsExtTest_IsTriggeredByKey(Data, EKeys::Z));
	TestFalse(TEXT("Switching back removes the default key"), UserSettingsExtTest_IsTriggeredByKey(Data, EKeys::X));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsMapFailureReasonsTest, "Input.PlayerMappableKeys.MapFailureReasons", UserSettingsExtTestFlags)

bool FInputUserSettingsMapFailureReasonsTest::RunTest(const FString& Parameters)
{
	AddExpectedMessagePlain(TEXT("Failed to map a player key"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));

	{
		FGameplayTagContainer FailureReason;
		Data.UserSettings->MapPlayerKey(UserSettingsExtTest_MakeArgs(TEXT("NoSuchMapping"), EPlayerMappableKeySlot::First, EKeys::Z), FailureReason);
		TestTrue(TEXT("Unknown mapping name"), UserSettingsExtTest_HasSingleFailure(FailureReason, TEXT("InputUserSettings.FailureReasons.NoMappingRowFound")));
	}
	{
		FGameplayTagContainer FailureReason;
		FMapPlayerKeyArgs Args = UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::First, EKeys::Z);
		Args.ProfileIdString = TEXT("no.such.profile");
		Data.UserSettings->MapPlayerKey(Args, FailureReason);
		TestTrue(TEXT("Unknown profile"), UserSettingsExtTest_HasSingleFailure(FailureReason, TEXT("InputUserSettings.FailureReasons.NoKeyProfile")));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsNoneMappingNameTest, "Input.PlayerMappableKeys.NoneMappingNameReportsInvalidName", UserSettingsExtKnownBugTestFlags)

bool FInputUserSettingsNoneMappingNameTest::RunTest(const FString& Parameters)
{
	// Known bug: MapPlayerKey and UnMapPlayerKey guard with FName::IsValid(), which is true for NAME_None, so an empty
	// mapping name is never reported as InvalidMappingName (MapPlayerKey falls through to NoMappingRowFound).
	AddExpectedMessagePlain(TEXT("Failed to map a player key"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));

	FGameplayTagContainer FailureReason;
	WHEN(Data.UserSettings->MapPlayerKey(UserSettingsExtTest_MakeArgs(NAME_None, EPlayerMappableKeySlot::First, EKeys::Z), FailureReason));
	TestTrue(TEXT("An empty mapping name is reported as invalid"), UserSettingsExtTest_HasSingleFailure(FailureReason, TEXT("InputUserSettings.FailureReasons.InvalidMappingName")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsUnmapMissingSlotTest, "Input.PlayerMappableKeys.UnmapMissingSlotReportsNoMatch", UserSettingsExtTestFlags)

bool FInputUserSettingsUnmapMissingSlotTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));

	UInputTestEventCounter* Counter = NewObject<UInputTestEventCounter>(Data.Player);
	Data.UserSettings->OnSettingsChanged.AddUniqueDynamic(Counter, &UInputTestEventCounter::OnSettingsChanged);

	FGameplayTagContainer FailureReason;
	WHEN(Data.UserSettings->UnMapPlayerKey(UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::Fourth, EKeys::Z), FailureReason));
	TestTrue(TEXT("No mapping in that slot"), UserSettingsExtTest_HasSingleFailure(FailureReason, TEXT("InputUserSettings.FailureReasons.NoMatchingMappings")));
	TestEqual(TEXT("A failed unmap does not report a settings change"), Counter->SettingsChangedCount, 0);

	Data.UserSettings->OnSettingsChanged.RemoveAll(Counter);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsSetActiveProfileEdgeTest, "Input.PlayerMappableKeys.SetActiveProfileEdgeCases", UserSettingsExtTestFlags)

bool FInputUserSettingsSetActiveProfileEdgeTest::RunTest(const FString& Parameters)
{
	AddExpectedMessagePlain(TEXT("No profile with name"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 1);

	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));
	const FString ActiveProfileId = Data.UserSettings->GetActiveKeyProfileId();

	TestFalse(TEXT("An unknown profile cannot be equipped"), Data.UserSettings->SetActiveKeyProfile(TEXT("no.such.profile")));
	TestEqual(TEXT("The active profile is unchanged"), Data.UserSettings->GetActiveKeyProfileId(), ActiveProfileId);
	TestFalse(TEXT("Equipping the active profile again reports no change"), Data.UserSettings->SetActiveKeyProfile(ActiveProfileId));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsDuplicateProfileTest, "Input.PlayerMappableKeys.DuplicateProfileReturnsExisting", UserSettingsExtTestFlags)

bool FInputUserSettingsDuplicateProfileTest::RunTest(const FString& Parameters)
{
	AddExpectedMessagePlain(TEXT("already exists"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);

	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));

	UEnhancedPlayerMappableKeyProfile* First = UserSettingsExtTest_CreateProfile(Data, UserSettingsExtTest_SecondProfileId, false);
	const int32 NumProfiles = Data.UserSettings->GetAllAvailableKeyProfiles().Num();
	UEnhancedPlayerMappableKeyProfile* Second = UserSettingsExtTest_CreateProfile(Data, UserSettingsExtTest_SecondProfileId, false);

	TestNotNull(TEXT("The profile was created"), First);
	TestTrue(TEXT("Creating the same id returns the existing profile"), First == Second);
	TestEqual(TEXT("No profile was added"), Data.UserSettings->GetAllAvailableKeyProfiles().Num(), NumProfiles);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsSupportedProfileIdsTest, "Input.PlayerMappableKeys.SupportedProfileIdsFilterMapping", UserSettingsExtTestFlags)

bool FInputUserSettingsSupportedProfileIdsTest::RunTest(const FString& Parameters)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));
	AND(AnInputContextIsAppliedToAPlayer(Data, TestContext, 0));
	UInputAction* Action =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	if (!TestNotNull(TEXT("Action"), Action))
	{
		return false;
	}
	UPlayerMappableKeySettings* KeySettings = Action->GetPlayerMappableKeySettings();
	if (!TestNotNull(TEXT("Player mappable key settings"), KeySettings))
	{
		return false;
	}
	KeySettings->SupportedKeyProfileIds.Add(UserSettingsExtTest_SecondProfileId);
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::X));
	Data.UserSettings->RegisterInputMappingContext(FInputTestHelper::FindContext(Data, TestContext));

	TestNull(TEXT("No live mapping on an unsupported profile"), FInputTestHelper::FindLiveActionMapping(Data, TestAction, EKeys::X));
	const UEnhancedPlayerMappableKeyProfile* DefaultProfile = Data.UserSettings->GetActiveKeyProfile();
	if (!TestNotNull(TEXT("Default key profile"), DefaultProfile))
	{
		return false;
	}
	TestNull(TEXT("No mapping row on an unsupported profile"), DefaultProfile->FindKeyMappingRow(TestAction));

	UEnhancedPlayerMappableKeyProfile* SupportedProfile =
	WHEN(UserSettingsExtTest_CreateProfile(Data, UserSettingsExtTest_SecondProfileId, true));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	TestNotNull(TEXT("Live mapping on the supported profile"), FInputTestHelper::FindLiveActionMapping(Data, TestAction, EKeys::X));
	TestNotNull(TEXT("Mapping row on the supported profile"), SupportedProfile ? SupportedProfile->FindKeyMappingRow(TestAction) : nullptr);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsProfileOverrideMappingsTest, "Input.PlayerMappableKeys.ProfileOverrideMappingsUsedForProfile", UserSettingsExtTestFlags)

bool FInputUserSettingsProfileOverrideMappingsTest::RunTest(const FString& Parameters)
{
	UWorld* World =
	GIVEN(AnEmptyWorld());
	UControllablePlayer& Data =
	AND(AControllablePlayer(World));

	UTestProfileOverrideMappingContext* Context = NewObject<UTestProfileOverrideMappingContext>(Data.Player, TestContext);
	Data.InputContext.Emplace(TestContext, Context);
	Data.Subsystem->AddMappingContext(Context, 0);

	UInputAction* Action =
	AND(AnInputAction(Data, TestAction, EInputActionValueType::Boolean));
	Context->AddProfileOverrideMapping(UserSettingsExtTest_SecondProfileId, Action, EKeys::Y);
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::X));

	TestNotNull(TEXT("The default profile uses the default mappings"), FInputTestHelper::FindLiveActionMapping(Data, TestAction, EKeys::X));
	TestNull(TEXT("The override is not used by the default profile"), FInputTestHelper::FindLiveActionMapping(Data, TestAction, EKeys::Y));

	WHEN(UserSettingsExtTest_CreateProfile(Data, UserSettingsExtTest_SecondProfileId, true));
	AND(ControlMappingsAreRebuiltPreservingState(Data));
	TestNotNull(TEXT("The overriding profile uses its own mappings"), FInputTestHelper::FindLiveActionMapping(Data, TestAction, EKeys::Y));
	TestNull(TEXT("The overriding profile replaces the default mappings"), FInputTestHelper::FindLiveActionMapping(Data, TestAction, EKeys::X));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsQueryOptionsTest, "Input.PlayerMappableKeys.QueryOptionsFilter", UserSettingsExtTestFlags)

bool FInputUserSettingsQueryOptionsTest::RunTest(const FString& Parameters)
{
	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::Gamepad_FaceButton_Bottom));
	// Register again so the second mapping gets a row entry (registration happens once per context).
	Data.UserSettings->UnregisterInputMappingContext(FInputTestHelper::FindContext(Data, TestContext));
	Data.UserSettings->RegisterInputMappingContext(FInputTestHelper::FindContext(Data, TestContext));

	const UEnhancedPlayerMappableKeyProfile* Profile = Data.UserSettings->GetActiveKeyProfile();
	if (!TestNotNull(TEXT("Active key profile"), Profile))
	{
		return false;
	}

	FPlayerMappableKeyQueryOptions GamepadQuery;
	GamepadQuery.MappingName = TestAction;
	GamepadQuery.KeyToMatch = EKeys::Gamepad_FaceButton_Right;
	GamepadQuery.bMatchBasicKeyTypes = true;
	TArray<FKey> Keys;
	Profile->QueryPlayerMappedKeys(GamepadQuery, Keys);
	TestEqual(TEXT("Only the gamepad key matches a gamepad query"), Keys.Num(), 1);
	TestTrue(TEXT("The gamepad key is returned"), Keys.Contains(EKeys::Gamepad_FaceButton_Bottom));

	FPlayerMappableKeyQueryOptions SlotQuery;
	SlotQuery.MappingName = TestAction;
	SlotQuery.SlotToMatch = EPlayerMappableKeySlot::Second;
	Profile->QueryPlayerMappedKeys(SlotQuery, Keys);
	TestEqual(TEXT("One key in the second slot"), Keys.Num(), 1);
	TestTrue(TEXT("The second authored mapping is in the second slot"), Keys.Contains(EKeys::Gamepad_FaceButton_Bottom));

	TArray<FName> MappingNames;
	Profile->GetMappingNamesForKey(EKeys::X, MappingNames);
	TestTrue(TEXT("The default key reports the mapping"), MappingNames.Contains(TestAction));

	FGameplayTagContainer FailureReason;
	WHEN(Data.UserSettings->MapPlayerKey(UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::First, EKeys::Z), FailureReason));
	Profile->GetMappingNamesForKey(EKeys::X, MappingNames);
	TestEqual(TEXT("The replaced key no longer reports the mapping"), MappingNames.Num(), 0);
	Profile->GetMappingNamesForKey(EKeys::Z, MappingNames);
	TestTrue(TEXT("The new key reports the mapping"), MappingNames.Contains(TestAction));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsRowHashStableTest, "Input.PlayerMappableKeys.RowHashStableAfterRemap", UserSettingsExtKnownBugTestFlags)

bool FInputUserSettingsRowHashStableTest::RunTest(const FString& Parameters)
{
	// Known bug: FKeyMappingRow::Mappings is a TSet hashed on the current key, but MapPlayerKey changes the current
	// key of the stored element in place, so the set can no longer find that element.
	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));

	FGameplayTagContainer FailureReason;
	const FMapPlayerKeyArgs Args = UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::First, EKeys::Z);
	WHEN(Data.UserSettings->MapPlayerKey(Args, FailureReason));

	UEnhancedPlayerMappableKeyProfile* Profile = Data.UserSettings->GetActiveKeyProfile();
	if (!TestNotNull(TEXT("Active key profile"), Profile))
	{
		return false;
	}
	const FKeyMappingRow* Row = Profile->FindKeyMappingRow(TestAction);
	const FPlayerKeyMapping* Mapping = Profile->FindKeyMapping(Args);
	if (!TestNotNull(TEXT("Mapping row"), Row) || !TestNotNull(TEXT("Remapped mapping"), Mapping))
	{
		return false;
	}

	TestEqual(TEXT("The mapping was remapped"), Mapping->GetCurrentKey(), EKeys::Z);
	TestTrue(TEXT("The row's set still finds the remapped mapping"), Row->Mappings.Contains(*Mapping));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputUserSettingsResetRowBroadcastsOnceTest, "Input.PlayerMappableKeys.ResetRowBroadcastsOnce", UserSettingsExtKnownBugTestFlags)

bool FInputUserSettingsResetRowBroadcastsOnceTest::RunTest(const FString& Parameters)
{
	// Known bug: ResetAllPlayerKeysInRow broadcasts OnSettingsChanged once per changed mapping, so listeners rebuild
	// their mappings once per slot.
	UControllablePlayer& Data =
	GIVEN(UserSettingsExtTest_APlayerWithMappableAction(this));
	AND(AnActionIsMappedToAKey(Data, TestContext, TestAction, EKeys::Y));
	Data.UserSettings->UnregisterInputMappingContext(FInputTestHelper::FindContext(Data, TestContext));
	Data.UserSettings->RegisterInputMappingContext(FInputTestHelper::FindContext(Data, TestContext));

	FGameplayTagContainer FailureReason;
	Data.UserSettings->MapPlayerKey(UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::First, EKeys::Z), FailureReason);
	Data.UserSettings->MapPlayerKey(UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::Second, EKeys::Q), FailureReason);
	TestTrue(TEXT("Both slots were remapped"), FailureReason.IsEmpty());

	UInputTestEventCounter* Counter = NewObject<UInputTestEventCounter>(Data.Player);
	Data.UserSettings->OnSettingsChanged.AddUniqueDynamic(Counter, &UInputTestEventCounter::OnSettingsChanged);

	WHEN(Data.UserSettings->ResetAllPlayerKeysInRow(UserSettingsExtTest_MakeArgs(TestAction, EPlayerMappableKeySlot::Unspecified, EKeys::Invalid), FailureReason));
	TestEqual(TEXT("Resetting a row reports one settings change"), Counter->SettingsChangedCount, 1);

	Data.UserSettings->OnSettingsChanged.RemoveAll(Counter);
	return true;
}
