// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Subsystems/ConfigFileWatcherSubsystem.h"

namespace UE::ConfigFileWatcher::Tests
{
	BEGIN_DEFINE_SPEC(FConfigFileWatcherSpec, "Editor.Config.ConfigFileWatcher", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		FString TestDir;
		FString StaticLayerFile;
		FString DynamicLayerFile;

		void WriteFile(const FString& Filename, const TCHAR* Contents)
		{
			TestTrue(FString::Printf(TEXT("Writing %s"), *Filename), FFileHelper::SaveStringToFile(FString(Contents), *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
		}

		FString GetValue(FConfigBranch& Branch, const TCHAR* Section, const TCHAR* Key)
		{
			FString Value;
			Branch.InMemoryFile.GetString(Section, Key, Value);
			return Value;
		}
	END_DEFINE_SPEC(FConfigFileWatcherSpec)

	void FConfigFileWatcherSpec::Define()
	{
		BeforeEach([this]()
		{
			TestDir = UE::ConfigFileWatcher::NormalizeConfigFilename(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ConfigFileWatcher"), FGuid::NewGuid().ToString()));
			StaticLayerFile = FPaths::Combine(TestDir, TEXT("DefaultWatcherTest.ini"));
			DynamicLayerFile = FPaths::Combine(TestDir, TEXT("Plugin"), TEXT("DefaultWatcherTest.ini"));
		});

		AfterEach([this]()
		{
			IFileManager::Get().DeleteDirectory(*TestDir, false, true);
		});

		It("Identifies Default and Base config files", [this]()
		{
			TestTrue(TEXT("DefaultEngine.ini"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("../../../Engine/Config/DefaultEngine.ini")));
			TestTrue(TEXT("DefaultMyPlugin.ini"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("/Project/Plugins/MyPlugin/Config/DefaultMyPlugin.ini")));
			TestTrue(TEXT("BaseEngine.ini"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("../../../Engine/Config/BaseEngine.ini")));
			TestTrue(TEXT("BaseLinuxEngine.ini"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("../../../Engine/Config/Linux/BaseLinuxEngine.ini")));
			TestTrue(TEXT("Plugin BaseGame.ini"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("/Project/Plugins/MyPlugin/Config/BaseGame.ini")));
			TestFalse(TEXT("Base.ini"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("../../../Engine/Config/Base.ini")));
			TestFalse(TEXT("PluginBase.ini"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("../../../Engine/Config/PluginBase.ini")));
			TestFalse(TEXT("BaseEngine.ini.bak"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("../../../Engine/Config/BaseEngine.ini.bak")));
			TestFalse(TEXT("Saved Engine.ini"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("/Project/Saved/Config/LinuxEditor/Engine.ini")));
			TestFalse(TEXT("DefaultEngine.ini.bak"), UE::ConfigFileWatcher::IsWatchedConfigFilename(TEXT("/Project/Config/DefaultEngine.ini.bak")));
		});

		It("Treats contents written by the editor as matching the file on disk", [this]()
		{
			const FString Contents = TEXT("[/Script/Test.Settings]\r\nValue=1\r\n");
			WriteFile(StaticLayerFile, *Contents);

			using UE::ConfigFileWatcher::FConfigFileState;
			const FConfigFileState WrittenState = UE::ConfigFileWatcher::MakeConfigFileState(Contents);
			TestTrue(TEXT("Disk state matches written contents"), UE::ConfigFileWatcher::ReadConfigFileState(StaticLayerFile) == WrittenState);

			WriteFile(StaticLayerFile, TEXT("[/Script/Test.Settings]\r\nValue=2\r\n"));
			TestFalse(TEXT("Disk state differs after an external change"), UE::ConfigFileWatcher::ReadConfigFileState(StaticLayerFile) == WrittenState);

			IFileManager::Get().Delete(*StaticLayerFile);
			TestTrue(TEXT("Deleted file matches a recorded delete"), UE::ConfigFileWatcher::ReadConfigFileState(StaticLayerFile) == FConfigFileState());
		});

		It("Reloads changed static and dynamic layers into a branch", [this]()
		{
			WriteFile(StaticLayerFile, TEXT("[/Script/Test.Settings]\nValue=Old\nOther=Same\n[/Script/Test.Unchanged]\nKey=1\n"));
			WriteFile(DynamicLayerFile, TEXT("[/Script/Test.PluginSettings]\nValue=Old\n"));

			FConfigCacheIni TestConfig(EConfigCacheType::Temporary);
			FConfigBranch& Branch = TestConfig.AddNewBranch(TEXT("ConfigFileWatcherTest"));
			Branch.ReplayMethod = EBranchReplayMethod::FullReplay;

			FConfigCommandStream& StaticLayer = Branch.StaticLayers.Add(StaticLayerFile);
			TestTrue(TEXT("Read static layer"), UE::ConfigFileWatcher::ReadConfigLayerFromDisk(StaticLayerFile, StaticLayer));
			Branch.ReapplyLayers();
			TestTrue(TEXT("Added dynamic layer"), Branch.AddDynamicLayerToHierarchy(DynamicLayerFile));

			TSet<FString> LoadedFiles;
			UE::ConfigFileWatcher::GatherLoadedWatchedConfigFiles(TestConfig, LoadedFiles);
			TestTrue(TEXT("Static layer is gathered"), LoadedFiles.Contains(StaticLayerFile));
			TestTrue(TEXT("Dynamic layer is gathered"), LoadedFiles.Contains(DynamicLayerFile));

			TestEqual(TEXT("Initial static value"), GetValue(Branch, TEXT("/Script/Test.Settings"), TEXT("Value")), FString(TEXT("Old")));
			TestEqual(TEXT("Initial dynamic value"), GetValue(Branch, TEXT("/Script/Test.PluginSettings"), TEXT("Value")), FString(TEXT("Old")));

			// simulate a sync changing both files
			WriteFile(StaticLayerFile, TEXT("[/Script/Test.Settings]\nValue=New\nOther=Same\n[/Script/Test.Unchanged]\nKey=1\n[/Script/Test.Added]\nKey=2\n"));
			WriteFile(DynamicLayerFile, TEXT("[/Script/Test.PluginSettings]\nValue=New\n"));

			FConfigModificationTracker Tracker;
			const TSet<FString> ChangedFiles = { StaticLayerFile, DynamicLayerFile };
			TestTrue(TEXT("Reloaded"), UE::ConfigFileWatcher::ReloadConfigFilesFromDisk(TestConfig, ChangedFiles, Tracker));

			TestEqual(TEXT("Reloaded static value"), GetValue(Branch, TEXT("/Script/Test.Settings"), TEXT("Value")), FString(TEXT("New")));
			TestEqual(TEXT("Unchanged static value"), GetValue(Branch, TEXT("/Script/Test.Settings"), TEXT("Other")), FString(TEXT("Same")));
			TestEqual(TEXT("Added static value"), GetValue(Branch, TEXT("/Script/Test.Added"), TEXT("Key")), FString(TEXT("2")));
			TestEqual(TEXT("Reloaded dynamic value"), GetValue(Branch, TEXT("/Script/Test.PluginSettings"), TEXT("Value")), FString(TEXT("New")));

			const TSet<FString>* ModifiedSections = Tracker.ModifiedSectionsPerBranch.Find(Branch.IniName);
			if (TestNotNull(TEXT("Modified sections are tracked"), ModifiedSections))
			{
				TestTrue(TEXT("Changed section is tracked"), ModifiedSections->Contains(TEXT("/Script/Test.Settings")));
				TestTrue(TEXT("Added section is tracked"), ModifiedSections->Contains(TEXT("/Script/Test.Added")));
				TestTrue(TEXT("Changed dynamic layer section is tracked"), ModifiedSections->Contains(TEXT("/Script/Test.PluginSettings")));
				TestFalse(TEXT("Unchanged section is not tracked"), ModifiedSections->Contains(TEXT("/Script/Test.Unchanged")));
			}

			// files that are not layers of any branch are ignored
			FConfigModificationTracker UnrelatedTracker;
			const TSet<FString> UnrelatedFiles = { FPaths::Combine(TestDir, TEXT("DefaultUnrelated.ini")) };
			TestFalse(TEXT("Unrelated file doesn't reload anything"), UE::ConfigFileWatcher::ReloadConfigFilesFromDisk(TestConfig, UnrelatedFiles, UnrelatedTracker));
		});

		It("Requests a gameplay tag refresh only when the GameplayTags branch changed", [this]()
		{
			FConfigModificationTracker NoChanges;
			TestFalse(TEXT("No modified sections"), UE::ConfigFileWatcher::DidReloadModifyGameplayTagsConfig(NoChanges));

			FConfigModificationTracker OtherBranch;
			OtherBranch.ModifiedSectionsPerBranch.FindOrAdd(FName(*GEngineIni)).Add(TEXT("/Script/Engine.Engine"));
			TestFalse(TEXT("Only another branch changed"), UE::ConfigFileWatcher::DidReloadModifyGameplayTagsConfig(OtherBranch));

			FConfigModificationTracker EmptyGameplayTags;
			EmptyGameplayTags.ModifiedSectionsPerBranch.FindOrAdd(FName(*GGameplayTagsIni));
			TestFalse(TEXT("GameplayTags branch with no modified sections"), UE::ConfigFileWatcher::DidReloadModifyGameplayTagsConfig(EmptyGameplayTags));

			FConfigModificationTracker GameplayTagsChanged;
			GameplayTagsChanged.ModifiedSectionsPerBranch.FindOrAdd(FName(*GGameplayTagsIni)).Add(TEXT("/Script/GameplayTags.GameplayTagsSettings"));
			TestTrue(TEXT("GameplayTags settings changed"), UE::ConfigFileWatcher::DidReloadModifyGameplayTagsConfig(GameplayTagsChanged));
		});
	}
}

#endif // WITH_AUTOMATION_TESTS
