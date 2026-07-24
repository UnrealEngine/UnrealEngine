// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestRunnerUITests.h"
#include "ModularTestRunnerUICore.h"
#include "ModularTestViewModel.h"
#include "TestItems.h"
#include "TestItemDetails.h"
#include "ModularTestConfig.h"
#include "MTFAutomationShim.h"
#include "Containers/VersePath.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FilterCollection.h"
#include "Misc/Guid.h"
#include "Misc/TextFilter.h"
#include "Modules/ModuleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularTestRunnerUITests)

IMPLEMENT_MODULE(FDefaultModuleImpl, ModularTestRunnerUITests)

TSubclassOf<UModularTestSuite> UModularTestRunnerUISmokeTest::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUISmokeTest::RunTest_Implementation(UModularTestSuite* Suite)
{
	AssertEqual_String(TEXT("Broadcast key replaces spaces with underscores"), ModularTestRunnerUICore::MakeBroadcastKey(TEXT("Plugin Suite Test")), TEXT("Plugin_Suite_Test"));

	AssertEqual_String(TEXT("Broadcast key without spaces is unchanged"), ModularTestRunnerUICore::MakeBroadcastKey(TEXT("PluginSuiteTest")), TEXT("PluginSuiteTest"));
}

FString UModularTestRunnerUITaggedSmoke::GetTags_Implementation() const
{
	return TEXT("[Smoke]");
}

void UModularTestRunnerUITaggedSmoke::RunTest_Implementation(UModularTestSuite* Suite)
{
}

FString UModularTestRunnerUITaggedSlow::GetTags_Implementation() const
{
	return TEXT("[Slow]");
}

void UModularTestRunnerUITaggedSlow::RunTest_Implementation(UModularTestSuite* Suite)
{
}

FString UModularTestRunnerUITaggedSmokeFast::GetTags_Implementation() const
{
	return TEXT("[Smoke][Fast]");
}

void UModularTestRunnerUITaggedSmokeFast::RunTest_Implementation(UModularTestSuite* Suite)
{
}

#if WITH_MODULAR_TEST_RUNNER

