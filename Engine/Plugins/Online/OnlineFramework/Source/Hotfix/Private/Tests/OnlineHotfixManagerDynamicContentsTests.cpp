// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnlineHotfixManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Map.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/OnlineTitleFileInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include "UObject/Package.h"

namespace OnlineHotfixManagerDynamicContentsTests
{
	/** Plugin name that never resolves to a config branch, so its inis are stashed in DynamicHotfixContents */
	const TCHAR* const PluginName = TEXT("HotfixDynamicContentsTestPlugin");
	const TCHAR* const OtherPluginName = TEXT("HotfixDynamicContentsOtherTestPlugin");
	const TCHAR* const SectionName = TEXT("HotfixDynamicContentsTest");
	const TCHAR* const KeyName = TEXT("Entries");

	/** Serves hotfix file contents from memory so ApplyHotfix can run without a backend */
	class FFakeTitleFile : public IOnlineTitleFile
	{
	public:
		TMap<FString, FString> Contents;

		virtual bool GetFileContents(const FString& FileName, TArray<uint8>& FileContents) override
		{
			const FString* Found = Contents.Find(FileName);
			if (!Found)
			{
				return false;
			}
			const FTCHARToUTF8 Utf8(**Found);
			FileContents.Reset();
			FileContents.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
			return true;
		}

		virtual bool ClearFiles() override { return true; }
		virtual bool ClearFile(const FString& FileName) override { return true; }
		virtual void DeleteCachedFiles(bool bSkipEnumerated) override {}
		virtual bool EnumerateFiles(const FPagedQuery& Page) override { return false; }
		virtual void GetFileList(TArray<FCloudFileHeader>& Files) override {}
		virtual bool ReadFile(const FString& FileName) override { return false; }
	};

	FString MakeEntriesIni(std::initializer_list<const TCHAR*> Entries)
	{
		FString Ini = FString::Printf(TEXT("[%s]\n"), SectionName);
		for (const TCHAR* Entry : Entries)
		{
			Ini += FString::Printf(TEXT("+%s=%s\n"), KeyName, Entry);
		}
		return Ini;
	}
}

class FHotfixDynamicContentsTestAccess
{
public:
	using FFakeTitleFile = OnlineHotfixManagerDynamicContentsTests::FFakeTitleFile;

	UOnlineHotfixManager* Manager = nullptr;
	TSharedRef<FFakeTitleFile, ESPMode::ThreadSafe> TitleFile = MakeShared<FFakeTitleFile, ESPMode::ThreadSafe>();

	FHotfixDynamicContentsTestAccess()
		: Manager(NewObject<UOnlineHotfixManager>(GetTransientPackage()))
	{
		Manager->OnlineTitleFile = TitleFile;
	}

	FString DefaultIni(const TCHAR* Plugin) const
	{
		return Manager->DefaultPrefix + Plugin + TEXT("Game.ini");
	}

	FString ServerIni(const TCHAR* Plugin) const
	{
		return Manager->ServerPrefix + Plugin + TEXT("Game.ini");
	}

	static FName StashTag(const TCHAR* Plugin)
	{
		return FName(FString(Plugin) + TEXT("Game"));
	}

	/** Runs one ApplyHotfix pass as if Changed had been downloaded and Removed had disappeared from the title file list */
	EHotfixResult RunPass(const TArray<TPair<FString, FString>>& Changed, const TArray<FString>& Removed = TArray<FString>())
	{
		Manager->ChangedHotfixFileList.Reset();
		Manager->RemovedHotfixFileList.Reset();
		for (const TPair<FString, FString>& FileAndContents : Changed)
		{
			TitleFile->Contents.Add(FileAndContents.Key, FileAndContents.Value);
			Manager->ChangedHotfixFileList.Emplace(FileAndContents.Key, FileAndContents.Key, FileAndContents.Value.Len());
		}
		for (const FString& FileName : Removed)
		{
			Manager->RemovedHotfixFileList.Emplace(FileName, FileName, 0);
		}

		const EHotfixResult Result = Manager->ApplyHotfix();
		Manager->ChangedHotfixFileList.Reset();
		Manager->RemovedHotfixFileList.Reset();
		return Result;
	}

