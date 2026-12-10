// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameSettingAction.h"
#include "GameSettingCollection.h"
#include "GameSettingFilterState.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::GameSettings::Tests
{
	constexpr EAutomationTestFlags SearchTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter;

	UGameSettingAction* MakeTestSetting(const TCHAR* DevName, const TCHAR* DisplayName, const TCHAR* DescriptionRichText = TEXT(""))
	{
		UGameSettingAction* Setting = NewObject<UGameSettingAction>();
		Setting->SetDevName(DevName);
		Setting->SetDisplayName(FText::FromString(DisplayName));
		Setting->SetDescriptionRichText(FText::FromString(DescriptionRichText));
		return Setting;
	}

	template <typename CollectionT = UGameSettingCollection>
	CollectionT* MakeTestCollection(const TCHAR* DevName, const TCHAR* DisplayName)
	{
		CollectionT* Collection = NewObject<CollectionT>();
		Collection->SetDevName(DevName);
		Collection->SetDisplayName(FText::FromString(DisplayName));
		return Collection;
	}

	FGameSettingFilterState MakeSearchState(const TCHAR* SearchText)
	{
		FGameSettingFilterState FilterState;
		FilterState.SetSearchText(SearchText);
		return FilterState;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameSettingSearchNameMatchingTest, "GameSettings.Search.NameMatching", UE::GameSettings::Tests::SearchTestFlags)
bool FGameSettingSearchNameMatchingTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameSettings::Tests;

	UGameSettingAction* Setting = MakeTestSetting(TEXT("Brightness"), TEXT("Brightness"));

	TestTrue(TEXT("Lowercase substring matches the display name"), MakeSearchState(TEXT("bright")).DoesSettingPassFilter(*Setting));
	TestTrue(TEXT("Matching is case-insensitive"), MakeSearchState(TEXT("BRIGHT")).DoesSettingPassFilter(*Setting));
	TestTrue(TEXT("Any substring matches, not just prefixes"), MakeSearchState(TEXT("ness")).DoesSettingPassFilter(*Setting));
	TestTrue(TEXT("An empty search matches everything"), FGameSettingFilterState().DoesSettingPassFilter(*Setting));
	TestFalse(TEXT("Unrelated text doesn't match"), MakeSearchState(TEXT("contrast")).DoesSettingPassFilter(*Setting));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameSettingSearchMultiTokenMatchingTest, "GameSettings.Search.MultiTokenMatching", UE::GameSettings::Tests::SearchTestFlags)
bool FGameSettingSearchMultiTokenMatchingTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameSettings::Tests;

	UGameSettingAction* Setting = MakeTestSetting(TEXT("MouseSensitivity"), TEXT("Mouse Sensitivity"));

	TestTrue(TEXT("Incomplete word-prefix tokens match"), MakeSearchState(TEXT("mou sens")).DoesSettingPassFilter(*Setting));
	TestTrue(TEXT("Token order doesn't matter"), MakeSearchState(TEXT("sens mou")).DoesSettingPassFilter(*Setting));
	TestFalse(TEXT("Every token must match"), MakeSearchState(TEXT("mouse gamepad")).DoesSettingPassFilter(*Setting));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameSettingSearchDescriptionMatchingTest, "GameSettings.Search.DescriptionMatching", UE::GameSettings::Tests::SearchTestFlags)
bool FGameSettingSearchDescriptionMatchingTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameSettings::Tests;

	UGameSettingAction* Setting = MakeTestSetting(TEXT("ColorBlindMode"), TEXT("Color Blind Mode"), TEXT("Adjusts how <strong>vivid</> colors appear."));

	TestTrue(TEXT("Description text matches"), MakeSearchState(TEXT("colors")).DoesSettingPassFilter(*Setting));
	TestTrue(TEXT("Rich text markup is stripped before matching"), MakeSearchState(TEXT("vivid")).DoesSettingPassFilter(*Setting));
	TestFalse(TEXT("Markup tags themselves aren't searchable"), MakeSearchState(TEXT("strong")).DoesSettingPassFilter(*Setting));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameSettingSearchAncestorMatchingTest, "GameSettings.Search.AncestorMatching", UE::GameSettings::Tests::SearchTestFlags)
bool FGameSettingSearchAncestorMatchingTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameSettings::Tests;

	UGameSettingCollection* VideoCollection = MakeTestCollection(TEXT("VideoCollection"), TEXT("Video"));
	UGameSettingAction* Setting = MakeTestSetting(TEXT("Brightness"), TEXT("Brightness"));
	VideoCollection->AddSetting(Setting);

	TestTrue(TEXT("A setting matches its ancestor collection's name"), MakeSearchState(TEXT("video")).DoesSettingPassFilter(*Setting));
	TestTrue(TEXT("Tokens can match across the ancestor chain and the setting name"), MakeSearchState(TEXT("video bright")).DoesSettingPassFilter(*Setting));
	TestFalse(TEXT("Unrelated categories don't match"), MakeSearchState(TEXT("audio")).DoesSettingPassFilter(*Setting));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameSettingSearchCollectionTraversalTest, "GameSettings.Search.CollectionTraversal", UE::GameSettings::Tests::SearchTestFlags)
bool FGameSettingSearchCollectionTraversalTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameSettings::Tests;

	UGameSettingCollection* RootCollection = MakeTestCollection(TEXT("RootCollection"), TEXT("Settings"));

	UGameSettingCollection* VideoCollection = MakeTestCollection(TEXT("VideoCollection"), TEXT("Video"));
	UGameSettingAction* Brightness = MakeTestSetting(TEXT("Brightness"), TEXT("Brightness"));
	VideoCollection->AddSetting(Brightness);
	RootCollection->AddSetting(VideoCollection);

	UGameSettingCollection* AudioCollection = MakeTestCollection(TEXT("AudioCollection"), TEXT("Audio"));
	UGameSettingAction* MasterVolume = MakeTestSetting(TEXT("MasterVolume"), TEXT("Master Volume"));
	AudioCollection->AddSetting(MasterVolume);
	RootCollection->AddSetting(AudioCollection);

	{
		TArray<UGameSetting*> Results;
		RootCollection->GetSettingsForFilter(MakeSearchState(TEXT("bright")), Results);

		TestTrue(TEXT("The matching setting is returned"), Results.Contains(Brightness));
		TestTrue(TEXT("The matching setting's group header is returned"), Results.Contains(VideoCollection));
		TestFalse(TEXT("Non-matching settings are filtered out"), Results.Contains(MasterVolume));
		TestFalse(TEXT("Groups with no matching settings are filtered out"), Results.Contains(AudioCollection));
	}

	{
		TArray<UGameSetting*> Results;
		RootCollection->GetSettingsForFilter(MakeSearchState(TEXT("nothing matches this")), Results);
		TestTrue(TEXT("A search matching nothing returns no settings"), Results.IsEmpty());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGameSettingSearchNestedPagesTest, "GameSettings.Search.NestedPages", UE::GameSettings::Tests::SearchTestFlags)
bool FGameSettingSearchNestedPagesTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameSettings::Tests;

	UGameSettingCollection* RootCollection = MakeTestCollection(TEXT("RootCollection"), TEXT("Settings"));
	UGameSettingCollectionPage* BindingsPage = MakeTestCollection<UGameSettingCollectionPage>(TEXT("KeyboardBindingsPage"), TEXT("Keyboard Bindings"));
	BindingsPage->SetNavigationText(FText::FromString(TEXT("Edit")));
	UGameSettingAction* JumpBinding = MakeTestSetting(TEXT("JumpBinding"), TEXT("Jump"));
	BindingsPage->AddSetting(JumpBinding);
	RootCollection->AddSetting(BindingsPage);

	{
		TArray<UGameSetting*> Results;
		FGameSettingFilterState FilterState = MakeSearchState(TEXT("jump"));
		RootCollection->GetSettingsForFilter(FilterState, Results);
		TestFalse(TEXT("Settings on nested pages are hidden by default"), Results.Contains(JumpBinding));
	}

	{
		TArray<UGameSetting*> Results;
		FGameSettingFilterState FilterState = MakeSearchState(TEXT("jump"));
		FilterState.bIncludeNestedPages = true;
		RootCollection->GetSettingsForFilter(FilterState, Results);
		TestTrue(TEXT("Settings on nested pages are searchable when nested pages are included"), Results.Contains(JumpBinding));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