namespace
{
	FModularTestConfig MakeConfigWithCompanions(const TArray<FString>& CompanionNames)
	{
		FModularTestConfig Config;

		for (const FString& CompanionName : CompanionNames)
		{
			FModularTestConfigEntry Entry;
			Entry.TestPlugin = FModularTestUnresolvedPluginRef(CompanionName);
			Config.Entries.Add(Entry);
		}

		return Config;
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

TSubclassOf<UModularTestSuite> UModularTestRunnerUIClassificationSpec::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUIClassificationSpec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	Describe(TEXT("ClassifyParentMountStates"), [this]()
	{
		It(TEXT("Classify_InListIsMounted"), [this]()
		{
			const TArray<FString> RegisteredParents = { TEXT("ParentInList") };

			TMap<FString, FModularTestConfig> ConfigsByParent;
			ConfigsByParent.Add(TEXT("ParentInList"), MakeConfigWithCompanions({ TEXT("SomeCompanion") }));

			const TSet<FModularTestUnresolvedPluginRef> EmptyMountedRefSet;
			const TFunction<bool(const FModularTestConfig&)> NeverHasCompanion = [](const FModularTestConfig&)
			{
				return false;
			};

			const TMap<FString, EPluginMountState> States = ModularTestRunnerUICore::ClassifyParentMountStates(RegisteredParents, ConfigsByParent, EmptyMountedRefSet, NeverHasCompanion);

			const EPluginMountState* State = States.Find(TEXT("ParentInList"));
			TEST_ASSERT_TRUE(TEXT("Registered parent classifies as Mounted regardless of mounted-ref or companion state"), State != nullptr && *State == EPluginMountState::Mounted);
		});

		It(TEXT("Classify_AbsentWithMountedCompanion_Mounted"), [this]()
		{
			const TArray<FString> RegisteredParents;

			TMap<FString, FModularTestConfig> ConfigsByParent;
			ConfigsByParent.Add(TEXT("AbsentParent"), MakeConfigWithCompanions({ TEXT("AbsentCompanion") }));

			const FModularTestUnresolvedPluginRef ParentRef(TEXT("AbsentParent"));
			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet = { ParentRef };

			const TSet<FString> MountedCompanions = { TEXT("AbsentCompanion") };
			const TFunction<bool(const FModularTestConfig&)> HasMountedCompanion = [&MountedCompanions](const FModularTestConfig& Config)
			{
				for (const FModularTestConfigEntry& Entry : Config.Entries)
				{
					if (MountedCompanions.Contains(Entry.TestPlugin.ToString()))
					{
						return true;
					}
				}

				return false;
			};

			const TMap<FString, EPluginMountState> States = ModularTestRunnerUICore::ClassifyParentMountStates(RegisteredParents, ConfigsByParent, MountedRefSet, HasMountedCompanion);

			const EPluginMountState* State = States.Find(TEXT("AbsentParent"));
			TEST_ASSERT_TRUE(TEXT("List-absent parent with a mounted companion classifies as Mounted"), State != nullptr && *State == EPluginMountState::Mounted);
		});

		It(TEXT("Classify_AbsentNoCompanion_MountFailed"), [this]()
		{
			const TArray<FString> RegisteredParents;

			TMap<FString, FModularTestConfig> ConfigsByParent;
			ConfigsByParent.Add(TEXT("AbsentParent"), MakeConfigWithCompanions({ TEXT("FirstCompanion"), TEXT("SecondCompanion") }));

			const FModularTestUnresolvedPluginRef ParentRef(TEXT("AbsentParent"));
			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet = { ParentRef };

			// The mounted-companion check is per parent config, not per entry.
			const TSet<FString> MountedCompanions;
			const TFunction<bool(const FModularTestConfig&)> HasMountedCompanion = [&MountedCompanions](const FModularTestConfig& Config)
			{
				for (const FModularTestConfigEntry& Entry : Config.Entries)
				{
					if (MountedCompanions.Contains(Entry.TestPlugin.ToString()))
					{
						return true;
					}
				}

				return false;
			};

			const TMap<FString, EPluginMountState> States = ModularTestRunnerUICore::ClassifyParentMountStates(RegisteredParents, ConfigsByParent, MountedRefSet, HasMountedCompanion);

			const EPluginMountState* State = States.Find(TEXT("AbsentParent"));
			TEST_ASSERT_TRUE(TEXT("List-absent parent in the mounted set with no mounted companion classifies as MountFailed"), State != nullptr && *State == EPluginMountState::MountFailed);
		});
	});

	Describe(TEXT("BuildParentLogMessages"), [this]()
	{
		It(TEXT("Messages_SkipReasonsJoinPerParentEntry"), [this]()
		{
			const FModularTestUnresolvedPluginRef ParentRef(TEXT("MountedParent"));

			TSharedPtr<FTestItemBase> Root = MakeShared<FPluginItem>(TEXT("MountedParent"), EPluginMountState::Mounted, ParentRef, true);
			const TArray<TSharedPtr<FTestItemBase>> RootItems = { Root };

			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet = { ParentRef };

			TMap<FString, FModularTestConfig> ConfigsByParent;
			ConfigsByParent.Add(TEXT("MountedParent"), MakeConfigWithCompanions({ TEXT("CompanionA"), TEXT("CompanionB") }));

			TMap<FString, FString> CompanionSkipReasons;
			CompanionSkipReasons.Add(TEXT("CompanionA"), TEXT("no tests discovered"));

			ModularTestRunnerUICore::BuildParentLogMessages(RootItems, MountedRefSet, ConfigsByParent, CompanionSkipReasons);

			const TArray<TSharedRef<FTestLogMessage>> Messages = Root->GetMessageLogs();
			TEST_REQUIRE_EQUAL_INT(TEXT("Only the skipped entry logs a message"), Messages.Num(), 1);

			TEST_ASSERT_TRUE(TEXT("Skip message is a Warning"), Messages[0]->Type == EAutomationEventType::Warning);
			TEST_ASSERT_TRUE(TEXT("Skip message names the skipped companion and its reason"), Messages[0]->Text.Contains(TEXT("CompanionA")) && Messages[0]->Text.Contains(TEXT("no tests discovered")));
			TEST_ASSERT_FALSE(TEXT("Companion without a skip reason is not logged"), Messages[0]->Text.Contains(TEXT("CompanionB")));
		});

		It(TEXT("Messages_MountFailedNoReason_Generic"), [this]()
		{
			const FModularTestUnresolvedPluginRef ParentRef(TEXT("FailedParent"));

			TSharedPtr<FTestItemBase> Root = MakeShared<FPluginItem>(TEXT("FailedParent"), EPluginMountState::MountFailed, ParentRef, true);
			const TArray<TSharedPtr<FTestItemBase>> RootItems = { Root };

			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet = { ParentRef };

			TMap<FString, FModularTestConfig> ConfigsByParent;
			ConfigsByParent.Add(TEXT("FailedParent"), MakeConfigWithCompanions({ TEXT("FailedCompanion") }));

			const TMap<FString, FString> NoSkipReasons;

			ModularTestRunnerUICore::BuildParentLogMessages(RootItems, MountedRefSet, ConfigsByParent, NoSkipReasons);

			const TArray<TSharedRef<FTestLogMessage>> Messages = Root->GetMessageLogs();
			TEST_REQUIRE_EQUAL_INT(TEXT("Mount failure with no companion reason logs one generic line"), Messages.Num(), 1);

			TEST_ASSERT_TRUE(TEXT("Generic mount-failure message is an Error"), Messages[0]->Type == EAutomationEventType::Error);
			TEST_ASSERT_EQUAL_STRING(TEXT("Generic mount-failure text"), Messages[0]->Text, TEXT("No resolver could load this plugin's test companions."));
		});

		It(TEXT("Messages_UnmountedParentsUntouched"), [this]()
		{
			const FModularTestUnresolvedPluginRef ParentRef(TEXT("UnmountedParent"));

			TSharedPtr<FTestItemBase> Root = MakeShared<FPluginItem>(TEXT("UnmountedParent"), EPluginMountState::Unmounted, ParentRef, true);
			const TArray<TSharedPtr<FTestItemBase>> RootItems = { Root };

			// A skip reason that would fire if the parent were processed proves the empty mounted set is the gate that spares it.
			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet;

			TMap<FString, FModularTestConfig> ConfigsByParent;
			ConfigsByParent.Add(TEXT("UnmountedParent"), MakeConfigWithCompanions({ TEXT("WouldSkipCompanion") }));

			TMap<FString, FString> CompanionSkipReasons;
			CompanionSkipReasons.Add(TEXT("WouldSkipCompanion"), TEXT("would have logged if touched"));

			ModularTestRunnerUICore::BuildParentLogMessages(RootItems, MountedRefSet, ConfigsByParent, CompanionSkipReasons);

			TEST_ASSERT_TRUE(TEXT("List-absent parent gets no messages"), Root->GetMessageLogs().IsEmpty());
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}

#if WITH_MODULAR_TEST_RUNNER

namespace
{
	struct FTestTree
	{
		TSharedPtr<FTestItemBase> Plugin;
		TSharedPtr<FTestItemBase> Suite;
		TSharedPtr<FTestItemBase> Test;
	};

	FTestTree BuildPluginSuiteTestTree(const FString& PluginName, EPluginMountState MountState, const FModularTestUnresolvedPluginRef& Ref, const UModularTestSuite* Suite, const UModularTest* Test)
	{
		FTestTree Tree;
		Tree.Plugin = MakeShared<FPluginItem>(PluginName, MountState, Ref, true);
		Tree.Suite = MakeShared<FSuiteItem>(PluginName, Suite);
		Tree.Test = MakeShared<FTestCaseItem>(PluginName, Suite, Test);

		Tree.Suite->AddChild(Tree.Test);
		Tree.Plugin->AddChild(Tree.Suite);

		return Tree;
	}

	TSharedPtr<FTestItemBase> BuildLoggedPlugin(const FString& PluginName, EPluginMountState MountState, const FModularTestUnresolvedPluginRef& Ref, const FString& LogText)
	{
		TSharedPtr<FTestItemBase> Plugin = MakeShared<FPluginItem>(PluginName, MountState, Ref, true);
		Plugin->AddMessageLog(FTestLogMessage{ LogText, EAutomationEventType::Info });

		return Plugin;
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

TSubclassOf<UModularTestSuite> UModularTestRunnerUIStateSpec::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUIStateSpec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	Describe(TEXT("FPluginItemMountState"), [this]()
	{
		It(TEXT("MountState_MountingRecordsPrior_Unmounted"), [this]()
		{
			const FModularTestUnresolvedPluginRef Ref(TEXT("Plugin"));
			FPluginItem Plugin(TEXT("Plugin"), EPluginMountState::MountFailed, Ref, true);

			// A non-Mounting transition must not record the rollback target; only entering Mounting captures it.
			Plugin.SetMountState(EPluginMountState::Unmounted);
			Plugin.SetMountState(EPluginMountState::Mounting);

			TEST_ASSERT_TRUE(TEXT("Entering Mounting reports the Mounting state"), Plugin.GetMountState() == EPluginMountState::Mounting);

			Plugin.ResetMountStateToPrior();
			TEST_ASSERT_TRUE(TEXT("Reset restores the Unmounted state captured when mounting began, not the constructed MountFailed"), Plugin.GetMountState() == EPluginMountState::Unmounted);
		});

		It(TEXT("MountState_MountingRecordsPrior_MountFailed"), [this]()
		{
			const FModularTestUnresolvedPluginRef Ref(TEXT("Plugin"));
			FPluginItem Plugin(TEXT("Plugin"), EPluginMountState::Unmounted, Ref, true);

			Plugin.SetMountState(EPluginMountState::MountFailed);
			Plugin.SetMountState(EPluginMountState::Mounting);

			TEST_ASSERT_TRUE(TEXT("Entering Mounting reports the Mounting state"), Plugin.GetMountState() == EPluginMountState::Mounting);

			Plugin.ResetMountStateToPrior();
			TEST_ASSERT_TRUE(TEXT("Reset restores the MountFailed state captured when mounting began, not the constructed Unmounted"), Plugin.GetMountState() == EPluginMountState::MountFailed);
		});

		It(TEXT("MountState_CanMountTruthTable"), [this]()
		{
			const FModularTestUnresolvedPluginRef Ref(TEXT("Plugin"));
			FPluginItem Plugin(TEXT("Plugin"), EPluginMountState::Unmounted, Ref, true);

			TEST_ASSERT_TRUE(TEXT("Unmounted can mount"), Plugin.CanMount());

			Plugin.SetMountState(EPluginMountState::Mounting);
			TEST_ASSERT_FALSE(TEXT("Mounting cannot mount"), Plugin.CanMount());

			Plugin.SetMountState(EPluginMountState::Mounted);
			TEST_ASSERT_FALSE(TEXT("Mounted cannot mount"), Plugin.CanMount());

			Plugin.SetMountState(EPluginMountState::MountFailed);
			TEST_ASSERT_TRUE(TEXT("MountFailed can mount"), Plugin.CanMount());
		});
	});

	Describe(TEXT("ApplyPreservedState"), [this]()
	{
		It(TEXT("Preserve_TestStateSurvivesRebuildByPathKey"), [this]()
		{
			UModularTestRunnerUISuite* Suite = NewObject<UModularTestRunnerUISuite>();
			UModularTestRunnerUISmokeTest* Test = NewObject<UModularTestRunnerUISmokeTest>();

			const FModularTestUnresolvedPluginRef Ref(TEXT("Plugin"));
			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet = { Ref };

			FTestTree Old = BuildPluginSuiteTestTree(TEXT("Plugin"), EPluginMountState::Mounted, Ref, Suite, Test);
			Old.Test->SetChecked(false);
			Old.Test->SetStatus(EAutomationState::Fail);
			Old.Test->AddMessageLog(FTestLogMessage{ TEXT("test failure detail"), EAutomationEventType::Error });

			const ModularTestRunnerUICore::FPreservedTreeState Preserved = ModularTestRunnerUICore::CapturePreservedState({ Old.Plugin });

			FTestTree Fresh = BuildPluginSuiteTestTree(TEXT("Plugin"), EPluginMountState::Mounted, Ref, Suite, Test);
			ModularTestRunnerUICore::ApplyPreservedState({ Fresh.Plugin }, Preserved, MountedRefSet);

			TEST_ASSERT_FALSE(TEXT("Preserved unchecked state survives the rebuild"), Fresh.Test->IsChecked());
			TEST_ASSERT_TRUE(TEXT("Preserved Fail status survives the rebuild"), Fresh.Test->GetStatus() == EAutomationState::Fail);

			const TArray<TSharedRef<FTestLogMessage>> Messages = Fresh.Test->GetMessageLogs();
			TEST_REQUIRE_EQUAL_INT(TEXT("Preserved log survives the rebuild"), Messages.Num(), 1);
			TEST_ASSERT_EQUAL_STRING(TEXT("Preserved log text is intact"), Messages[0]->Text, TEXT("test failure detail"));
		});

		It(TEXT("Preserve_PluginSuiteStateRecomputedNotForced"), [this]()
		{
			UModularTestRunnerUISuite* Suite = NewObject<UModularTestRunnerUISuite>();
			UModularTestRunnerUISmokeTest* Test = NewObject<UModularTestRunnerUISmokeTest>();

			const FModularTestUnresolvedPluginRef Ref(TEXT("Plugin"));
			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet = { Ref };

			FTestTree Old = BuildPluginSuiteTestTree(TEXT("Plugin"), EPluginMountState::Mounted, Ref, Suite, Test);
			Old.Test->SetChecked(false);
			Old.Test->SetStatus(EAutomationState::Fail);

			const ModularTestRunnerUICore::FPreservedTreeState Preserved = ModularTestRunnerUICore::CapturePreservedState({ Old.Plugin });

			FTestTree Fresh = BuildPluginSuiteTestTree(TEXT("Plugin"), EPluginMountState::Mounted, Ref, Suite, Test);

			TEST_ASSERT_TRUE(TEXT("Fresh plugin defaults to Checked from its default children"), Fresh.Plugin->GetCheckState() == ECheckBoxState::Checked);
			TEST_ASSERT_TRUE(TEXT("Fresh plugin defaults to NotRun from its default children"), Fresh.Plugin->GetStatus() == EAutomationState::NotRun);

			ModularTestRunnerUICore::ApplyPreservedState({ Fresh.Plugin }, Preserved, MountedRefSet);

			TEST_ASSERT_FALSE(TEXT("Child test restored to unchecked"), Fresh.Test->IsChecked());
			TEST_ASSERT_TRUE(TEXT("Child test restored to Fail"), Fresh.Test->GetStatus() == EAutomationState::Fail);

			TEST_ASSERT_TRUE(TEXT("Plugin check state recomputes to Unchecked from the restored child"), Fresh.Plugin->GetCheckState() == ECheckBoxState::Unchecked);
			TEST_ASSERT_TRUE(TEXT("Plugin status recomputes to Fail from the restored child"), Fresh.Plugin->GetStatus() == EAutomationState::Fail);
			TEST_ASSERT_TRUE(TEXT("Suite check state recomputes to Unchecked from the restored child"), Fresh.Suite->GetCheckState() == ECheckBoxState::Unchecked);
			TEST_ASSERT_TRUE(TEXT("Suite status recomputes to Fail from the restored child"), Fresh.Suite->GetStatus() == EAutomationState::Fail);
		});

		It(TEXT("Preserve_PathKeyMissImpliesDefaults"), [this]()
		{
			UModularTestRunnerUISuite* Suite = NewObject<UModularTestRunnerUISuite>();
			UModularTestRunnerUISmokeTest* Test = NewObject<UModularTestRunnerUISmokeTest>();

			const FModularTestUnresolvedPluginRef OldRef(TEXT("PluginOld"));
			FTestTree Old = BuildPluginSuiteTestTree(TEXT("PluginOld"), EPluginMountState::Mounted, OldRef, Suite, Test);
			Old.Test->SetChecked(false);
			Old.Test->SetStatus(EAutomationState::Fail);
			Old.Test->AddMessageLog(FTestLogMessage{ TEXT("stale detail"), EAutomationEventType::Error });

			const ModularTestRunnerUICore::FPreservedTreeState Preserved = ModularTestRunnerUICore::CapturePreservedState({ Old.Plugin });

			// A different plugin segment gives every fresh row a PathKey that the preserved map cannot hit.
			const FModularTestUnresolvedPluginRef FreshRef(TEXT("PluginNew"));
			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet = { FreshRef };

			FTestTree Fresh = BuildPluginSuiteTestTree(TEXT("PluginNew"), EPluginMountState::Mounted, FreshRef, Suite, Test);
			ModularTestRunnerUICore::ApplyPreservedState({ Fresh.Plugin }, Preserved, MountedRefSet);

			TEST_ASSERT_TRUE(TEXT("Unmatched key leaves the default checked state"), Fresh.Test->IsChecked());
			TEST_ASSERT_TRUE(TEXT("Unmatched key leaves the default NotRun status"), Fresh.Test->GetStatus() == EAutomationState::NotRun);
			TEST_ASSERT_TRUE(TEXT("Unmatched key leaves the log empty"), Fresh.Test->GetMessageLogs().IsEmpty());
		});

		It(TEXT("Preserve_PluginLogRestoreOnlyMountedAndStillReferenced"), [this]()
		{
			const FModularTestUnresolvedPluginRef MountedReferencedRef(TEXT("MountedReferenced"));
			const FModularTestUnresolvedPluginRef MountedUnreferencedRef(TEXT("MountedUnreferenced"));
			const FModularTestUnresolvedPluginRef FailedReferencedRef(TEXT("FailedReferenced"));

			TSharedPtr<FTestItemBase> OldMountedReferenced = BuildLoggedPlugin(TEXT("MountedReferenced"), EPluginMountState::Mounted, MountedReferencedRef, TEXT("mount note"));
			TSharedPtr<FTestItemBase> OldMountedUnreferenced = BuildLoggedPlugin(TEXT("MountedUnreferenced"), EPluginMountState::Mounted, MountedUnreferencedRef, TEXT("mount note"));
			TSharedPtr<FTestItemBase> OldFailedReferenced = BuildLoggedPlugin(TEXT("FailedReferenced"), EPluginMountState::Mounted, FailedReferencedRef, TEXT("mount note"));

			const ModularTestRunnerUICore::FPreservedTreeState Preserved = ModularTestRunnerUICore::CapturePreservedState({ OldMountedReferenced, OldMountedUnreferenced, OldFailedReferenced });

			const TSet<FModularTestUnresolvedPluginRef> MountedRefSet = { MountedReferencedRef, FailedReferencedRef };

			TSharedPtr<FTestItemBase> FreshMountedReferenced = MakeShared<FPluginItem>(TEXT("MountedReferenced"), EPluginMountState::Mounted, MountedReferencedRef, true);
			TSharedPtr<FTestItemBase> FreshMountedUnreferenced = MakeShared<FPluginItem>(TEXT("MountedUnreferenced"), EPluginMountState::Mounted, MountedUnreferencedRef, true);
			TSharedPtr<FTestItemBase> FreshFailedReferenced = MakeShared<FPluginItem>(TEXT("FailedReferenced"), EPluginMountState::MountFailed, FailedReferencedRef, true);

			ModularTestRunnerUICore::ApplyPreservedState({ FreshMountedReferenced, FreshMountedUnreferenced, FreshFailedReferenced }, Preserved, MountedRefSet);

			TEST_ASSERT_EQUAL_INT(TEXT("Mounted and referenced plugin restores its log"), FreshMountedReferenced->GetMessageLogs().Num(), 1);
			TEST_ASSERT_TRUE(TEXT("Mounted but unreferenced plugin restores nothing"), FreshMountedUnreferenced->GetMessageLogs().IsEmpty());
			TEST_ASSERT_TRUE(TEXT("Referenced but not Mounted plugin restores nothing"), FreshFailedReferenced->GetMessageLogs().IsEmpty());
		});

		It(TEXT("Preserve_ItLeavesSurviveIndependentlyByPathKey"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> Plugin = MakeShared<FPluginItem>(TEXT("Plugin"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("Plugin")), true);
			TSharedPtr<FTestItemBase> SuiteItem = MakeShared<FSuiteItem>(TEXT("Plugin"), Suite);
			Plugin->AddChild(SuiteItem);

			const TSharedPtr<FTestCaseItem> FirstIt = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test, TEXT("Group.First case"));
			const TSharedPtr<FTestCaseItem> SecondIt = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test, TEXT("Group.Second case"));
			SuiteItem->AddChild(FirstIt);
			SuiteItem->AddChild(SecondIt);

			FirstIt->SetStatus(EAutomationState::Fail);
			SecondIt->SetChecked(false);

			const ModularTestRunnerUICore::FPreservedTreeState Preserved = ModularTestRunnerUICore::CapturePreservedState({ Plugin });

			TSharedPtr<FTestItemBase> FreshPlugin = MakeShared<FPluginItem>(TEXT("Plugin"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("Plugin")), true);
			TSharedPtr<FTestItemBase> FreshSuite = MakeShared<FSuiteItem>(TEXT("Plugin"), Suite);
			FreshPlugin->AddChild(FreshSuite);
			const TSharedPtr<FTestCaseItem> FreshFirst = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test, TEXT("Group.First case"));
			const TSharedPtr<FTestCaseItem> FreshSecond = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test, TEXT("Group.Second case"));
			FreshSuite->AddChild(FreshFirst);
			FreshSuite->AddChild(FreshSecond);

			ModularTestRunnerUICore::ApplyPreservedState({ FreshPlugin }, Preserved, {});

			TEST_ASSERT_TRUE(TEXT("The failed It restores its own status by PathKey"), FreshFirst->GetStatus() == EAutomationState::Fail);
			TEST_ASSERT_TRUE(TEXT("The sibling It restores its own checked state"), !FreshSecond->IsChecked() && FreshFirst->IsChecked());
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}

#if WITH_MODULAR_TEST_RUNNER

using FTestItemPtr = ModularTestRunnerUICore::FTestItemPtr;

namespace
{
	// Fixture items carry no UObject, so display names are empty; the plugin name is the only controllable match string.
	TSharedRef<TTextFilter<FTestItemPtr>> MakePluginNameTextFilter()
	{
		return MakeShared<TTextFilter<FTestItemPtr>>(TTextFilter<FTestItemPtr>::FItemToStringArray::CreateLambda(
			[](FTestItemPtr Item, TArray<FString>& OutSearchStrings)
			{
				if (Item.IsValid())
				{
					OutSearchStrings.Add(Item->GetPluginName());
				}
			}));
	}

	TSharedRef<TTextFilter<FTestItemPtr>> MakeTagTokensTextFilter()
	{
		return MakeShared<TTextFilter<FTestItemPtr>>(TTextFilter<FTestItemPtr>::FItemToStringArray::CreateLambda(
			[](FTestItemPtr Item, TArray<FString>& OutSearchStrings)
			{
				if (Item.IsValid())
				{
					OutSearchStrings.Append(Item->GetTagTokens());
				}
			}));
	}

	FTestItemPtr MakeChildlessPlugin(const FString& PluginName, EPluginMountState MountState)
	{
		return MakeShared<FPluginItem>(PluginName, MountState, FModularTestUnresolvedPluginRef(PluginName), true);
	}

	FTestItemPtr MakeTaggedTest(const FString& PluginName, const FString& Tags)
	{
		const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();

		const UModularTest* Test = nullptr;
		if (Tags == TEXT("[Smoke]"))
		{
			Test = GetDefault<UModularTestRunnerUITaggedSmoke>();
		}
		else if (Tags == TEXT("[Slow]"))
		{
			Test = GetDefault<UModularTestRunnerUITaggedSlow>();
		}
		else if (Tags == TEXT("[Smoke][Fast]"))
		{
			Test = GetDefault<UModularTestRunnerUITaggedSmokeFast>();
		}

		checkf(Test != nullptr, TEXT("MakeTaggedTest: no fixture for tag string '%s'"), *Tags);

		return MakeShared<FTestCaseItem>(PluginName, Suite, Test);
	}

	TFunction<bool(const FString&)> MakeLivePluginValidator()
	{
		return [](const FString& CandidateName)
		{
			return IPluginManager::Get().FindPlugin(CandidateName).IsValid();
		};
	}

	bool IsItemVisible(const ModularTestRunnerUICore::FFilteredItemsBuilder& Builder, const FTestItemPtr& Item)
	{
		const bool* Visible = Builder.FilteredItems.Find(Item);
		return Visible != nullptr && *Visible;
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

TSubclassOf<UModularTestSuite> UModularTestRunnerUIFilterSpec::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUIFilterSpec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	Describe(TEXT("ResolveRefToLocalPluginName"), [this]()
	{
		It(TEXT("Verb_VersePathUnmatchedIsNotLocal_NoRawFallback"), [this]()
		{
			UE::Core::FVersePath MappedPath;
			TEST_REQUIRE_TRUE(TEXT("Mapped Verse path fixture parses"), UE::Core::FVersePath::TryMake(MappedPath, TEXT("/user@domain.com/MappedPackage")));

			TMap<UE::Core::FVersePath, FString> VersePathToName;
			VersePathToName.Add(MappedPath, TEXT("MappedPluginName"));

			const FModularTestUnresolvedPluginRef UnmatchedVerseRef(TEXT("/user@domain.com/UnmatchedPackage"));
			const FString UnmatchedResolved = ModularTestRunnerUICore::ResolveRefToLocalPluginName(UnmatchedVerseRef, VersePathToName);
			TEST_ASSERT_TRUE(TEXT("A parseable Verse path absent from the map resolves to empty, never the raw ref"), UnmatchedResolved.IsEmpty());

			const FModularTestUnresolvedPluginRef MappedVerseRef(TEXT("/user@domain.com/MappedPackage"));
			const FString MappedResolved = ModularTestRunnerUICore::ResolveRefToLocalPluginName(MappedVerseRef, VersePathToName);
			TEST_ASSERT_EQUAL_STRING(TEXT("A Verse path present in the map resolves to its plugin name"), MappedResolved, TEXT("MappedPluginName"));

			const FModularTestUnresolvedPluginRef RawRef(TEXT("PlainPluginName"));
			const FString RawResolved = ModularTestRunnerUICore::ResolveRefToLocalPluginName(RawRef, VersePathToName);
			TEST_ASSERT_EQUAL_STRING(TEXT("A non-Verse ref passes through as the raw plugin name"), RawResolved, TEXT("PlainPluginName"));
		});
	});

	Describe(TEXT("IsRefLocallyResolvable"), [this]()
	{
		It(TEXT("Verb_RawNameResolvesViaPluginManager"), [this]()
		{
			const TMap<UE::Core::FVersePath, FString> VersePathToName = ModularTestRunnerUICore::BuildVersePathToPluginNameMap();
			const TFunction<bool(const FString&)> IsPluginValid = MakeLivePluginValidator();

			const FModularTestUnresolvedPluginRef FrameworkRef(TEXT("ModularTestFramework"));
			TEST_ASSERT_TRUE(TEXT("The raw ModularTestFramework name resolves against the live plugin manager"), ModularTestRunnerUICore::IsRefLocallyResolvable(FrameworkRef, VersePathToName, IsPluginValid));

			const FModularTestUnresolvedPluginRef GuidRef(TEXT("A1B2C3D4E5F6A7B8C9D0E1F2A3B4C5D6"));
			TEST_ASSERT_FALSE(TEXT("A GUID-named plugin absent locally is not resolvable"), ModularTestRunnerUICore::IsRefLocallyResolvable(GuidRef, VersePathToName, IsPluginValid));
		});
	});

	Describe(TEXT("AreAllEntryRefsLocal"), [this]()
	{
		It(TEXT("Verb_AllEntriesLocalRequiresEveryEntry"), [this]()
		{
			const TMap<UE::Core::FVersePath, FString> VersePathToName = ModularTestRunnerUICore::BuildVersePathToPluginNameMap();
			const TFunction<bool(const FString&)> IsPluginValid = MakeLivePluginValidator();

			FModularTestConfigEntry LocalEntry;
			LocalEntry.TestPlugin = FModularTestUnresolvedPluginRef(TEXT("ModularTestFramework"));

			FModularTestConfig AllLocalConfig;
			AllLocalConfig.Entries.Add(LocalEntry);
			TEST_ASSERT_TRUE(TEXT("A config whose only entry resolves locally is all-local"), ModularTestRunnerUICore::AreAllEntryRefsLocal(AllLocalConfig, VersePathToName, IsPluginValid));

			FModularTestConfigEntry UnresolvableEntry;
			UnresolvableEntry.TestPlugin = FModularTestUnresolvedPluginRef(TEXT("A1B2C3D4E5F6A7B8C9D0E1F2A3B4C5D6"));

			FModularTestConfig MixedConfig;
			MixedConfig.Entries.Add(LocalEntry);
			MixedConfig.Entries.Add(UnresolvableEntry);
			TEST_ASSERT_FALSE(TEXT("One unresolvable entry makes the whole config not all-local"), ModularTestRunnerUICore::AreAllEntryRefsLocal(MixedConfig, VersePathToName, IsPluginValid));
		});
	});

	Describe(TEXT("FFilteredItemsBuilder"), [this]()
	{
		It(TEXT("Filter_ColdStartAllChildlessRootsVisible"), [this]()
		{
			const TSharedRef<TFilterCollection<FTestItemPtr>> CustomFilters = MakeShared<TFilterCollection<FTestItemPtr>>();
			const TSharedRef<TTextFilter<FTestItemPtr>> TextFilter = MakePluginNameTextFilter();

			const TArray<FTestItemPtr> Roots =
			{
				MakeChildlessPlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted),
				MakeChildlessPlugin(TEXT("FailedPlugin"), EPluginMountState::MountFailed),
				MakeChildlessPlugin(TEXT("MountedNoTestsPlugin"), EPluginMountState::Mounted)
			};

			ModularTestRunnerUICore::FFilteredItemsBuilder Builder(CustomFilters, TextFilter);
			Builder.Build(Roots);

			for (const FTestItemPtr& Root : Roots)
			{
				TEST_ASSERT_TRUE(TEXT("Every childless root is visible at cold start with an empty text filter"), IsItemVisible(Builder, Root));
			}
		});

		It(TEXT("Filter_ChildlessPluginTextMatchContract"), [this]()
		{
			const TSharedRef<TFilterCollection<FTestItemPtr>> CustomFilters = MakeShared<TFilterCollection<FTestItemPtr>>();
			const TSharedRef<TTextFilter<FTestItemPtr>> TextFilter = MakePluginNameTextFilter();

			const FTestItemPtr Root = MakeChildlessPlugin(TEXT("SearchablePlugin"), EPluginMountState::Unmounted);
			const TArray<FTestItemPtr> Roots = { Root };

			TextFilter->SetRawFilterText(FText::FromString(TEXT("Nonmatching")));
			ModularTestRunnerUICore::FFilteredItemsBuilder HiddenBuilder(CustomFilters, TextFilter);
			HiddenBuilder.Build(Roots);
			TEST_ASSERT_FALSE(TEXT("A non-matching text filter hides a childless plugin row"), IsItemVisible(HiddenBuilder, Root));

			TextFilter->SetRawFilterText(FText::FromString(TEXT("Searchable")));
			ModularTestRunnerUICore::FFilteredItemsBuilder ShownBuilder(CustomFilters, TextFilter);
			ShownBuilder.Build(Roots);
			TEST_ASSERT_TRUE(TEXT("A matching text filter reveals the childless plugin row"), IsItemVisible(ShownBuilder, Root));
		});

		It(TEXT("Filter_MountedParentVisibleOnlyThroughMatchingChild"), [this]()
		{
			const TSharedRef<TFilterCollection<FTestItemPtr>> CustomFilters = MakeShared<TFilterCollection<FTestItemPtr>>();
			const TSharedRef<TTextFilter<FTestItemPtr>> TextFilter = MakePluginNameTextFilter();

			const FTestItemPtr Parent = MakeShared<FPluginItem>(TEXT("MountedParent"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("MountedParent")), true);
			const FTestItemPtr Suite = MakeShared<FSuiteItem>(TEXT("MountedParent"), nullptr);
			const FTestItemPtr MatchingChild = MakeShared<FTestCaseItem>(TEXT("MatchToken"), nullptr, nullptr);
			const FTestItemPtr OtherChild = MakeShared<FTestCaseItem>(TEXT("OtherToken"), nullptr, nullptr);

			Suite->AddChild(MatchingChild);
			Suite->AddChild(OtherChild);
			Parent->AddChild(Suite);

			const TArray<FTestItemPtr> Roots = { Parent };

			TextFilter->SetRawFilterText(FText::FromString(TEXT("MatchToken")));
			ModularTestRunnerUICore::FFilteredItemsBuilder Builder(CustomFilters, TextFilter);
			Builder.Build(Roots);

			TEST_ASSERT_TRUE(TEXT("The matching child test is visible"), IsItemVisible(Builder, MatchingChild));
			TEST_ASSERT_FALSE(TEXT("The non-matching sibling test is hidden"), IsItemVisible(Builder, OtherChild));
			TEST_ASSERT_TRUE(TEXT("The mounted parent is visible through its matching child"), IsItemVisible(Builder, Parent));

			TextFilter->SetRawFilterText(FText::FromString(TEXT("NoChildMatchesThis")));
			ModularTestRunnerUICore::FFilteredItemsBuilder MissBuilder(CustomFilters, TextFilter);
			MissBuilder.Build(Roots);

			TEST_ASSERT_FALSE(TEXT("With no matching child the mounted parent is hidden"), IsItemVisible(MissBuilder, Parent));
		});

		It(TEXT("Filter_SuiteNeverIndependentlyVisible"), [this]()
		{
			const TSharedRef<TFilterCollection<FTestItemPtr>> CustomFilters = MakeShared<TFilterCollection<FTestItemPtr>>();
			const TSharedRef<TTextFilter<FTestItemPtr>> TextFilter = MakePluginNameTextFilter();

			const FTestItemPtr Parent = MakeShared<FPluginItem>(TEXT("SuiteHostPlugin"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("SuiteHostPlugin")), true);
			const FTestItemPtr Suite = MakeShared<FSuiteItem>(TEXT("SuiteOwnToken"), nullptr);
			const FTestItemPtr Child = MakeShared<FTestCaseItem>(TEXT("ChildToken"), nullptr, nullptr);

			Suite->AddChild(Child);
			Parent->AddChild(Suite);

			const TArray<FTestItemPtr> Roots = { Parent };

			TextFilter->SetRawFilterText(FText::FromString(TEXT("SuiteOwnToken")));
			ModularTestRunnerUICore::FFilteredItemsBuilder SuiteMatchBuilder(CustomFilters, TextFilter);
			SuiteMatchBuilder.Build(Roots);

			TEST_ASSERT_FALSE(TEXT("A suite whose own text matches is still hidden without a matching child"), IsItemVisible(SuiteMatchBuilder, Suite));
			TEST_ASSERT_FALSE(TEXT("The parent stays hidden when only the suite's own text matches"), IsItemVisible(SuiteMatchBuilder, Parent));

			TextFilter->SetRawFilterText(FText::FromString(TEXT("ChildToken")));
			ModularTestRunnerUICore::FFilteredItemsBuilder ChildMatchBuilder(CustomFilters, TextFilter);
			ChildMatchBuilder.Build(Roots);

			TEST_ASSERT_TRUE(TEXT("The suite is visible only through its matching child"), IsItemVisible(ChildMatchBuilder, Suite));
		});
	});

	Describe(TEXT("ParseBracketTags"), [this]()
	{
		It(TEXT("Parse_BracketTokensSplitTrimAndDedup"), [this]()
		{
			const TArray<FString> Two = ModularTestRunnerUICore::ParseBracketTags(TEXT("[Smoke][JIP]"));
			TEST_ASSERT_EQUAL_INT(TEXT("Two adjacent bracket tokens split"), Two.Num(), 2);
			TEST_ASSERT_EQUAL_STRING(TEXT("First token retains brackets"), Two[0], TEXT("[Smoke]"));
			TEST_ASSERT_EQUAL_STRING(TEXT("Second token retains brackets"), Two[1], TEXT("[JIP]"));

			TEST_ASSERT_EQUAL_INT(TEXT("Empty string yields no tokens"), ModularTestRunnerUICore::ParseBracketTags(TEXT("")).Num(), 0);
			TEST_ASSERT_EQUAL_INT(TEXT("Unterminated bracket yields no tokens"), ModularTestRunnerUICore::ParseBracketTags(TEXT("[Smoke")).Num(), 0);

			const TArray<FString> Spaced = ModularTestRunnerUICore::ParseBracketTags(TEXT("[Smoke] [JIP]"));
			TEST_ASSERT_EQUAL_INT(TEXT("Whitespace between tokens is tolerated"), Spaced.Num(), 2);
		});
	});

	Describe(TEXT("CollectDistinctTags"), [this]()
	{
		It(TEXT("Collect_UnionsSortsAndDedupsTestTags"), [this]()
		{
			const FTestItemPtr Plugin = MakeShared<FPluginItem>(TEXT("P"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("P")), true);
			const FTestItemPtr Suite = MakeShared<FSuiteItem>(TEXT("P"), nullptr);
			Suite->AddChild(MakeTaggedTest(TEXT("P"), TEXT("[Smoke][Fast]")));
			Suite->AddChild(MakeTaggedTest(TEXT("P"), TEXT("[Smoke]")));
			Plugin->AddChild(Suite);

			const TArray<FString> Tags = ModularTestRunnerUICore::CollectDistinctTags({ Plugin });
			TEST_ASSERT_EQUAL_INT(TEXT("Distinct union across tests"), Tags.Num(), 2);
			TEST_ASSERT_EQUAL_STRING(TEXT("Sorted first"), Tags[0], TEXT("[Fast]"));
			TEST_ASSERT_EQUAL_STRING(TEXT("Sorted second"), Tags[1], TEXT("[Smoke]"));
			TEST_ASSERT_EQUAL_INT(TEXT("Empty tree yields none"), ModularTestRunnerUICore::CollectDistinctTags({}).Num(), 0);
		});
	});

	Describe(TEXT("TagsFilter"), [this]()
	{
		It(TEXT("Tags_PositiveExpressionGatesTestRowsOnly"), [this]()
		{
			const TSharedRef<TFilterCollection<FTestItemPtr>> CustomFilters = MakeShared<TFilterCollection<FTestItemPtr>>();
			const TSharedRef<TTextFilter<FTestItemPtr>> NameFilter = MakePluginNameTextFilter();
			const TSharedRef<TTextFilter<FTestItemPtr>> TagsFilter = MakeTagTokensTextFilter();

			const FTestItemPtr Plugin = MakeShared<FPluginItem>(TEXT("P"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("P")), true);
			const FTestItemPtr Suite = MakeShared<FSuiteItem>(TEXT("P"), nullptr);
			const FTestItemPtr Smoke = MakeTaggedTest(TEXT("P"), TEXT("[Smoke]"));
			const FTestItemPtr Slow = MakeTaggedTest(TEXT("P"), TEXT("[Slow]"));
			Suite->AddChild(Smoke);
			Suite->AddChild(Slow);
			Plugin->AddChild(Suite);

			TagsFilter->SetRawFilterText(FText::FromString(TEXT("[Smoke]")));
			ModularTestRunnerUICore::FFilteredItemsBuilder Builder(CustomFilters, NameFilter, TagsFilter);
			Builder.Build({ Plugin });

			TEST_ASSERT_TRUE(TEXT("Smoke test visible under [Smoke]"), IsItemVisible(Builder, Smoke));
			TEST_ASSERT_FALSE(TEXT("Slow test hidden under [Smoke]"), IsItemVisible(Builder, Slow));
			TEST_ASSERT_TRUE(TEXT("Parent visible through the matching child"), IsItemVisible(Builder, Plugin));
		});

		It(TEXT("Tags_NegationShowsUntaggedTest"), [this]()
		{
			const TSharedRef<TFilterCollection<FTestItemPtr>> CustomFilters = MakeShared<TFilterCollection<FTestItemPtr>>();
			const TSharedRef<TTextFilter<FTestItemPtr>> NameFilter = MakePluginNameTextFilter();
			const TSharedRef<TTextFilter<FTestItemPtr>> TagsFilter = MakeTagTokensTextFilter();

			const FTestItemPtr Plugin = MakeShared<FPluginItem>(TEXT("P"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("P")), true);
			const FTestItemPtr Suite = MakeShared<FSuiteItem>(TEXT("P"), nullptr);
			const FTestItemPtr Untagged = MakeShared<FTestCaseItem>(TEXT("P"), GetDefault<UModularTestRunnerUISuite>(), NewObject<UModularTestRunnerUISmokeTest>(GetTransientPackage()));
			Suite->AddChild(Untagged);
			Plugin->AddChild(Suite);

			TagsFilter->SetRawFilterText(FText::FromString(TEXT("NOT [Slow]")));
			ModularTestRunnerUICore::FFilteredItemsBuilder Builder(CustomFilters, NameFilter, TagsFilter);
			Builder.Build({ Plugin });

			TEST_ASSERT_TRUE(TEXT("An untagged test is SHOWN under NOT [Slow] (negation of a no-match)"), IsItemVisible(Builder, Untagged));
		});

		It(TEXT("Tags_ChildlessPluginNotHiddenByTagFilter"), [this]()
		{
			const TSharedRef<TFilterCollection<FTestItemPtr>> CustomFilters = MakeShared<TFilterCollection<FTestItemPtr>>();
			const TSharedRef<TTextFilter<FTestItemPtr>> NameFilter = MakePluginNameTextFilter();
			const TSharedRef<TTextFilter<FTestItemPtr>> TagsFilter = MakeTagTokensTextFilter();

			const FTestItemPtr Childless = MakeChildlessPlugin(TEXT("UnmountedPlugin"), EPluginMountState::Unmounted);

			TagsFilter->SetRawFilterText(FText::FromString(TEXT("[Smoke]")));
			ModularTestRunnerUICore::FFilteredItemsBuilder Positive(CustomFilters, NameFilter, TagsFilter);
			Positive.Build({ Childless });
			TEST_ASSERT_TRUE(TEXT("Childless plugin stays visible under a positive tag filter"), IsItemVisible(Positive, Childless));

			TagsFilter->SetRawFilterText(FText::FromString(TEXT("NOT [Legacy]")));
			ModularTestRunnerUICore::FFilteredItemsBuilder Negative(CustomFilters, NameFilter, TagsFilter);
			Negative.Build({ Childless });
			TEST_ASSERT_TRUE(TEXT("Childless plugin also visible under a negation (no polarity flicker)"), IsItemVisible(Negative, Childless));
		});

		It(TEXT("Tags_CountEqualsDispatchUnderVisibility"), [this]()
		{
			const FString PluginName = TEXT("P");

			const FTestItemPtr Plugin = MakeShared<FPluginItem>(PluginName, EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(PluginName), true);
			const FTestItemPtr Suite = MakeShared<FSuiteItem>(PluginName, nullptr);
			Plugin->AddChild(Suite);

			const FTestItemPtr FirstLeaf = MakeTaggedTest(PluginName, TEXT("[Smoke]"));
			const FTestItemPtr SecondLeaf = MakeTaggedTest(PluginName, TEXT("[Slow]"));
			const FTestItemPtr ThirdLeaf = MakeTaggedTest(PluginName, TEXT("[Smoke][Fast]"));

			FirstLeaf->SetChecked(true);
			SecondLeaf->SetChecked(true);
			ThirdLeaf->SetChecked(true);

			Suite->AddChild(FirstLeaf);
			Suite->AddChild(SecondLeaf);
			Suite->AddChild(ThirdLeaf);

			const TArray<FTestItemPtr> Roots = { Plugin };

			// Key the dispatch map the way the view model does: MakeBroadcastKey over each leaf's path, holding the same instances.
			TMap<FString, TSharedPtr<FTestItemBase>> TestItemsByBroadcastKey;
			TestItemsByBroadcastKey.Add(ModularTestRunnerUICore::MakeBroadcastKey(TEXT("ModularTest.P.Suite.First")), FirstLeaf);
			TestItemsByBroadcastKey.Add(ModularTestRunnerUICore::MakeBroadcastKey(TEXT("ModularTest.P.Suite.Second")), SecondLeaf);
			TestItemsByBroadcastKey.Add(ModularTestRunnerUICore::MakeBroadcastKey(TEXT("ModularTest.P.Suite.Third")), ThirdLeaf);

			const TFunction<bool(const FTestCaseItem&)> IsApplicable = [](const FTestCaseItem&)
			{
				return true;
			};

			const int32 CountUnbound = ModularTestRunnerUICore::CountCheckedRunPaths(Roots, IsApplicable, {});
			const TSet<FString> BuildUnbound = ModularTestRunnerUICore::BuildCheckedRunPaths(TestItemsByBroadcastKey, IsApplicable, {});
			TEST_ASSERT_EQUAL_INT(TEXT("Unbound visibility counts every checked leaf"), CountUnbound, 3);
			TEST_ASSERT_EQUAL_INT(TEXT("Unbound visibility keeps dispatch equal to the count"), BuildUnbound.Num(), CountUnbound);

			const FTestItemBase* HiddenLeaf = SecondLeaf.Get();
			const TFunction<bool(const TSharedPtr<FTestItemBase>&)> HidesSecond = [HiddenLeaf](const TSharedPtr<FTestItemBase>& Item)
			{
				return Item.Get() != HiddenLeaf;
			};

			const int32 CountSubset = ModularTestRunnerUICore::CountCheckedRunPaths(Roots, IsApplicable, HidesSecond);
			const TSet<FString> BuildSubset = ModularTestRunnerUICore::BuildCheckedRunPaths(TestItemsByBroadcastKey, IsApplicable, HidesSecond);
			TEST_ASSERT_EQUAL_INT(TEXT("Hiding one leaf drops the count by the hidden leaf"), CountSubset, 2);
			TEST_ASSERT_EQUAL_INT(TEXT("Hiding one leaf keeps dispatch equal to the count"), BuildSubset.Num(), CountSubset);

			const TFunction<bool(const TSharedPtr<FTestItemBase>&)> HidesAll = [](const TSharedPtr<FTestItemBase>&)
			{
				return false;
			};

			const int32 CountNone = ModularTestRunnerUICore::CountCheckedRunPaths(Roots, IsApplicable, HidesAll);
			const TSet<FString> BuildNone = ModularTestRunnerUICore::BuildCheckedRunPaths(TestItemsByBroadcastKey, IsApplicable, HidesAll);
			TEST_ASSERT_EQUAL_INT(TEXT("Hiding every leaf counts zero"), CountNone, 0);
			TEST_ASSERT_EQUAL_INT(TEXT("Hiding every leaf empties dispatch, still equal to the count"), BuildNone.Num(), CountNone);
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}

#if WITH_MODULAR_TEST_RUNNER

namespace
{
	TSharedPtr<FTestItemBase> MakeMountedPlugin()
	{
		return MakeShared<FPluginItem>(TEXT("Plugin"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("Plugin")), true);
	}

	TSharedPtr<FTestItemBase> MakeSuite(const UModularTestSuite* Suite)
	{
		return MakeShared<FSuiteItem>(TEXT("Plugin"), Suite);
	}

	TSharedPtr<FTestCaseItem> MakeTestCase(const UModularTestSuite* Suite, const UModularTest* Test, bool bChecked)
	{
		TSharedPtr<FTestCaseItem> TestCase = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test);
		TestCase->SetChecked(bChecked);

		return TestCase;
	}

	// Count/build Its that don't exercise context exclusion inject this so every checked leaf contributes.
	bool AllLeavesApplicable(const FTestCaseItem&)
	{
		return true;
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

bool UModularTestRunnerUIOptOutTest::ShouldRunByDefault_Implementation() const
{
	return false;
}

bool UModularTestRunnerUIOptOutSuite::ShouldRunByDefault_Implementation() const
{
	return false;
}

TSubclassOf<UModularTestSuite> UModularTestRunnerUICheckSpec::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUICheckSpec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	Describe(TEXT("ApplyCheckCascade"), [this]()
	{
		It(TEXT("Check_CascadeDeclinesOptOut_DirectForces_UncheckNeverDeclines"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();

			TSharedPtr<FTestItemBase> SuiteItem = MakeSuite(Suite);
			TSharedPtr<FTestCaseItem> RunByDefaultTest = MakeTestCase(Suite, GetDefault<UModularTestRunnerUISmokeTest>(), false);
			TSharedPtr<FTestCaseItem> OptOutTest = MakeTestCase(Suite, GetDefault<UModularTestRunnerUIOptOutTest>(), false);

			SuiteItem->AddChild(RunByDefaultTest);
			SuiteItem->AddChild(OptOutTest);

			const TFunction<bool(const ModularTestRunnerUICore::FTestItemPtr&)> PassesEverything = [](const ModularTestRunnerUICore::FTestItemPtr&)
			{
				return true;
			};

			ModularTestRunnerUICore::ApplyCheckCascade(SuiteItem, /*bChecked=*/true, /*bIsCascade=*/false, /*bRespectFilters=*/false, PassesEverything);

			TEST_ASSERT_TRUE(TEXT("A cascaded check reaches a run-by-default test"), RunByDefaultTest->IsChecked());
			TEST_ASSERT_FALSE(TEXT("A cascaded check declines an opt-out test"), OptOutTest->IsChecked());

			ModularTestRunnerUICore::ApplyCheckCascade(OptOutTest, /*bChecked=*/true, /*bIsCascade=*/false, /*bRespectFilters=*/false, PassesEverything);
			TEST_ASSERT_TRUE(TEXT("A direct click force-checks the opt-out test"), OptOutTest->IsChecked());

			ModularTestRunnerUICore::ApplyCheckCascade(SuiteItem, /*bChecked=*/false, /*bIsCascade=*/false, /*bRespectFilters=*/false, PassesEverything);
			TEST_ASSERT_FALSE(TEXT("A cascaded uncheck never declines the opt-out test"), OptOutTest->IsChecked());
			TEST_ASSERT_FALSE(TEXT("A cascaded uncheck clears the run-by-default test"), RunByDefaultTest->IsChecked());
		});

		It(TEXT("Check_RespectFiltersThreadsThroughRecursion"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> Plugin = MakeMountedPlugin();
			TSharedPtr<FTestItemBase> SuiteItem = MakeSuite(Suite);
			TSharedPtr<FTestCaseItem> MatchingLeaf = MakeTestCase(Suite, Test, false);
			TSharedPtr<FTestCaseItem> NonMatchingLeaf = MakeTestCase(Suite, Test, false);

			Plugin->AddChild(SuiteItem);
			SuiteItem->AddChild(MatchingLeaf);
			SuiteItem->AddChild(NonMatchingLeaf);

			const ModularTestRunnerUICore::FTestItemPtr MatchTarget = MatchingLeaf;
			const TFunction<bool(const ModularTestRunnerUICore::FTestItemPtr&)> PassesOnlyMatch = [MatchTarget](const ModularTestRunnerUICore::FTestItemPtr& Item)
			{
				return Item == MatchTarget;
			};

			ModularTestRunnerUICore::ApplyCheckCascade(Plugin, /*bChecked=*/true, /*bIsCascade=*/false, /*bRespectFilters=*/false, PassesOnlyMatch);
			TEST_ASSERT_TRUE(TEXT("Filters off, the cascade checks the matching leaf"), MatchingLeaf->IsChecked());
			TEST_ASSERT_TRUE(TEXT("Filters off, the cascade checks the non-matching leaf too"), NonMatchingLeaf->IsChecked());

			MatchingLeaf->SetChecked(false);
			NonMatchingLeaf->SetChecked(false);

			ModularTestRunnerUICore::ApplyCheckCascade(Plugin, /*bChecked=*/true, /*bIsCascade=*/false, /*bRespectFilters=*/true, PassesOnlyMatch);
			TEST_ASSERT_TRUE(TEXT("Filters on, the cascade still reaches the matching leaf beneath filtered-out ancestors"), MatchingLeaf->IsChecked());
			TEST_ASSERT_FALSE(TEXT("Filters on, the cascade gates out the non-matching leaf"), NonMatchingLeaf->IsChecked());
		});
	});

	Describe(TEXT("GetCheckState"), [this]()
	{
		It(TEXT("Check_TriStateReadout"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> SuiteItem = MakeSuite(Suite);
			TSharedPtr<FTestCaseItem> FirstTest = MakeTestCase(Suite, Test, true);
			TSharedPtr<FTestCaseItem> SecondTest = MakeTestCase(Suite, Test, true);

			SuiteItem->AddChild(FirstTest);
			SuiteItem->AddChild(SecondTest);

			TEST_ASSERT_TRUE(TEXT("All children checked reads as Checked"), SuiteItem->GetCheckState() == ECheckBoxState::Checked);

			FirstTest->SetChecked(false);
			SecondTest->SetChecked(false);
			TEST_ASSERT_TRUE(TEXT("No children checked reads as Unchecked"), SuiteItem->GetCheckState() == ECheckBoxState::Unchecked);

			FirstTest->SetChecked(true);
			TEST_ASSERT_TRUE(TEXT("A mix of checked and unchecked children reads as Undetermined"), SuiteItem->GetCheckState() == ECheckBoxState::Undetermined);
		});
	});

	Describe(TEXT("IsRunByDefault"), [this]()
	{
		It(TEXT("Check_RunByDefaultIsSuiteAndTestConjunction"), [this]()
		{
			const UModularTestSuite* RunByDefaultSuite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTestSuite* OptOutSuite = GetDefault<UModularTestRunnerUIOptOutSuite>();
			const UModularTest* RunByDefaultTest = GetDefault<UModularTestRunnerUISmokeTest>();
			const UModularTest* OptOutTest = GetDefault<UModularTestRunnerUIOptOutTest>();

			const FTestCaseItem SuiteAndTestRun(TEXT("Plugin"), RunByDefaultSuite, RunByDefaultTest);
			const FTestCaseItem SuiteOptsOut(TEXT("Plugin"), OptOutSuite, RunByDefaultTest);
			const FTestCaseItem TestOptsOut(TEXT("Plugin"), RunByDefaultSuite, OptOutTest);
			const FTestCaseItem NeitherRuns(TEXT("Plugin"), OptOutSuite, OptOutTest);

			TEST_ASSERT_TRUE(TEXT("A run-by-default suite and test conjoin to run by default"), SuiteAndTestRun.IsRunByDefault());
			TEST_ASSERT_FALSE(TEXT("An opt-out suite withholds run-by-default from a run-by-default test"), SuiteOptsOut.IsRunByDefault());
			TEST_ASSERT_FALSE(TEXT("An opt-out test withholds run-by-default under a run-by-default suite"), TestOptsOut.IsRunByDefault());
			TEST_ASSERT_FALSE(TEXT("Neither opting in is not run by default"), NeitherRuns.IsRunByDefault());
		});
	});

	Describe(TEXT("SpecItLeafConstruction"), [this]()
	{
		It(TEXT("ItLeaf_ClassQualifiedNameAndClassFlags"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* OptOutTest = GetDefault<UModularTestRunnerUIOptOutTest>();

			const FTestCaseItem ItLeaf(TEXT("Plugin"), Suite, OptOutTest, TEXT("Registration.Echoes the parent"));

			const FString ExpectedName = OptOutTest->GetClass()->GetName() + TEXT(".Registration.Echoes the parent");
			TEST_ASSERT_EQUAL_STRING(TEXT("An It leaf is named by class-qualified inner path"), ItLeaf.GetDisplayName(), ExpectedName);
			TEST_ASSERT_EQUAL_STRING(TEXT("The details panel shows the per-It name, not the class display name"), ItLeaf.GetDetails().TestName, ExpectedName);
			TEST_ASSERT_FALSE(TEXT("An It leaf inherits the class opt-out"), ItLeaf.IsRunByDefault());
			TEST_ASSERT_FALSE(TEXT("Opt-out leaves start unchecked"), ItLeaf.IsChecked());
		});
	});

	Describe(TEXT("CountCheckedRunPaths"), [this]()
	{
		It(TEXT("Count_CountsCheckedApplicableLeaves"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> Plugin = MakeMountedPlugin();
			TSharedPtr<FTestItemBase> SuiteItem = MakeSuite(Suite);
			Plugin->AddChild(SuiteItem);

			SuiteItem->AddChild(MakeTestCase(Suite, Test, true));
			SuiteItem->AddChild(MakeTestCase(Suite, Test, true));
			SuiteItem->AddChild(MakeTestCase(Suite, Test, false));

			TEST_ASSERT_EQUAL_INT(TEXT("Two checked leaves count 2; the unchecked leaf is excluded"), ModularTestRunnerUICore::CountCheckedRunPaths({ Plugin }, AllLeavesApplicable), 2);
		});

		It(TEXT("Count_LifecyclePairsNeverCounted"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> Plugin = MakeMountedPlugin();
			TSharedPtr<FTestItemBase> SuiteItem = MakeSuite(Suite);
			Plugin->AddChild(SuiteItem);

			SuiteItem->AddChild(MakeTestCase(Suite, Test, true));

			// The executor still dispatches a SuiteSetup/SuiteTeardown pair, but the label promises tests, not paths.
			TEST_ASSERT_EQUAL_INT(TEXT("A lone checked leaf counts exactly 1"), ModularTestRunnerUICore::CountCheckedRunPaths({ Plugin }, AllLeavesApplicable), 1);
		});

		It(TEXT("Count_ContextExcludedLeafNotCounted"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> Plugin = MakeMountedPlugin();
			TSharedPtr<FTestItemBase> SuiteItem = MakeSuite(Suite);
			Plugin->AddChild(SuiteItem);

			TSharedPtr<FTestCaseItem> AppliesLeaf = MakeTestCase(Suite, Test, true);
			TSharedPtr<FTestCaseItem> ExcludedLeaf = MakeTestCase(Suite, Test, true);

			SuiteItem->AddChild(AppliesLeaf);
			SuiteItem->AddChild(ExcludedLeaf);

			const FTestCaseItem* ExcludedLeafPtr = ExcludedLeaf.Get();
			const TFunction<bool(const FTestCaseItem&)> ExcludesSecondLeaf = [ExcludedLeafPtr](const FTestCaseItem& Leaf)
			{
				return &Leaf != ExcludedLeafPtr;
			};

			// The applicable leaf counts 1; the excluded leaf never dispatches, so it is not counted.
			TEST_ASSERT_EQUAL_INT(TEXT("A context-excluded checked leaf is not counted"), ModularTestRunnerUICore::CountCheckedRunPaths({ Plugin }, ExcludesSecondLeaf), 1);
		});

		It(TEXT("Count_ContextExcludedOnlyLeafCountsZero"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> Plugin = MakeMountedPlugin();
			TSharedPtr<FTestItemBase> SuiteItem = MakeSuite(Suite);
			Plugin->AddChild(SuiteItem);

			TSharedPtr<FTestCaseItem> OnlyLeaf = MakeTestCase(Suite, Test, true);
			SuiteItem->AddChild(OnlyLeaf);

			const FTestCaseItem* OnlyLeafPtr = OnlyLeaf.Get();
			const TFunction<bool(const FTestCaseItem&)> ExcludesOnlyLeaf = [OnlyLeafPtr](const FTestCaseItem& Leaf)
			{
				return &Leaf != OnlyLeafPtr;
			};

			TEST_ASSERT_EQUAL_INT(TEXT("Excluding a suite's only checked leaf counts zero"), ModularTestRunnerUICore::CountCheckedRunPaths({ Plugin }, ExcludesOnlyLeaf), 0);
		});
	});

	Describe(TEXT("ComputeRunButtonMode"), [this]()
	{
		It(TEXT("RunButtonMode_EmptySelectionIsRunMode"), [this]()
		{
			const ModularTestRunnerUICore::FRunButtonMode Mode = ModularTestRunnerUICore::ComputeRunButtonMode({});

			TEST_ASSERT_FALSE(TEXT("An empty selection stays in run mode"), Mode.bMountMode);
			TEST_ASSERT_EQUAL_INT(TEXT("An empty selection counts zero mountables"), Mode.SelectedMountableCount, 0);
		});

		It(TEXT("RunButtonMode_SingleMountablePluginIsMountMode"), [this]()
		{
			const TSharedPtr<FTestItemBase> UnmountedPlugin = MakeShared<FPluginItem>(TEXT("Plugin"), EPluginMountState::Unmounted, FModularTestUnresolvedPluginRef(TEXT("Plugin")), true);

			const ModularTestRunnerUICore::FRunButtonMode Mode = ModularTestRunnerUICore::ComputeRunButtonMode({ UnmountedPlugin });

			TEST_ASSERT_TRUE(TEXT("A mountable selection flips to mount mode"), Mode.bMountMode);
			TEST_ASSERT_EQUAL_INT(TEXT("One mountable plugin counts one"), Mode.SelectedMountableCount, 1);
		});

		It(TEXT("RunButtonMode_CountsOnlySelectedMountablePlugins"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			const TSharedPtr<FTestItemBase> FirstMountable = MakeShared<FPluginItem>(TEXT("FirstPlugin"), EPluginMountState::Unmounted, FModularTestUnresolvedPluginRef(TEXT("FirstPlugin")), true);
			const TSharedPtr<FTestItemBase> SecondMountable = MakeShared<FPluginItem>(TEXT("SecondPlugin"), EPluginMountState::MountFailed, FModularTestUnresolvedPluginRef(TEXT("SecondPlugin")), true);
			const TSharedPtr<FTestItemBase> MountedPlugin = MakeMountedPlugin();
			const TSharedPtr<FTestItemBase> SuiteRow = MakeSuite(Suite);
			const TSharedPtr<FTestItemBase> TestLeaf = MakeTestCase(Suite, Test, true);

			const ModularTestRunnerUICore::FRunButtonMode Mode = ModularTestRunnerUICore::ComputeRunButtonMode({ FirstMountable, SecondMountable, MountedPlugin, SuiteRow, TestLeaf });

			TEST_ASSERT_TRUE(TEXT("A mixed selection with mountables is mount mode"), Mode.bMountMode);
			TEST_ASSERT_EQUAL_INT(TEXT("Only the mountable plugins count"), Mode.SelectedMountableCount, 2);
		});

		It(TEXT("RunButtonMode_NoMountablesIsRunMode"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();

			const ModularTestRunnerUICore::FRunButtonMode Mode = ModularTestRunnerUICore::ComputeRunButtonMode({ MakeMountedPlugin(), MakeSuite(Suite) });

			TEST_ASSERT_FALSE(TEXT("Mounted plugins and non-plugin rows stay in run mode"), Mode.bMountMode);
			TEST_ASSERT_EQUAL_INT(TEXT("Nothing mountable counts zero"), Mode.SelectedMountableCount, 0);
		});

		It(TEXT("RunButtonMode_RunOutranksMountableSelectionWhileRunning"), [this]()
		{
			ModularTestRunnerUICore::FRunButtonMode MountableMode;
			MountableMode.bMountMode = true;
			MountableMode.SelectedMountableCount = 1;

			TEST_ASSERT_FALSE(TEXT("A live run suppresses mount mode so Stop is never hidden"), ModularTestRunnerUICore::IsEffectiveMountMode(MountableMode, true));
			TEST_ASSERT_TRUE(TEXT("Mount mode holds when no run is in flight"), ModularTestRunnerUICore::IsEffectiveMountMode(MountableMode, false));
		});
	});

	Describe(TEXT("BuildCheckedRunPaths"), [this]()
	{
		It(TEXT("RunFilter_PathExactExcludesDisplayNameTwins"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			// Both leaves share a display name (same test class) but register under different paths.
			TSharedPtr<FTestItemBase> CheckedTwin = MakeTestCase(Suite, Test, true);
			TSharedPtr<FTestItemBase> UncheckedTwin = MakeTestCase(Suite, Test, false);

			TSharedPtr<FTestItemBase> CheckedSuiteRow = MakeSuite(Suite);
			CheckedSuiteRow->SetChecked(true);

			TMap<FString, TSharedPtr<FTestItemBase>> TestItemsByBroadcastKey;
			TestItemsByBroadcastKey.Add(TEXT("ModularTest.Plugin.SuiteA.Twin"), CheckedTwin);
			TestItemsByBroadcastKey.Add(TEXT("ModularTest.Plugin.SuiteB.Twin"), UncheckedTwin);
			TestItemsByBroadcastKey.Add(TEXT("ModularTest.Plugin.SuiteA"), CheckedSuiteRow);

			const TSet<FString> CheckedRunPaths = ModularTestRunnerUICore::BuildCheckedRunPaths(TestItemsByBroadcastKey, AllLeavesApplicable);

			TEST_ASSERT_EQUAL_INT(TEXT("Only the checked test leaf yields a run path"), CheckedRunPaths.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("The checked twin's exact registered path is present"), CheckedRunPaths.Contains(TEXT("ModularTest.Plugin.SuiteA.Twin")));
			TEST_ASSERT_FALSE(TEXT("The unchecked display-name twin's path does not leak in"), CheckedRunPaths.Contains(TEXT("ModularTest.Plugin.SuiteB.Twin")));
			TEST_ASSERT_FALSE(TEXT("A checked non-test row is excluded"), CheckedRunPaths.Contains(TEXT("ModularTest.Plugin.SuiteA")));
		});

		It(TEXT("RunFilter_ContextExcludedLeafDropsFromPaths"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestCaseItem> AppliesLeaf = MakeTestCase(Suite, Test, true);
			TSharedPtr<FTestCaseItem> ExcludedLeaf = MakeTestCase(Suite, Test, true);

			TMap<FString, TSharedPtr<FTestItemBase>> TestItemsByBroadcastKey;
			TestItemsByBroadcastKey.Add(TEXT("ModularTest.Plugin.SuiteA.Applies"), AppliesLeaf);
			TestItemsByBroadcastKey.Add(TEXT("ModularTest.Plugin.SuiteB.Excluded"), ExcludedLeaf);

			const FTestCaseItem* ExcludedLeafPtr = ExcludedLeaf.Get();
			const TFunction<bool(const FTestCaseItem&)> ExcludesSecondLeaf = [ExcludedLeafPtr](const FTestCaseItem& Leaf)
			{
				return &Leaf != ExcludedLeafPtr;
			};

			const TSet<FString> CheckedRunPaths = ModularTestRunnerUICore::BuildCheckedRunPaths(TestItemsByBroadcastKey, ExcludesSecondLeaf);

			TEST_ASSERT_EQUAL_INT(TEXT("Only the applicable checked leaf yields a run path"), CheckedRunPaths.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("The applicable leaf's registered path is present"), CheckedRunPaths.Contains(TEXT("ModularTest.Plugin.SuiteA.Applies")));
			TEST_ASSERT_FALSE(TEXT("The context-excluded leaf's path is dropped from dispatch"), CheckedRunPaths.Contains(TEXT("ModularTest.Plugin.SuiteB.Excluded")));
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}

#if WITH_MODULAR_TEST_RUNNER

namespace
{
	TSharedPtr<FTestItemBase> MakeTestCase(const UModularTestSuite* Suite, const UModularTest* Test)
	{
		return MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test);
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

TSubclassOf<UModularTestSuite> UModularTestRunnerUIRoutingSpec::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUIRoutingSpec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	Describe(TEXT("MakeBroadcastKey"), [this]()
	{
		It(TEXT("BroadcastKey_MatchesShimNamingContract"), [this]()
		{
			// The shim ctor unregisters by name unconditionally; a GUID suffix stops the fixture from evicting a live test.
			const FString SpacedFullName = TEXT("ModularTest.Fixture Plugin.Fixture Suite.Fixture Test ") + FGuid::NewGuid().ToString(EGuidFormats::Digits);

			FMTFAutomationShim Shim(SpacedFullName, EAutomationTestFlags::None);

			const FString BroadcastKey = ModularTestRunnerUICore::MakeBroadcastKey(SpacedFullName);

			TEST_ASSERT_FALSE(TEXT("The spaced fixture path carries spaces for the key transform to act on"), BroadcastKey.Contains(TEXT(" ")));
			TEST_ASSERT_EQUAL_STRING(TEXT("MakeBroadcastKey matches the shim's registered full name for the same spaced path"), BroadcastKey, Shim.GetTestFullName());
		});
	});

	Describe(TEXT("LookupByBroadcastKey"), [this]()
	{
		It(TEXT("Routing_LookupByBroadcastKeyRawFindAsymmetry"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			const FString SpacedFullName = TEXT("ModularTest.Plugin.Fixture Suite.Fixture Test");
			const FString BroadcastKey = ModularTestRunnerUICore::MakeBroadcastKey(SpacedFullName);

			const TSharedPtr<FTestItemBase> RoutedItem = MakeTestCase(Suite, Test);

			TMap<FString, TSharedPtr<FTestItemBase>> TestItemsByBroadcastKey;
			TestItemsByBroadcastKey.Add(BroadcastKey, RoutedItem);

			TEST_ASSERT_TRUE(TEXT("The lookup's raw FindRef misses the un-normalized spaced name"), ModularTestRunnerUICore::LookupByBroadcastKey(TestItemsByBroadcastKey, SpacedFullName) == nullptr);
			TEST_ASSERT_TRUE(TEXT("The already-underscored broadcast name hits its item"), ModularTestRunnerUICore::LookupByBroadcastKey(TestItemsByBroadcastKey, BroadcastKey) == RoutedItem);
		});

		It(TEXT("Routing_TwoItLeavesResolveIndependently"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			const TSharedPtr<FTestCaseItem> FirstIt = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test, TEXT("Group.First case"));
			const TSharedPtr<FTestCaseItem> SecondIt = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test, TEXT("Group.Second case"));

			TMap<FString, TSharedPtr<FTestItemBase>> Map;
			TEST_ASSERT_TRUE(TEXT("First It path inserts"), ModularTestRunnerUICore::TryAddBroadcastKey(Map, TEXT("ModularTest.Plugin.Suite.Spec.Group.First case"), FirstIt));
			TEST_ASSERT_TRUE(TEXT("Second It path inserts"), ModularTestRunnerUICore::TryAddBroadcastKey(Map, TEXT("ModularTest.Plugin.Suite.Spec.Group.Second case"), SecondIt));

			const TSharedPtr<FTestItemBase> FirstHit = ModularTestRunnerUICore::LookupByBroadcastKey(Map, TEXT("ModularTest.Plugin.Suite.Spec.Group.First_case"));
			TEST_ASSERT_TRUE(TEXT("An It broadcast resolves to its own leaf, not a sibling"), FirstHit == FirstIt);
		});

		It(TEXT("Routing_UnderscoreTwinItPathsCollideDetectably"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			const TSharedPtr<FTestCaseItem> SpacedIt = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test, TEXT("round trip"));
			const TSharedPtr<FTestCaseItem> UnderscoredIt = MakeShared<FTestCaseItem>(TEXT("Plugin"), Suite, Test, TEXT("round_trip"));

			TMap<FString, TSharedPtr<FTestItemBase>> Map;
			TEST_ASSERT_TRUE(TEXT("The spaced path inserts"), ModularTestRunnerUICore::TryAddBroadcastKey(Map, TEXT("ModularTest.Plugin.Suite.Spec.round trip"), SpacedIt));
			TEST_ASSERT_FALSE(TEXT("The underscore twin is rejected, not silently overwritten"), ModularTestRunnerUICore::TryAddBroadcastKey(Map, TEXT("ModularTest.Plugin.Suite.Spec.round_trip"), UnderscoredIt));
			TEST_ASSERT_TRUE(TEXT("The first leaf keeps its routing"), ModularTestRunnerUICore::LookupByBroadcastKey(Map, TEXT("ModularTest.Plugin.Suite.Spec.round_trip")) == SpacedIt);
		});
	});

	Describe(TEXT("MergeTestStatus"), [this]()
	{
		It(TEXT("Status_MergePrecedence"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("A prior Fail stays sticky when a later Success arrives"), ModularTestRunnerUICore::MergeTestStatus(EAutomationState::Fail, EAutomationState::Success) == EAutomationState::Fail);
			TEST_ASSERT_TRUE(TEXT("A new Fail overrides a prior Success"), ModularTestRunnerUICore::MergeTestStatus(EAutomationState::Success, EAutomationState::Fail) == EAutomationState::Fail);
			TEST_ASSERT_TRUE(TEXT("Success is not overwritten by a later Skipped"), ModularTestRunnerUICore::MergeTestStatus(EAutomationState::Success, EAutomationState::Skipped) == EAutomationState::Success);
		});
	});

	Describe(TEXT("HasSkipEntry"), [this]()
	{
		It(TEXT("Skip_InfoEntryMarkerExactMatch"), [this]()
		{
			FAutomationTestExecutionInfo BareSkip;
			BareSkip.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("Skipped")), 0, false);
			TEST_ASSERT_TRUE(TEXT("A bare 'Skipped' Info entry marks a skip"), ModularTestRunnerUICore::HasSkipEntry(BareSkip));

			FAutomationTestExecutionInfo ReasonedSkip;
			ReasonedSkip.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("Skipped: fixture reason")), 0, false);
			TEST_ASSERT_TRUE(TEXT("A 'Skipped: reason' Info entry marks a skip"), ModularTestRunnerUICore::HasSkipEntry(ReasonedSkip));

			FAutomationTestExecutionInfo NonSkip;
			NonSkip.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("Completed cleanly")), 0, false);
			TEST_ASSERT_FALSE(TEXT("A non-skip Info entry does not mark a skip"), ModularTestRunnerUICore::HasSkipEntry(NonSkip));

			FAutomationTestExecutionInfo NonInfoSkip;
			NonInfoSkip.AddEvent(FAutomationEvent(EAutomationEventType::Error, TEXT("Skipped")), 0, false);
			TEST_ASSERT_FALSE(TEXT("A 'Skipped'-texted entry that is not Info-typed does not mark a skip"), ModularTestRunnerUICore::HasSkipEntry(NonInfoSkip));
		});
	});

	Describe(TEXT("HasXFailEntry"), [this]()
	{
		It(TEXT("XFail_InfoEntryMarkerPrefixMatch"), [this]()
		{
			FAutomationTestExecutionInfo XFailInfo;
			XFailInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("XFAIL: an expected failure")), 0, false);
			TEST_ASSERT_TRUE(TEXT("An 'XFAIL: ' Info entry marks an expected failure"), ModularTestRunnerUICore::HasXFailEntry(XFailInfo));

			FAutomationTestExecutionInfo NonXFail;
			NonXFail.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("Completed cleanly")), 0, false);
			TEST_ASSERT_FALSE(TEXT("A non-xfail Info entry does not mark an expected failure"), ModularTestRunnerUICore::HasXFailEntry(NonXFail));

			FAutomationTestExecutionInfo ErrorTypedXFail;
			ErrorTypedXFail.AddEvent(FAutomationEvent(EAutomationEventType::Error, TEXT("XFAIL: still an error")), 0, false);
			TEST_ASSERT_FALSE(TEXT("An 'XFAIL:'-texted entry that is not Info-typed does not mark an expected failure"), ModularTestRunnerUICore::HasXFailEntry(ErrorTypedXFail));
		});
	});