	/** Runs the removed-only revert that OnEnumerateFilesComplete performs when no hotfix file changed */
	void RunRevertPass(const TArray<FString>& Removed)
	{
		Manager->ChangedHotfixFileList.Reset();
		Manager->RemovedHotfixFileList.Reset();
		for (const FString& FileName : Removed)
		{
			Manager->RemovedHotfixFileList.Emplace(FileName, FileName, 0);
		}
		Manager->RevertRemovedHotfixFiles();
		Manager->RemovedHotfixFileList.Reset();
	}

	/** Runs BuildHotfixFileListDeltas for a previous and current title file list and returns the changed file names */
	TArray<FString> BuildChangedFileNames(const TArray<FCloudFileHeader>& Previous, const TArray<FCloudFileHeader>& Current)
	{
		Manager->LastHotfixFileList = Previous;
		Manager->HotfixFileList = Current;
		Manager->BuildHotfixFileListDeltas();

		TArray<FString> ChangedFileNames;
		for (const FCloudFileHeader& Header : Manager->ChangedHotfixFileList)
		{
			ChangedFileNames.Add(Header.FileName);
		}
		Manager->ChangedHotfixFileList.Reset();
		Manager->RemovedHotfixFileList.Reset();
		Manager->LastHotfixFileList.Reset();
		Manager->HotfixFileList.Reset();
		return ChangedFileNames;
	}

	const TArray<TPair<FString, FString>>* FindStash(const TCHAR* Plugin) const
	{
		return Manager->DynamicHotfixContents.Find(StashTag(Plugin));
	}

	/** Mirrors GFP activation: the plugin's own config layer is added under its tag, then pending hotfixes for it are applied */
	void ActivatePlugin(const TCHAR* Plugin)
	{
		if (FConfigBranch* GameBranch = GConfig->FindBranch(NAME_Game, FString()))
		{
			GameBranch->AddDynamicLayerStringToHierarchy(FString(Plugin) + TEXT("Game.ini"), FString::Printf(TEXT("[%s]\n"), OnlineHotfixManagerDynamicContentsTests::SectionName), FName(Plugin), DynamicLayerPriority::GameFeature);
		}
		Manager->HotfixDynamicBranch(FName(Plugin), NAME_Game, nullptr);
	}

	/** Mirrors GFP deactivation, which removes every layer carrying the plugin tag */
	static void DeactivatePlugin(const TCHAR* Plugin)
	{
		FConfigCacheIni::RemoveTagFromAllBranches(FName(Plugin));
	}

	static TArray<FString> ReadEntries()
	{
		TArray<FString> Values;
		GConfig->GetArray(OnlineHotfixManagerDynamicContentsTests::SectionName, OnlineHotfixManagerDynamicContentsTests::KeyName, Values, GGameIni);
		return Values;
	}

	/** Applies the pending hotfixes for the plugin on the Game branch and returns the resulting array, then unloads the layers again */
	TArray<FString> ActivateOnGameBranchAndReadEntries(const TCHAR* Plugin)
	{
		Manager->HotfixDynamicBranch(FName(Plugin), NAME_Game, nullptr);
		const TArray<FString> Values = ReadEntries();

		// Remove by tag as plugin deactivation does; removing by filename only drops the first layer with that name,
		// and a leftover tagged layer makes later tests resolve the plugin as active
		DeactivatePlugin(Plugin);
		return Values;
	}

	/** Removes a hotfix layer that HotfixIniFile applied directly to an active plugin's branch */
	void RemoveDirectlyAppliedHotfix(const FString& FileName)
	{
		FConfigCacheIni::RemoveTagFromAllBranches(FName(*Manager->BuildConfigCacheKey(FileName)));
	}