	Describe(TEXT("FSuiteItem"), [this]()
	{
		It(TEXT("SuiteLifecycle_FailStickyWithinRun_ResetOnRerun"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			FSuiteItem SuiteItem(TEXT("Plugin"), Suite);

			SuiteItem.SetStatus(EAutomationState::Fail);
			TEST_ASSERT_TRUE(TEXT("A lifecycle Fail records"), SuiteItem.GetLifecycleStatus() == EAutomationState::Fail);

			SuiteItem.SetStatus(EAutomationState::Success);
			TEST_ASSERT_TRUE(TEXT("A later Success cannot clear the sticky lifecycle Fail within the run"), SuiteItem.GetLifecycleStatus() == EAutomationState::Fail);

			SuiteItem.ResetLifecycleStatus();
			TEST_ASSERT_TRUE(TEXT("Reset clears the lifecycle status for the rerun"), SuiteItem.GetLifecycleStatus() == EAutomationState::NotRun);

			SuiteItem.SetStatus(EAutomationState::Success);
			TEST_ASSERT_TRUE(TEXT("After reset the lifecycle accepts a fresh Success"), SuiteItem.GetLifecycleStatus() == EAutomationState::Success);
		});

		It(TEXT("SuiteStatus_RollupPrefersLifecycleFail"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> PassingChild = MakeTestCase(Suite, Test);
			PassingChild->SetStatus(EAutomationState::Success);

			FSuiteItem SuiteItem(TEXT("Plugin"), Suite);
			SuiteItem.AddChild(PassingChild);

			SuiteItem.SetStatus(EAutomationState::Fail);
			TEST_ASSERT_TRUE(TEXT("A lifecycle Fail outranks a passing child aggregate"), SuiteItem.GetStatus() == EAutomationState::Fail);

			SuiteItem.ResetLifecycleStatus();
			TEST_ASSERT_TRUE(TEXT("With no lifecycle Fail the rollup falls back to the child aggregate"), SuiteItem.GetStatus() == EAutomationState::Success);
		});
	});