	static FString StashSummary(const TArray<TPair<FString, FString>>* Stash)
	{
		return Stash ? FString::JoinBy(*Stash, TEXT(" | "), [](const TPair<FString, FString>& Pair) { return Pair.Key + TEXT(": ") + Pair.Value.Replace(TEXT("\n"), TEXT(" ")); }) : FString(TEXT("<none>"));
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsChangedFileReplacesPendingCopyTest, "System.Engine.Online.Hotfix.DynamicContents.ChangedFileReplacesPendingCopy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsChangedFileReplacesPendingCopyTest::RunTest(const FString& Parameters)
{
	using namespace OnlineHotfixManagerDynamicContentsTests;

	FScopedCVar<bool> ReplacePending(TEXT("hotfix.ReplacePendingDynamicHotfixContents"), true);
	FScopedCVar<bool> EmptyOnNewHotfix(TEXT("hotfix.EmptyDynamicHotfixContentsOnNewHotfix"), false);

	FHotfixDynamicContentsTestAccess Access;
	const FString FileName = Access.DefaultIni(PluginName);
	const FString V1 = MakeEntriesIni({ TEXT("A") });
	const FString V2 = MakeEntriesIni({ TEXT("B") });

	TestEqual(TEXT("First pass applies"), Access.RunPass({ { FileName, V1 } }), EHotfixResult::Success);
	TestEqual(TEXT("Second pass with edited file applies"), Access.RunPass({ { FileName, V2 } }), EHotfixResult::Success);

	const TArray<TPair<FString, FString>>* Stash = Access.FindStash(PluginName);
	if (!TestNotNull(TEXT("Plugin ini is pending for the inactive plugin"), Stash))
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("Pending: %s"), *FHotfixDynamicContentsTestAccess::StashSummary(Stash)));
	if (TestEqual(TEXT("Edited file is pending exactly once"), Stash->Num(), 1))
	{
		TestEqual(TEXT("Pending copy is the edited contents"), (*Stash)[0].Value, V2);
	}