	Describe(TEXT("FTestItemBase"), [this]()
	{
		It(TEXT("Status_BaseRollupPrecedenceIncludingInProcess"), [this]()
		{
			const UModularTestSuite* Suite = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* Test = GetDefault<UModularTestRunnerUISmokeTest>();

			FPluginItem Parent(TEXT("Plugin"), EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(TEXT("Plugin")), true);

			const TSharedPtr<FTestItemBase> FirstChild = MakeTestCase(Suite, Test);
			const TSharedPtr<FTestItemBase> SecondChild = MakeTestCase(Suite, Test);
			Parent.AddChild(FirstChild);
			Parent.AddChild(SecondChild);

			FirstChild->SetStatus(EAutomationState::Fail);
			SecondChild->SetStatus(EAutomationState::InProcess);
			TEST_ASSERT_TRUE(TEXT("Fail outranks InProcess"), Parent.GetStatus() == EAutomationState::Fail);

			FirstChild->SetStatus(EAutomationState::InProcess);
			SecondChild->SetStatus(EAutomationState::Success);
			TEST_ASSERT_TRUE(TEXT("InProcess outranks Success"), Parent.GetStatus() == EAutomationState::InProcess);

			FirstChild->SetStatus(EAutomationState::Success);
			SecondChild->SetStatus(EAutomationState::Skipped);
			TEST_ASSERT_TRUE(TEXT("Success outranks Skipped"), Parent.GetStatus() == EAutomationState::Success);

			FirstChild->SetStatus(EAutomationState::Skipped);
			SecondChild->SetStatus(EAutomationState::NotRun);
			TEST_ASSERT_TRUE(TEXT("Skipped outranks NotRun"), Parent.GetStatus() == EAutomationState::Skipped);

			FirstChild->SetStatus(EAutomationState::NotRun);
			SecondChild->SetStatus(EAutomationState::NotRun);
			TEST_ASSERT_TRUE(TEXT("All NotRun children roll up to NotRun"), Parent.GetStatus() == EAutomationState::NotRun);
		});
	});