	// v1 added A and v2 dropped it, so a stale copy applied before v2 would leave A behind
	const TArray<FString> Applied = Access.ActivateOnGameBranchAndReadEntries(PluginName);
	TestEqual(TEXT("Activation applies only the edited contents"), FString::Join(Applied, TEXT(",")), FString(TEXT("B")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsSharedTagFilesKeptTest, "System.Engine.Online.Hotfix.DynamicContents.SharedTagFilesKept", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsSharedTagFilesKeptTest::RunTest(const FString& Parameters)
{
	using namespace OnlineHotfixManagerDynamicContentsTests;

	FScopedCVar<bool> ReplacePending(TEXT("hotfix.ReplacePendingDynamicHotfixContents"), true);
	FScopedCVar<bool> EmptyOnNewHotfix(TEXT("hotfix.EmptyDynamicHotfixContentsOnNewHotfix"), false);

	FHotfixDynamicContentsTestAccess Access;
	const FString DefaultFile = Access.DefaultIni(PluginName);
	const FString ServerFile = Access.ServerIni(PluginName);
	const FString OtherFile = Access.DefaultIni(OtherPluginName);
	const FString DefaultV2 = MakeEntriesIni({ TEXT("DefaultV2") });
	const FString ServerV2 = MakeEntriesIni({ TEXT("ServerV2") });
	const FString OtherV1 = MakeEntriesIni({ TEXT("OtherV1") });

	Access.RunPass({ { DefaultFile, MakeEntriesIni({ TEXT("DefaultV1") }) }, { ServerFile, MakeEntriesIni({ TEXT("ServerV1") }) }, { OtherFile, OtherV1 } });

	// Dirty-category expansion re-delivers every ini sharing the tag, so the second pass carries both files
	Access.RunPass({ { DefaultFile, DefaultV2 }, { ServerFile, ServerV2 } });

	const TArray<TPair<FString, FString>>* Stash = Access.FindStash(PluginName);
	if (!TestNotNull(TEXT("Shared tag is pending"), Stash))
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("Pending: %s"), *FHotfixDynamicContentsTestAccess::StashSummary(Stash)));
	if (TestEqual(TEXT("Both files of the tag are pending, once each"), Stash->Num(), 2))
	{
		TestEqual(TEXT("Default file pending first"), (*Stash)[0].Key, DefaultFile);
		TestEqual(TEXT("Default file has edited contents"), (*Stash)[0].Value, DefaultV2);
		TestEqual(TEXT("Server file pending second"), (*Stash)[1].Key, ServerFile);
		TestEqual(TEXT("Server file has edited contents"), (*Stash)[1].Value, ServerV2);
	}

	const TArray<TPair<FString, FString>>* OtherStash = Access.FindStash(OtherPluginName);
	if (TestNotNull(TEXT("Unchanged plugin's ini is still pending"), OtherStash) && TestEqual(TEXT("Unchanged plugin has one pending file"), OtherStash->Num(), 1))
	{
		TestEqual(TEXT("Unchanged plugin's contents are untouched"), (*OtherStash)[0].Value, OtherV1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsRemovedFileClearedTest, "System.Engine.Online.Hotfix.DynamicContents.RemovedFileCleared", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsRemovedFileClearedTest::RunTest(const FString& Parameters)
{
	using namespace OnlineHotfixManagerDynamicContentsTests;

	FScopedCVar<bool> EmptyOnNewHotfix(TEXT("hotfix.EmptyDynamicHotfixContentsOnNewHotfix"), false);

	FHotfixDynamicContentsTestAccess Access;
	const FString FileName = Access.DefaultIni(PluginName);

	Access.RunPass({ { FileName, MakeEntriesIni({ TEXT("A") }) } });
	TestNotNull(TEXT("Plugin ini is pending after the first pass"), Access.FindStash(PluginName));

	Access.RunPass({}, { FileName });
	TestNull(TEXT("Removed plugin ini is no longer pending"), Access.FindStash(PluginName));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsEmptyOnNewHotfixTest, "System.Engine.Online.Hotfix.DynamicContents.EmptyOnNewHotfixCVar", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsEmptyOnNewHotfixTest::RunTest(const FString& Parameters)
{
	using namespace OnlineHotfixManagerDynamicContentsTests;

	FScopedCVar<bool> EmptyOnNewHotfix(TEXT("hotfix.EmptyDynamicHotfixContentsOnNewHotfix"), true);

	FHotfixDynamicContentsTestAccess Access;
	const FString FileName = Access.DefaultIni(PluginName);
	const FString OtherFile = Access.DefaultIni(OtherPluginName);
	const FString V2 = MakeEntriesIni({ TEXT("B") });

	Access.RunPass({ { FileName, MakeEntriesIni({ TEXT("A") }) }, { OtherFile, MakeEntriesIni({ TEXT("OtherV1") }) } });
	Access.RunPass({ { FileName, V2 } });

	const TArray<TPair<FString, FString>>* Stash = Access.FindStash(PluginName);
	if (TestNotNull(TEXT("Plugin ini is pending"), Stash) && TestEqual(TEXT("Edited file is pending exactly once"), Stash->Num(), 1))
	{
		TestEqual(TEXT("Pending copy is the edited contents"), (*Stash)[0].Value, V2);
	}
	TestNull(TEXT("With the CVar set, a pass empties every pending plugin ini"), Access.FindStash(OtherPluginName));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsActivePluginReactivationTest, "System.Engine.Online.Hotfix.DynamicContents.ActivePluginReactivation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsActivePluginReactivationTest::RunTest(const FString& Parameters)
{
	using namespace OnlineHotfixManagerDynamicContentsTests;

	FScopedCVar<bool> ReplacePending(TEXT("hotfix.ReplacePendingDynamicHotfixContents"), true);
	FScopedCVar<bool> EmptyOnNewHotfix(TEXT("hotfix.EmptyDynamicHotfixContentsOnNewHotfix"), false);

	FHotfixDynamicContentsTestAccess Access;
	const FString FileName = Access.DefaultIni(PluginName);

	Access.RunPass({ { FileName, MakeEntriesIni({ TEXT("A") }) } });
	Access.ActivatePlugin(PluginName);

	// The plugin is active now, so the edited file is applied straight to its branch under the file's own tag instead of being stashed
	Access.RunPass({ { FileName, MakeEntriesIni({ TEXT("B") }) } });
	AddInfo(FString::Printf(TEXT("Pending after edit while active: %s"), *FHotfixDynamicContentsTestAccess::StashSummary(Access.FindStash(PluginName))));

	FHotfixDynamicContentsTestAccess::DeactivatePlugin(PluginName);
	Access.ActivatePlugin(PluginName);
	const TArray<FString> Reactivated = FHotfixDynamicContentsTestAccess::ReadEntries();

	FHotfixDynamicContentsTestAccess::DeactivatePlugin(PluginName);
	Access.RemoveDirectlyAppliedHotfix(FileName);

	TestEqual(TEXT("Reactivation keeps only the edited contents"), FString::Join(Reactivated, TEXT(",")), FString(TEXT("B")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsRemovedOnlyPassClearedTest, "System.Engine.Online.Hotfix.DynamicContents.RemovedOnlyPassCleared", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsRemovedOnlyPassClearedTest::RunTest(const FString& Parameters)
{
	using namespace OnlineHotfixManagerDynamicContentsTests;

	FScopedCVar<bool> ReplacePending(TEXT("hotfix.ReplacePendingDynamicHotfixContents"), true);
	FHotfixDynamicContentsTestAccess Access;
	const FString FileName = Access.DefaultIni(PluginName);

	Access.RunPass({ { FileName, MakeEntriesIni({ TEXT("A") }) } });
	TestNotNull(TEXT("Plugin ini is pending after the first pass"), Access.FindStash(PluginName));

	// With nothing else changed, the removal skips ApplyHotfix and only takes the revert path
	Access.RunRevertPass({ FileName });
	TestNull(TEXT("Removed plugin ini is no longer pending"), Access.FindStash(PluginName));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsDirtyCategoryRedeliversSiblingTest, "System.Engine.Online.Hotfix.DynamicContents.DirtyCategoryRedeliversSibling", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsDirtyCategoryRedeliversSiblingTest::RunTest(const FString& Parameters)
{
	using namespace OnlineHotfixManagerDynamicContentsTests;

	FScopedCVar<bool> AlwaysReapply(TEXT("hotfix.AlwaysReapply"), false);

	FHotfixDynamicContentsTestAccess Access;
	const FString DefaultFile = Access.DefaultIni(PluginName);
	const FString ServerFile = Access.ServerIni(PluginName);
	const FString OtherFile = Access.DefaultIni(OtherPluginName);

	const auto MakeHeader = [](const FString& FileName, const TCHAR* Hash)
	{
		FCloudFileHeader Header(FileName, FileName, 100);
		Header.Hash = Hash;
		return Header;
	};

	// ApplyHotfix clears a pending tag as a whole, which is only safe if every ini sharing the tag is processed again
	const TArray<FString> Changed = Access.BuildChangedFileNames(
		{ MakeHeader(DefaultFile, TEXT("1")), MakeHeader(ServerFile, TEXT("1")), MakeHeader(OtherFile, TEXT("1")) },
		{ MakeHeader(DefaultFile, TEXT("2")), MakeHeader(ServerFile, TEXT("1")), MakeHeader(OtherFile, TEXT("1")) });

	TestTrue(TEXT("Edited file is changed"), Changed.Contains(DefaultFile));
	TestTrue(TEXT("Unchanged sibling sharing the tag is processed again"), Changed.Contains(ServerFile));
	TestFalse(TEXT("Unchanged file in another category is left alone"), Changed.Contains(OtherFile));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsReplaceDisabledKeepsAppendingTest, "System.Engine.Online.Hotfix.DynamicContents.ReplaceDisabledKeepsAppending", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsReplaceDisabledKeepsAppendingTest::RunTest(const FString& Parameters)
{
	using namespace OnlineHotfixManagerDynamicContentsTests;

	FScopedCVar<bool> ReplacePending(TEXT("hotfix.ReplacePendingDynamicHotfixContents"), false);
	FScopedCVar<bool> EmptyOnNewHotfix(TEXT("hotfix.EmptyDynamicHotfixContentsOnNewHotfix"), false);

	FHotfixDynamicContentsTestAccess Access;
	const FString FileName = Access.DefaultIni(PluginName);

	// With the rollback CVar off the pending contents behave as before the fix: changed copies stack and removed-only passes keep them
	Access.RunPass({ { FileName, MakeEntriesIni({ TEXT("A") }) } });
	Access.RunPass({ { FileName, MakeEntriesIni({ TEXT("B") }) } });

	const TArray<TPair<FString, FString>>* Stash = Access.FindStash(PluginName);
	if (TestNotNull(TEXT("Plugin ini is pending"), Stash))
	{
		TestEqual(TEXT("Changed copy is stored next to the old one"), Stash->Num(), 2);
	}

	Access.RunRevertPass({ FileName });
	TestNotNull(TEXT("Removed-only pass leaves the pending copies in place"), Access.FindStash(PluginName));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixDynamicContentsMarksPluginWithoutConfigTest, "System.Engine.Online.Hotfix.DynamicContents.MarksPluginWithoutConfig", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixDynamicContentsMarksPluginWithoutConfigTest::RunTest(const FString& Parameters)
{
	// Registrations and marks can't be undone, so each run uses names no earlier run has marked
	const FString RunSuffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString HotfixedPluginName = TEXT("HotfixDynamicContentsNoConfigTestPlugin") + RunSuffix;
	const FString UnhotfixedPluginName = TEXT("HotfixDynamicContentsNoConfigOtherTestPlugin") + RunSuffix;
	const FString MissingPluginDir = FPaths::ProjectIntermediateDir() / TEXT("HotfixDynamicContentsNoConfigTest");

	FScopedCVar<int32> ForceConfigOperations(TEXT("ini.ForcePluginConfigOperations"), 0);
	const IConsoleVariable* ForceConfigOperationsVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ini.ForcePluginConfigOperations"));
	const bool bForcingConfigOperations = ForceConfigOperationsVariable && ForceConfigOperationsVariable->GetInt() != 0;

	FHotfixDynamicContentsTestAccess Access;
	Access.RunPass({ { Access.DefaultIni(*HotfixedPluginName), OnlineHotfixManagerDynamicContentsTests::MakeEntriesIni({ TEXT("A") }) } });
	TestNotNull(TEXT("Plugin ini is pending"), Access.FindStash(*HotfixedPluginName));

	// Registered after the hotfix arrived, as a GFP that activates later would be
	FConfigCacheIni::RegisterPlugin(FName(HotfixedPluginName), MissingPluginDir, TArray<FString>(), DynamicLayerPriority::GameFeature, false);
	FConfigCacheIni::RegisterPlugin(FName(UnhotfixedPluginName), MissingPluginDir, TArray<FString>(), DynamicLayerPriority::GameFeature, false);

	TestTrue(TEXT("Plugin with a pending hotfix and no Config dir still has configs"), FConfigCacheIni::DoesRegisteredPluginHaveConfigs(FName(HotfixedPluginName)));

	// A value set at a higher priority than the scoped override (from the console, say) keeps every plugin reporting configs
	if (bForcingConfigOperations)
	{
		AddInfo(TEXT("ini.ForcePluginConfigOperations is forced on at a higher priority; skipping the no-hotfix check"));
	}
	else
	{
		TestFalse(TEXT("Plugin with no Config dir and no hotfix has no configs"), FConfigCacheIni::DoesRegisteredPluginHaveConfigs(FName(UnhotfixedPluginName)));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