	Describe(TEXT("TranslateExecutionEntries"), [this]()
	{
		It(TEXT("Routing_EntryToLogMessagePreservesTypeAndOrder"), [this]()
		{
			FAutomationTestExecutionInfo Info;
			Info.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("first info")), 0, false);
			Info.AddEvent(FAutomationEvent(EAutomationEventType::Warning, TEXT("second warning")), 0, false);
			Info.AddEvent(FAutomationEvent(EAutomationEventType::Error, TEXT("third error")), 0, false);

			const TArray<FTestLogMessage> Messages = ModularTestRunnerUICore::TranslateExecutionEntries(Info);

			TEST_REQUIRE_EQUAL_INT(TEXT("Every execution entry translates to a log message"), Messages.Num(), 3);

			TEST_ASSERT_TRUE(TEXT("First message keeps the Info type in order"), Messages[0].Type == EAutomationEventType::Info);
			TEST_ASSERT_EQUAL_STRING(TEXT("First message keeps its text in order"), Messages[0].Text, TEXT("first info"));

			TEST_ASSERT_TRUE(TEXT("Second message keeps the Warning type in order"), Messages[1].Type == EAutomationEventType::Warning);
			TEST_ASSERT_EQUAL_STRING(TEXT("Second message keeps its text in order"), Messages[1].Text, TEXT("second warning"));

			TEST_ASSERT_TRUE(TEXT("Third message keeps the Error type in order"), Messages[2].Type == EAutomationEventType::Error);
			TEST_ASSERT_EQUAL_STRING(TEXT("Third message keeps its text in order"), Messages[2].Text, TEXT("third error"));
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}

#if WITH_MODULAR_TEST_RUNNER

namespace
{
	TSharedPtr<FTestItemBase> MakePlugin(const FString& Name, EPluginMountState MountState, bool bAllEntryRefsLocal)
	{
		return MakeShared<FPluginItem>(Name, MountState, FModularTestUnresolvedPluginRef(Name), bAllEntryRefsLocal);
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

TSubclassOf<UModularTestSuite> UModularTestRunnerUIRunSpec::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUIRunSpec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	Describe(TEXT("RunTally"), [this]()
	{
		It(TEXT("Tally_AccumulateEmitReset"), [this]()
		{
			TSharedPtr<FTestItemBase> ParticipatingRoot = MakePlugin(TEXT("ParticipatingPlugin"), EPluginMountState::Mounted, true);
			TSharedPtr<FTestItemBase> OtherRoot = MakePlugin(TEXT("OtherPlugin"), EPluginMountState::Mounted, true);
			const TArray<TSharedPtr<FTestItemBase>> RootItems = { ParticipatingRoot, OtherRoot };

			ModularTestRunnerUICore::FRunTally Tally;
			ModularTestRunnerUICore::AccumulateTestEnd(Tally, EAutomationState::Success, TEXT("ParticipatingPlugin"), false);
			ModularTestRunnerUICore::AccumulateTestEnd(Tally, EAutomationState::Fail, TEXT("ParticipatingPlugin"), false);
			ModularTestRunnerUICore::AccumulateTestEnd(Tally, EAutomationState::Skipped, TEXT("ParticipatingPlugin"), false);

			TEST_ASSERT_EQUAL_INT(TEXT("Three ends accumulate into the total"), Tally.Total, 3);
			TEST_ASSERT_EQUAL_INT(TEXT("One passing end tallies as passed"), Tally.Passed, 1);
			TEST_ASSERT_EQUAL_INT(TEXT("One failing end tallies as failed"), Tally.Failed, 1);
			TEST_ASSERT_EQUAL_INT(TEXT("One skipped end tallies as skipped"), Tally.Skipped, 1);
			TEST_ASSERT_EQUAL_INT(TEXT("No expected failure leaves the xfail count zero"), Tally.XFail, 0);

			const bool bEmitted = ModularTestRunnerUICore::EmitAndResetSummary(Tally, RootItems);
			TEST_ASSERT_TRUE(TEXT("A non-empty tally emits its summary"), bEmitted);

			const TArray<TSharedRef<FTestLogMessage>> ParticipatingMessages = ParticipatingRoot->GetMessageLogs();
			TEST_REQUIRE_EQUAL_INT(TEXT("The participating root gets exactly one summary line"), ParticipatingMessages.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("A run with a failure logs the summary as an Error"), ParticipatingMessages[0]->Type == EAutomationEventType::Error);
			TEST_ASSERT_TRUE(TEXT("The summary carries the accumulated counts"), ParticipatingMessages[0]->Text.Contains(TEXT("3 total")) && ParticipatingMessages[0]->Text.Contains(TEXT("1 passed")) && ParticipatingMessages[0]->Text.Contains(TEXT("1 failed")) && ParticipatingMessages[0]->Text.Contains(TEXT("1 skipped")));
			TEST_ASSERT_TRUE(TEXT("The summary reports the split-out xfail count"), ParticipatingMessages[0]->Text.Contains(TEXT("0 xfail")));
			TEST_ASSERT_FALSE(TEXT("With nothing excluded the summary omits the excluded tail"), ParticipatingMessages[0]->Text.Contains(TEXT("excluded")));

			TEST_ASSERT_TRUE(TEXT("A root outside the run's plugin set gets no summary"), OtherRoot->GetMessageLogs().IsEmpty());

			TEST_ASSERT_EQUAL_INT(TEXT("Emitting zeroes the tally total"), Tally.Total, 0);

			const bool bSecondEmit = ModularTestRunnerUICore::EmitAndResetSummary(Tally, RootItems);
			TEST_ASSERT_FALSE(TEXT("A spent tally does not re-emit for a foreign session"), bSecondEmit);
			TEST_ASSERT_EQUAL_INT(TEXT("The second emit appends nothing to the participating root"), ParticipatingRoot->GetMessageLogs().Num(), 1);
		});
	});

	Describe(TEXT("RunSummaryReporting"), [this]()
	{
		It(TEXT("Summary_ExpectedFailureSplitsFromPassed"), [this]()
		{
			TSharedPtr<FTestItemBase> ParticipatingRoot = MakePlugin(TEXT("ParticipatingPlugin"), EPluginMountState::Mounted, true);
			const TArray<TSharedPtr<FTestItemBase>> RootItems = { ParticipatingRoot };

			ModularTestRunnerUICore::FRunTally Tally;
			ModularTestRunnerUICore::AccumulateTestEnd(Tally, EAutomationState::Success, TEXT("ParticipatingPlugin"), false);
			ModularTestRunnerUICore::AccumulateTestEnd(Tally, EAutomationState::Success, TEXT("ParticipatingPlugin"), true);

			TEST_ASSERT_EQUAL_INT(TEXT("Both ends count toward the total"), Tally.Total, 2);
			TEST_ASSERT_EQUAL_INT(TEXT("Only the plain success tallies as passed"), Tally.Passed, 1);
			TEST_ASSERT_EQUAL_INT(TEXT("The expected failure tallies as xfail, not passed"), Tally.XFail, 1);

			ModularTestRunnerUICore::EmitAndResetSummary(Tally, RootItems);

			const TArray<TSharedRef<FTestLogMessage>> Messages = ParticipatingRoot->GetMessageLogs();
			TEST_REQUIRE_EQUAL_INT(TEXT("The participating root gets one summary line"), Messages.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("The summary splits the expected failure out of passed"), Messages[0]->Text.Contains(TEXT("1 passed")) && Messages[0]->Text.Contains(TEXT("1 xfail")));
		});

		It(TEXT("Summary_ExcludedTailAppearsWhenPositive"), [this]()
		{
			TSharedPtr<FTestItemBase> ParticipatingRoot = MakePlugin(TEXT("ParticipatingPlugin"), EPluginMountState::Mounted, true);
			const TArray<TSharedPtr<FTestItemBase>> RootItems = { ParticipatingRoot };

			ModularTestRunnerUICore::FRunTally Tally;
			ModularTestRunnerUICore::AccumulateTestEnd(Tally, EAutomationState::Success, TEXT("ParticipatingPlugin"), false);
			Tally.Excluded = 2;

			ModularTestRunnerUICore::EmitAndResetSummary(Tally, RootItems);

			const TArray<TSharedRef<FTestLogMessage>> Messages = ParticipatingRoot->GetMessageLogs();
			TEST_REQUIRE_EQUAL_INT(TEXT("The participating root gets one summary line"), Messages.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("A positive excluded count appends the context-excluded tail"), Messages[0]->Text.Contains(TEXT("2 excluded (context)")));
		});

		It(TEXT("Summary_AllExcludedRunStillEmits"), [this]()
		{
			TSharedPtr<FTestItemBase> ParticipatingRoot = MakePlugin(TEXT("ParticipatingPlugin"), EPluginMountState::Mounted, true);
			const TArray<TSharedPtr<FTestItemBase>> RootItems = { ParticipatingRoot };

			// No test dispatches when every armed leaf is context-excluded, so the summary must still report what was filtered out.
			ModularTestRunnerUICore::FRunTally Tally;
			Tally.PluginNames.Add(TEXT("ParticipatingPlugin"));
			Tally.Excluded = 3;

			const bool bEmitted = ModularTestRunnerUICore::EmitAndResetSummary(Tally, RootItems);
			TEST_ASSERT_TRUE(TEXT("An all-excluded run still emits its summary"), bEmitted);

			const TArray<TSharedRef<FTestLogMessage>> Messages = ParticipatingRoot->GetMessageLogs();
			TEST_REQUIRE_EQUAL_INT(TEXT("The participating root gets one summary line"), Messages.Num(), 1);
			TEST_ASSERT_TRUE(TEXT("The all-excluded summary reports zero total with the context-excluded tail"), Messages[0]->Text.Contains(TEXT("0 total")) && Messages[0]->Text.Contains(TEXT("3 excluded (context)")));

			const bool bSecondEmit = ModularTestRunnerUICore::EmitAndResetSummary(Tally, RootItems);
			TEST_ASSERT_FALSE(TEXT("The spent all-excluded tally does not re-emit for a foreign session"), bSecondEmit);
		});
	});

	Describe(TEXT("MakeRunResultLine"), [this]()
	{
		It(TEXT("Summary_RunResultLineFormat"), [this]()
		{
			TEST_ASSERT_EQUAL_STRING(TEXT("The ModularTest.<plugin> prefix strips and a passing result reads Success with a two-decimal duration"), ModularTestRunnerUICore::MakeRunResultLine(TEXT("ModularTest.MyPlugin.MySuite.MyTest"), TEXT("MyPlugin"), EAutomationState::Success, 1.5), TEXT("MySuite.MyTest: Success (1.50s)"));

			TEST_ASSERT_EQUAL_STRING(TEXT("A failing result reads Fail"), ModularTestRunnerUICore::MakeRunResultLine(TEXT("ModularTest.MyPlugin.MySuite.MyTest"), TEXT("MyPlugin"), EAutomationState::Fail, 0.25), TEXT("MySuite.MyTest: Fail (0.25s)"));

			TEST_ASSERT_EQUAL_STRING(TEXT("A skipped result reads Skipped"), ModularTestRunnerUICore::MakeRunResultLine(TEXT("ModularTest.MyPlugin.MySuite.MyTest"), TEXT("MyPlugin"), EAutomationState::Skipped, 2.0), TEXT("MySuite.MyTest: Skipped (2.00s)"));

			TEST_ASSERT_EQUAL_STRING(TEXT("A path without the plugin prefix is left unstripped"), ModularTestRunnerUICore::MakeRunResultLine(TEXT("OtherRoot.Suite.Test"), TEXT("MyPlugin"), EAutomationState::Success, 0.5), TEXT("OtherRoot.Suite.Test: Success (0.50s)"));
		});
	});

	Describe(TEXT("ResetForRun"), [this]()
	{
		It(TEXT("ResetForRun_SweepScope"), [this]()
		{
			const UModularTestSuite* SuiteDefault = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* TestDefault = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> ParticipatingRoot = MakePlugin(TEXT("ParticipatingPlugin"), EPluginMountState::Mounted, true);
			ParticipatingRoot->AddMessageLog(FTestLogMessage{ TEXT("plugin row log"), EAutomationEventType::Info });

			TSharedPtr<FSuiteItem> SuiteWithChecked = MakeShared<FSuiteItem>(TEXT("ParticipatingPlugin"), SuiteDefault);
			TSharedPtr<FTestItemBase> CheckedTest = MakeShared<FTestCaseItem>(TEXT("ParticipatingPlugin"), SuiteDefault, TestDefault);
			CheckedTest->SetChecked(true);
			CheckedTest->SetStatus(EAutomationState::Fail);
			CheckedTest->AddMessageLog(FTestLogMessage{ TEXT("checked test log"), EAutomationEventType::Error });
			SuiteWithChecked->AddChild(CheckedTest);
			SuiteWithChecked->SetStatus(EAutomationState::Fail);
			SuiteWithChecked->AddMessageLog(FTestLogMessage{ TEXT("checked suite log"), EAutomationEventType::Error });

			TSharedPtr<FSuiteItem> SuiteWithoutChecked = MakeShared<FSuiteItem>(TEXT("ParticipatingPlugin"), SuiteDefault);
			TSharedPtr<FTestItemBase> UncheckedTest = MakeShared<FTestCaseItem>(TEXT("ParticipatingPlugin"), SuiteDefault, TestDefault);
			UncheckedTest->SetChecked(false);
			UncheckedTest->SetStatus(EAutomationState::Fail);
			UncheckedTest->AddMessageLog(FTestLogMessage{ TEXT("unchecked test log"), EAutomationEventType::Error });
			SuiteWithoutChecked->AddChild(UncheckedTest);
			SuiteWithoutChecked->SetStatus(EAutomationState::Fail);
			SuiteWithoutChecked->AddMessageLog(FTestLogMessage{ TEXT("unchecked suite log"), EAutomationEventType::Error });

			ParticipatingRoot->AddChild(SuiteWithChecked);
			ParticipatingRoot->AddChild(SuiteWithoutChecked);

			TSharedPtr<FTestItemBase> OtherRoot = MakePlugin(TEXT("OtherPlugin"), EPluginMountState::Mounted, true);
			OtherRoot->AddMessageLog(FTestLogMessage{ TEXT("other plugin log"), EAutomationEventType::Info });

			const TArray<TSharedPtr<FTestItemBase>> RootItems = { ParticipatingRoot, OtherRoot };
			const TArray<TSharedPtr<FTestItemBase>> CheckedTests = { CheckedTest };
			const TSet<FString> CheckedPluginNames = { TEXT("ParticipatingPlugin") };

			ModularTestRunnerUICore::FRunTally Tally;
			ModularTestRunnerUICore::AccumulateTestEnd(Tally, EAutomationState::Fail, TEXT("ParticipatingPlugin"), false);

			ModularTestRunnerUICore::ResetForRun(Tally, RootItems, CheckedTests, CheckedPluginNames);

			TEST_ASSERT_TRUE(TEXT("A checked test's status resets to NotRun"), CheckedTest->GetStatus() == EAutomationState::NotRun);
			TEST_ASSERT_TRUE(TEXT("A checked test's logs clear"), CheckedTest->GetMessageLogs().IsEmpty());
			TEST_ASSERT_TRUE(TEXT("A participating plugin row's logs clear"), ParticipatingRoot->GetMessageLogs().IsEmpty());
			TEST_ASSERT_TRUE(TEXT("A suite with a checked child resets its lifecycle status"), SuiteWithChecked->GetLifecycleStatus() == EAutomationState::NotRun);
			TEST_ASSERT_TRUE(TEXT("A suite with a checked child clears its logs"), SuiteWithChecked->GetMessageLogs().IsEmpty());

			TEST_ASSERT_TRUE(TEXT("A suite with no checked child keeps its lifecycle Fail"), SuiteWithoutChecked->GetLifecycleStatus() == EAutomationState::Fail);
			TEST_ASSERT_FALSE(TEXT("A suite with no checked child keeps its logs"), SuiteWithoutChecked->GetMessageLogs().IsEmpty());
			TEST_ASSERT_TRUE(TEXT("An unchecked test keeps its Fail status"), UncheckedTest->GetStatus() == EAutomationState::Fail);
			TEST_ASSERT_FALSE(TEXT("An unchecked test keeps its logs"), UncheckedTest->GetMessageLogs().IsEmpty());
			TEST_ASSERT_FALSE(TEXT("A non-participating plugin row keeps its logs"), OtherRoot->GetMessageLogs().IsEmpty());
			TEST_ASSERT_EQUAL_INT(TEXT("ResetForRun zeroes the tally total"), Tally.Total, 0);
		});
	});

	Describe(TEXT("MountSelection"), [this]()
	{
		It(TEXT("Mount_FilterAndAccumulation"), [this]()
		{
			TSharedPtr<FTestItemBase> UnmountedLocal = MakePlugin(TEXT("UnmountedLocal"), EPluginMountState::Unmounted, true);
			TSharedPtr<FTestItemBase> FailedRemote = MakePlugin(TEXT("FailedRemote"), EPluginMountState::MountFailed, false);
			TSharedPtr<FTestItemBase> AlreadyMounted = MakePlugin(TEXT("AlreadyMounted"), EPluginMountState::Mounted, true);
			TSharedPtr<FTestItemBase> InFlight = MakePlugin(TEXT("InFlight"), EPluginMountState::Mounting, true);
			TSharedPtr<FTestItemBase> NonPlugin = MakeShared<FSuiteItem>(TEXT("UnmountedLocal"), GetDefault<UModularTestRunnerUISuite>());

			const TArray<TSharedPtr<FTestItemBase>> Items = { UnmountedLocal, FailedRemote, AlreadyMounted, InFlight, NonPlugin };

			const TArray<FPluginItem*> Mountable = ModularTestRunnerUICore::SelectMountablePlugins(Items);

			TEST_REQUIRE_EQUAL_INT(TEXT("Only the two CanMount plugins pass the filter"), Mountable.Num(), 2);
			TEST_ASSERT_TRUE(TEXT("Every selected plugin reports CanMount"), Mountable[0]->CanMount() && Mountable[1]->CanMount());

			TArray<FModularTestUnresolvedPluginRef> MountedRefs;
			const bool bFirstAllLocal = ModularTestRunnerUICore::MarkMountingAndAccumulate(Mountable, MountedRefs);

			TEST_ASSERT_FALSE(TEXT("A batch with a non-local ref reports not-all-local"), bFirstAllLocal);
			TEST_ASSERT_EQUAL_INT(TEXT("The first mount accumulates both refs"), MountedRefs.Num(), 2);
			TEST_ASSERT_TRUE(TEXT("Selected plugins transition to Mounting"), static_cast<FPluginItem&>(*UnmountedLocal).GetMountState() == EPluginMountState::Mounting && static_cast<FPluginItem&>(*FailedRemote).GetMountState() == EPluginMountState::Mounting);

			TSharedPtr<FTestItemBase> AnotherLocal = MakePlugin(TEXT("AnotherLocal"), EPluginMountState::Unmounted, true);
			const TArray<TSharedPtr<FTestItemBase>> SecondItems = { AnotherLocal };
			const TArray<FPluginItem*> SecondMountable = ModularTestRunnerUICore::SelectMountablePlugins(SecondItems);

			const bool bSecondAllLocal = ModularTestRunnerUICore::MarkMountingAndAccumulate(SecondMountable, MountedRefs);

			TEST_ASSERT_TRUE(TEXT("A second all-local batch reports all-local"), bSecondAllLocal);
			TEST_ASSERT_EQUAL_INT(TEXT("The second mount accumulates onto the prior refs"), MountedRefs.Num(), 3);
		});
	});

	Describe(TEXT("DetailsVisitor"), [this]()
	{
		It(TEXT("Details_ObjectPerItemTypeWithCopiedFields"), [this]()
		{
			// GetDetailsObject is the only public reach to the module-private per-type details visitor.
			FModularTestViewModel ViewModel;

			TSharedPtr<FTestItemBase> PluginA = MakePlugin(TEXT("AliasPluginA"), EPluginMountState::Mounted, true);
			TSharedPtr<FTestItemBase> PluginB = MakePlugin(TEXT("AliasPluginB"), EPluginMountState::Mounted, true);

			UObject* DetailsA = ViewModel.GetDetailsObject(PluginA);
			UPluginDetailsObject* TypedA = Cast<UPluginDetailsObject>(DetailsA);
			TEST_REQUIRE_TRUE(TEXT("A plugin item yields a plugin details object"), TypedA != nullptr);
			TEST_ASSERT_EQUAL_STRING(TEXT("The details object copies the first plugin's fields"), TypedA->Details.PluginName, TEXT("AliasPluginA"));

			UObject* DetailsB = ViewModel.GetDetailsObject(PluginB);
			TEST_ASSERT_TRUE(TEXT("Same-type items alias the one cached details object"), DetailsB == DetailsA);

			UPluginDetailsObject* TypedB = Cast<UPluginDetailsObject>(DetailsB);
			TEST_REQUIRE_TRUE(TEXT("The aliased object still casts to plugin details"), TypedB != nullptr);
			TEST_ASSERT_EQUAL_STRING(TEXT("The second call overwrites the shared object's fields"), TypedB->Details.PluginName, TEXT("AliasPluginB"));
			TEST_ASSERT_EQUAL_STRING(TEXT("The earlier result now reflects the later item through the alias"), TypedA->Details.PluginName, TEXT("AliasPluginB"));
		});
	});

	Describe(TEXT("ClearResults"), [this]()
	{
		It(TEXT("ClearResults_CascadesAndResetsLifecycle"), [this]()
		{
			const UModularTestSuite* SuiteDefault = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* TestDefault = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> Plugin = MakePlugin(TEXT("Plugin"), EPluginMountState::Mounted, true);
			TSharedPtr<FSuiteItem> Suite = MakeShared<FSuiteItem>(TEXT("Plugin"), SuiteDefault);
			TSharedPtr<FTestItemBase> Test = MakeShared<FTestCaseItem>(TEXT("Plugin"), SuiteDefault, TestDefault);

			Suite->AddChild(Test);
			Plugin->AddChild(Suite);

			Test->SetStatus(EAutomationState::Fail);
			Suite->SetStatus(EAutomationState::Fail);

			TEST_ASSERT_TRUE(TEXT("The child test starts Failed"), Test->GetStatus() == EAutomationState::Fail);
			TEST_ASSERT_TRUE(TEXT("The suite starts with a lifecycle Fail"), Suite->GetLifecycleStatus() == EAutomationState::Fail);

			Plugin->ClearResults();

			TEST_ASSERT_TRUE(TEXT("ClearResults cascades to the child test"), Test->GetStatus() == EAutomationState::NotRun);
			TEST_ASSERT_TRUE(TEXT("ClearResults resets the suite lifecycle status"), Suite->GetLifecycleStatus() == EAutomationState::NotRun);
			TEST_ASSERT_TRUE(TEXT("The suite rolls up to NotRun after the cascade"), Suite->GetStatus() == EAutomationState::NotRun);
		});
	});

	Describe(TEXT("FindItemByPathKey"), [this]()
	{
		It(TEXT("Window_FindItemByPathKey"), [this]()
		{
			const UModularTestSuite* SuiteDefault = GetDefault<UModularTestRunnerUISuite>();
			const UModularTest* TestDefault = GetDefault<UModularTestRunnerUISmokeTest>();

			TSharedPtr<FTestItemBase> Plugin = MakePlugin(TEXT("RootPlugin"), EPluginMountState::Mounted, true);
			TSharedPtr<FTestItemBase> Suite = MakeShared<FSuiteItem>(TEXT("RootPlugin"), SuiteDefault);
			TSharedPtr<FTestItemBase> Leaf = MakeShared<FTestCaseItem>(TEXT("RootPlugin"), SuiteDefault, TestDefault);

			Suite->AddChild(Leaf);
			Plugin->AddChild(Suite);
			const TArray<TSharedPtr<FTestItemBase>> RootItems = { Plugin };

			TEST_ASSERT_TRUE(TEXT("A top-level path key finds its root"), ModularTestRunnerUICore::FindItemByPathKey(RootItems, Plugin->GetPathKey()) == Plugin);
			TEST_ASSERT_TRUE(TEXT("A deep path key recurses to the leaf test"), ModularTestRunnerUICore::FindItemByPathKey(RootItems, Leaf->GetPathKey()) == Leaf);
			TEST_ASSERT_TRUE(TEXT("An absent path key returns null"), ModularTestRunnerUICore::FindItemByPathKey(RootItems, FName(TEXT("NoSuchPathKey"))) == nullptr);
		});
	});

	Describe(TEXT("PluginDisplayPredicates"), [this]()
	{
		It(TEXT("Window_RunnableContentAndStatusSuffix"), [this]()
		{
			TSharedPtr<FTestItemBase> EmptyMounted = MakePlugin(TEXT("EmptyMounted"), EPluginMountState::Mounted, true);

			TSharedPtr<FTestItemBase> PopulatedMounted = MakePlugin(TEXT("PopulatedMounted"), EPluginMountState::Mounted, true);
			PopulatedMounted->AddChild(MakeShared<FSuiteItem>(TEXT("PopulatedMounted"), GetDefault<UModularTestRunnerUISuite>()));

			TSharedPtr<FTestItemBase> Unmounted = MakePlugin(TEXT("Unmounted"), EPluginMountState::Unmounted, true);
			TSharedPtr<FTestItemBase> NonPlugin = MakeShared<FSuiteItem>(TEXT("PopulatedMounted"), GetDefault<UModularTestRunnerUISuite>());

			TEST_ASSERT_FALSE(TEXT("A mounted plugin with no children has no runnable content"), ModularTestRunnerUICore::HasRunnableContent(EmptyMounted));
			TEST_ASSERT_TRUE(TEXT("A mounted plugin with children has runnable content"), ModularTestRunnerUICore::HasRunnableContent(PopulatedMounted));
			TEST_ASSERT_FALSE(TEXT("An unmounted plugin has no runnable content"), ModularTestRunnerUICore::HasRunnableContent(Unmounted));
			TEST_ASSERT_TRUE(TEXT("A non-plugin row always has runnable content"), ModularTestRunnerUICore::HasRunnableContent(NonPlugin));

			TEST_ASSERT_EQUAL_STRING(TEXT("An empty mounted plugin shows the no-tests suffix"), ModularTestRunnerUICore::GetPluginStatusSuffix(EmptyMounted).ToString(), TEXT("(no tests)"));
			TEST_ASSERT_TRUE(TEXT("A populated mounted plugin shows no suffix"), ModularTestRunnerUICore::GetPluginStatusSuffix(PopulatedMounted).IsEmpty());
			TEST_ASSERT_EQUAL_STRING(TEXT("An unmounted plugin shows the not-mounted suffix"), ModularTestRunnerUICore::GetPluginStatusSuffix(Unmounted).ToString(), TEXT("(not mounted)"));
			TEST_ASSERT_TRUE(TEXT("A non-plugin row shows no suffix"), ModularTestRunnerUICore::GetPluginStatusSuffix(NonPlugin).IsEmpty());
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}

#if WITH_MODULAR_TEST_RUNNER

namespace
{
	FPluginItem* FindPluginRoot(const TArray<TSharedPtr<FTestItemBase>>& RootItems, const FString& PluginName)
	{
		for (const TSharedPtr<FTestItemBase>& Root : RootItems)
		{
			if (Root.IsValid() && Root->GetType() == FTestItemBase::Plugin && Root->GetPluginName() == PluginName)
			{
				return static_cast<FPluginItem*>(Root.Get());
			}
		}

		return nullptr;
	}
}

#endif // WITH_MODULAR_TEST_RUNNER

TSubclassOf<UModularTestSuite> UModularTestRunnerUILiveSpec::GetTestSuite_Implementation() const
{
	return UModularTestRunnerUISuite::StaticClass();
}

void UModularTestRunnerUILiveSpec::Define()
{
#if WITH_MODULAR_TEST_RUNNER
	Describe(TEXT("IsAutomationDispatchBusyForUI"), [this]()
	{
		It(TEXT("Guard_DispatchBusyTrueDuringMTFRun"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("An active MTF run keeps the dispatch-busy guard true, walling the UI off mount and run flows"), ModularTestRunnerUICore::IsAutomationDispatchBusyForUI());

			// MTF dispatches through its executor, never StartTestByName, so the framework's CurrentTest stays null; the run-active limbs are what trip the guard.
			TEST_ASSERT_TRUE(TEXT("GetCurrentTest is null inside an MTF test body, so the guard's busy state comes from the run-active limbs"), FAutomationTestFramework::Get().GetCurrentTest() == nullptr);
		});
	});

	Describe(TEXT("FModularTestViewModel"), [this]()
	{
		It(TEXT("Refresh_ListsRegistryParentsUnmountedWithoutMounting"), [this]()
		{
			const TSharedRef<FModularTestViewModel> ViewModel = MakeShared<FModularTestViewModel>();
			ViewModel->Refresh();

			const TArray<TSharedPtr<FTestItemBase>>& RootItems = ViewModel->GetRootItems();

			const FPluginItem* FrameworkRoot = FindPluginRoot(RootItems, TEXT("ModularTestFramework"));
			TEST_REQUIRE_TRUE(TEXT("ModularTestFramework lists as a registry-parent root"), FrameworkRoot != nullptr);
			TEST_ASSERT_TRUE(TEXT("An empty Refresh leaves ModularTestFramework Unmounted and childless"), FrameworkRoot->GetMountState() == EPluginMountState::Unmounted && FrameworkRoot->GetChildren().IsEmpty());

			const FPluginItem* CompanionParentRoot = FindPluginRoot(RootItems, TEXT("ModularTestRunnerEditor"));
			TEST_REQUIRE_TRUE(TEXT("The companion's own parent lists as a registry-parent root"), CompanionParentRoot != nullptr);
			TEST_ASSERT_TRUE(TEXT("The empty-MountedRefs fast path never mounts the companion parent"), CompanionParentRoot->GetMountState() == EPluginMountState::Unmounted);
		});
	});
#endif // WITH_MODULAR_TEST_RUNNER
}
