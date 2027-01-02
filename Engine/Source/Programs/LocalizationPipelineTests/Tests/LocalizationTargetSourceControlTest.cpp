// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "LocalizationTargetSourceControl.h"

#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "LocalizationPipelineTestUtil.h"
#include "LocalizationSettings.h"
#include "LocalizationTargetTypes.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "TestHarness.h"
#include "Tests/FakeSourceControlProvider.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Localization::Pipeline::Tests
{

using UE::SourceControl::Testing::FFakeSourceControlProvider;
using UE::SourceControl::Testing::FFakeSourceControlStateData;
using UE::SourceControl::Testing::FScopedFakeSourceControl;

namespace
{
	/** A game target with the cultures en and de, and its manifest and archives on disk. Deletes its files when it goes away, also after a rename. */
	class FScopedLocalizationTarget
	{
	public:
		FScopedLocalizationTarget()
			: Target(NewObject<ULocalizationTarget>(ULocalizationSettings::GetGameTargetSet()))
			, OriginalName(TEXT("Test") + FGuid::NewGuid().ToString())
		{
			Target->Settings.Name = OriginalName;
			Target->Settings.SupportedCulturesStatistics.Add(FCultureStatistics(TEXT("en")));
			Target->Settings.SupportedCulturesStatistics.Add(FCultureStatistics(TEXT("de")));
			Target->Settings.NativeCultureIndex = 0;

			REQUIRE(WriteTestFile(LocalizationConfigurationScript::GetManifestPath(Target), TEXT("manifest")));
			REQUIRE(WriteTestFile(LocalizationConfigurationScript::GetArchivePath(Target, TEXT("en")), TEXT("en archive")));
			REQUIRE(WriteTestFile(LocalizationConfigurationScript::GetArchivePath(Target, TEXT("de")), TEXT("de archive")));
		}

		~FScopedLocalizationTarget()
		{
			DeleteFilesOnDisk();
			Target->Settings.Name = OriginalName;
			DeleteFilesOnDisk();
		}

		ULocalizationTarget* Target;

	private:
		void DeleteFilesOnDisk() const
		{
			IFileManager& FileManager = IFileManager::Get();
			FileManager.DeleteDirectory(*LocalizationConfigurationScript::GetDataDirectory(Target), /*RequireExists*/false, /*Tree*/true);
			for (const FString& ConfigPath : LocalizationConfigurationScript::GetConfigPaths(Target))
			{
				FileManager.Delete(*ConfigPath, /*RequireExists*/false, /*EvenReadOnly*/true, /*Quiet*/true);
			}
		}

		FString OriginalName;
	};

	/** Points the editor's per project settings at an ini file in the given directory, so that a test neither reads nor changes the real ones. */
	class FScopedEditorPerProjectIni
	{
	public:
		explicit FScopedEditorPerProjectIni(const FString& Directory)
			: IniPath(FPaths::ConvertRelativePathToFull(Directory / TEXT("EditorPerProjectUserSettings.ini")))
			, IniGuard(GEditorPerProjectIni, IniPath)
		{
			REQUIRE(WriteTestFile(IniPath, TEXT("[Test]\nKey=Value\n")));
			GConfig->LoadFile(IniPath);
		}

		~FScopedEditorPerProjectIni()
		{
			GConfig->UnloadFile(IniPath);
		}

	private:
		FString IniPath;
		TGuardValue<FString> IniGuard;
	};

	FLocalizationConfigurationScript MakeConfig(const FString& Value)
	{
		FLocalizationConfigurationScript Config;
		FConfigSection Section;
		Section.Add(TEXT("ManifestName"), Value);
		Config.AddCommonSettings(MoveTemp(Section));
		Config.Dirty = true;
		return Config;
	}

	int32 CountExistingFiles(const TArray<FString>& Paths)
	{
		int32 NumExisting = 0;
		for (const FString& Path : Paths)
		{
			NumExisting += FPaths::FileExists(Path) ? 1 : 0;
		}
		return NumExisting;
	}

	/** Absolute and sorted, as the code under test passes some paths as they are and others as absolute ones. */
	TArray<FString> NormalizePaths(TArray<FString> Paths)
	{
		for (FString& Path : Paths)
		{
			Path = FPaths::ConvertRelativePathToFull(Path);
		}
		Paths.Sort();
		return Paths;
	}

	/** Sets the state for both spellings of the path the code under test may ask for. */
	void SetFileState(FFakeSourceControlProvider& Provider, const FString& Path, const FFakeSourceControlStateData& State)
	{
		Provider.SetStateFor(Path, State);
		Provider.SetStateFor(FPaths::ConvertRelativePathToFull(Path), State);
	}
}

TEST_CASE("System::Localization::Pipeline::TargetSourceControl::Settings", "[LocalizationPipeline]")
{
	const FScopedTestDirectory TestDirectory;
	const FScopedEditorPerProjectIni EditorPerProjectIni(TestDirectory.GetPath());
	FScopedFakeSourceControl SourceControl;

	// Files are checked out unless told otherwise, but never submitted unasked
	CHECK(FLocalizationSourceControlSettings::IsSourceControlAvailable());
	CHECK(FLocalizationSourceControlSettings::IsSourceControlEnabled());
	CHECK_FALSE(FLocalizationSourceControlSettings::IsSourceControlAutoSubmitEnabled());

	FLocalizationSourceControlSettings::SetSourceControlEnabled(false);
	FLocalizationSourceControlSettings::SetSourceControlAutoSubmitEnabled(true);
	CHECK_FALSE(FLocalizationSourceControlSettings::IsSourceControlEnabled());
	CHECK(FLocalizationSourceControlSettings::IsSourceControlAutoSubmitEnabled());

	// Without a connection both are off, whatever the settings say
	FLocalizationSourceControlSettings::SetSourceControlEnabled(true);
	SourceControl.GetFake().bIsAvailable = false;
	CHECK_FALSE(FLocalizationSourceControlSettings::IsSourceControlAvailable());
	CHECK_FALSE(FLocalizationSourceControlSettings::IsSourceControlEnabled());
	CHECK_FALSE(FLocalizationSourceControlSettings::IsSourceControlAutoSubmitEnabled());
}

TEST_CASE("System::Localization::Pipeline::TargetSourceControl::WriteConfigFile", "[LocalizationPipeline]")
{
	const FScopedTestDirectory TestDirectory;
	FScopedFakeSourceControl SourceControl;
	SourceControl.GetFake().bIsEnabled = false;
	const FString ConfigPath = TestDirectory.GetPath() / TEXT("Test_Gather.ini");

	REQUIRE(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("First.manifest"))));

	FString Contents;
	REQUIRE(FFileHelper::LoadFileToString(Contents, *ConfigPath));
	CHECK(Contents.StartsWith(TEXT("; THESE ARE GENERATED FILES")));
	CHECK(Contents.Contains(TEXT("[CommonSettings]")));
	CHECK(Contents.Contains(TEXT("ManifestName=First.manifest")));

	SECTION("An unchanged config is not written again")
	{
		const FDateTime OldTimestamp(2020, 1, 1);
		REQUIRE(IFileManager::Get().SetTimeStamp(*ConfigPath, OldTimestamp));
		CHECK(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("First.manifest"))));
		CHECK(IFileManager::Get().GetTimeStamp(*ConfigPath) == OldTimestamp);
	}

	SECTION("A changed config replaces a read-only file, as files synced from source control are read-only")
	{
		REQUIRE(FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*ConfigPath, true));
		CHECK(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("Second.manifest"))));
		REQUIRE(FFileHelper::LoadFileToString(Contents, *ConfigPath));
		CHECK(Contents.Contains(TEXT("ManifestName=Second.manifest")));
	}
}

TEST_CASE("System::Localization::Pipeline::TargetSourceControl::WriteConfigFile::SourceControl", "[LocalizationPipeline]")
{
	const FScopedTestDirectory TestDirectory;
	const FScopedEditorPerProjectIni EditorPerProjectIni(TestDirectory.GetPath());
	FScopedFakeSourceControl SourceControl;
	FFakeSourceControlProvider& Provider = SourceControl.GetFake();
	const FString ConfigPath = TestDirectory.GetPath() / TEXT("Test_Gather.ini");
	const TArray<FString> AbsoluteConfigPaths = { FPaths::ConvertRelativePathToFull(ConfigPath) };

	SECTION("A new file is added")
	{
		FFakeSourceControlStateData Untracked;
		Untracked.bIsSourceControlled = false;
		Untracked.bCanAdd = true;
		SetFileState(Provider, ConfigPath, Untracked);

		CHECK(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("First.manifest"))));
		CHECK(Provider.NumMarkForAdds == 1);
		CHECK(Provider.LastMarkedForAddFiles == AbsoluteConfigPaths);
		CHECK(Provider.NumCheckOuts == 0);
	}

	SECTION("An existing file")
	{
		REQUIRE(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("First.manifest"))));
		REQUIRE(Provider.NumCheckOuts == 0);
		REQUIRE(Provider.NumMarkForAdds == 0);

		SECTION("is not checked out when it doesn't change")
		{
			CHECK(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("First.manifest"))));
			CHECK(Provider.NumCheckOuts == 0);
		}

		SECTION("is checked out when it changes")
		{
			CHECK(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("Second.manifest"))));
			CHECK(Provider.NumCheckOuts == 1);
			CHECK(Provider.LastCheckedOutFiles == AbsoluteConfigPaths);
			CHECK(Provider.NumReverts == 0);
			CHECK(Provider.NumMarkForAdds == 0);
		}

		SECTION("is left as it is when it is already checked out")
		{
			FFakeSourceControlStateData CheckedOut;
			CheckedOut.bIsCheckedOut = true;
			SetFileState(Provider, ConfigPath, CheckedOut);

			CHECK(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("Second.manifest"))));
			CHECK(Provider.NumCheckOuts == 0);
			CHECK(Provider.NumReverts == 0);
		}

		SECTION("that is opened for delete is reverted, then checked out")
		{
			FFakeSourceControlStateData Deleted;
			Deleted.bIsDeleted = true;
			SetFileState(Provider, ConfigPath, Deleted);

			CHECK(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("Second.manifest"))));
			CHECK(Provider.NumReverts == 1);
			CHECK(Provider.LastRevertedFiles == AbsoluteConfigPaths);
			CHECK(Provider.NumCheckOuts == 1);
			CHECK(Provider.LastCheckedOutFiles == AbsoluteConfigPaths);
		}

		SECTION("is written without source control when the setting is off")
		{
			FLocalizationSourceControlSettings::SetSourceControlEnabled(false);
			REQUIRE(FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*ConfigPath, true));

			CHECK(FLocalizationTargetSourceControl::WriteConfigFile(ConfigPath, MakeConfig(TEXT("Second.manifest"))));
			CHECK(Provider.NumCheckOuts == 0);

			FString Contents;
			REQUIRE(FFileHelper::LoadFileToString(Contents, *ConfigPath));
			CHECK(Contents.Contains(TEXT("ManifestName=Second.manifest")));
		}
	}
}

TEST_CASE("System::Localization::Pipeline::TargetSourceControl::RenameTargetAndFiles", "[LocalizationPipeline]")
{
	FScopedFakeSourceControl SourceControl;
	FFakeSourceControlProvider& Provider = SourceControl.GetFake();
	const FScopedLocalizationTarget ScopedTarget;
	ULocalizationTarget* Target = ScopedTarget.Target;
	FLocalizationTargetSourceControl::WriteAllConfigFiles(*Target);

	const TArray<FString> OldConfigPaths = LocalizationConfigurationScript::GetConfigPaths(Target);
	const FString OldManifestPath = LocalizationConfigurationScript::GetManifestPath(Target);
	const FString OldArchivePath = LocalizationConfigurationScript::GetArchivePath(Target, TEXT("de"));
	REQUIRE(CountExistingFiles(OldConfigPaths) == OldConfigPaths.Num());

	const FString NewName = Target->Settings.Name + TEXT("Renamed");

	SECTION("Without source control the files are renamed on disk")
	{
		Provider.bIsEnabled = false;
		CHECK(FLocalizationTargetSourceControl::RenameTargetAndFiles(*Target, NewName));

		CHECK(Target->Settings.Name == NewName);
		CHECK(CountExistingFiles(OldConfigPaths) == 0);
		CHECK_FALSE(FPaths::FileExists(OldManifestPath));
		CHECK_FALSE(FPaths::FileExists(OldArchivePath));

		FString Contents;
		REQUIRE(FFileHelper::LoadFileToString(Contents, *LocalizationConfigurationScript::GetManifestPath(Target)));
		CHECK(Contents == TEXT("manifest"));
		REQUIRE(FFileHelper::LoadFileToString(Contents, *LocalizationConfigurationScript::GetArchivePath(Target, TEXT("de"))));
		CHECK(Contents == TEXT("de archive"));

		const TArray<FString> NewConfigPaths = LocalizationConfigurationScript::GetConfigPaths(Target);
		CHECK(CountExistingFiles(NewConfigPaths) == NewConfigPaths.Num());
		REQUIRE(FFileHelper::LoadFileToString(Contents, *LocalizationConfigurationScript::GetGatherTextConfigPath(Target)));
		CHECK(Contents.Contains(FString::Printf(TEXT("ManifestName=%s.manifest"), *NewName)));

		CHECK(Provider.NumDeletes == 0);
		CHECK(Provider.NumMarkForAdds == 0);
	}

	SECTION("With source control each old file is deleted and each new data file is added")
	{
		// The manifest and the two archives
		const int32 NumDataFiles = 3;
		CHECK(FLocalizationTargetSourceControl::RenameTargetAndFiles(*Target, NewName));
		CHECK(Provider.NumDeletes == OldConfigPaths.Num() + NumDataFiles);
		CHECK(NormalizePaths(Provider.LastDeletedFiles) == NormalizePaths({ OldArchivePath }));
		CHECK(Provider.NumMarkForAdds == NumDataFiles);
		CHECK(NormalizePaths(Provider.LastMarkedForAddFiles) == NormalizePaths({ LocalizationConfigurationScript::GetArchivePath(Target, TEXT("de")) }));
		CHECK(Provider.NumReverts == 0);
	}

	SECTION("With source control a config file that is checked out is reverted before it is deleted")
	{
		FFakeSourceControlStateData CheckedOut;
		CheckedOut.bIsCheckedOut = true;
		SetFileState(Provider, OldConfigPaths[0], CheckedOut);

		CHECK(FLocalizationTargetSourceControl::RenameTargetAndFiles(*Target, NewName));
		CHECK(Provider.NumReverts == 1);
		CHECK(NormalizePaths(Provider.LastRevertedFiles) == NormalizePaths({ OldConfigPaths[0] }));
	}

	SECTION("A file that source control can't delete is reported")
	{
		Provider.OperationsToFail.Add(TEXT("Delete"));
		CHECK_FALSE(FLocalizationTargetSourceControl::RenameTargetAndFiles(*Target, NewName));
	}

	// Catches: files that were never added are handed to source control for delete, which fails and leaves the old ones on disk.
	SECTION("Files source control doesn't know are deleted from disk")
	{
		TArray<FString> OldPaths = OldConfigPaths;
		OldPaths.Append({ OldManifestPath, OldArchivePath, LocalizationConfigurationScript::GetArchivePath(Target, TEXT("en")) });
		FFakeSourceControlStateData Untracked;
		Untracked.bIsSourceControlled = false;
		Untracked.bCanAdd = true;
		for (const FString& Path : OldPaths)
		{
			SetFileState(Provider, Path, Untracked);
		}

		CHECK(FLocalizationTargetSourceControl::RenameTargetAndFiles(*Target, NewName));
		CHECK(Provider.NumDeletes == 0);
		CHECK(CountExistingFiles(OldPaths) == 0);
	}

	// Catches: a rename that is repeated after a failure fails on the files the first try already opened for delete.
	SECTION("A config file that is already opened for delete is left alone")
	{
		FFakeSourceControlStateData Deleted;
		Deleted.bIsDeleted = true;
		for (const FString& ConfigPath : OldConfigPaths)
		{
			SetFileState(Provider, ConfigPath, Deleted);
		}

		CHECK(FLocalizationTargetSourceControl::RenameTargetAndFiles(*Target, NewName));
		// Only the manifest and the two archives
		CHECK(Provider.NumDeletes == 3);
		CHECK(Provider.NumReverts == 0);
	}

	// Catches: a new file that isn't in source control goes unnoticed, so that it is missing from the next submit.
	SECTION("A new file that can't be added is reported")
	{
		Provider.OperationsToFail.Add(TEXT("MarkForAdd"));
		CHECK_FALSE(FLocalizationTargetSourceControl::RenameTargetAndFiles(*Target, NewName));
		CHECK(Target->Settings.Name == NewName);
	}
}

TEST_CASE("System::Localization::Pipeline::TargetSourceControl::DeleteFiles", "[LocalizationPipeline]")
{
	FScopedFakeSourceControl SourceControl;
	FFakeSourceControlProvider& Provider = SourceControl.GetFake();
	const FScopedLocalizationTarget ScopedTarget;
	const ULocalizationTarget* Target = ScopedTarget.Target;
	FLocalizationTargetSourceControl::WriteAllConfigFiles(*Target);

	const TArray<FString> ConfigPaths = LocalizationConfigurationScript::GetConfigPaths(Target);
	const FString ManifestPath = LocalizationConfigurationScript::GetManifestPath(Target);
	const FString EnglishArchivePath = LocalizationConfigurationScript::GetArchivePath(Target, TEXT("en"));
	const FString GermanArchivePath = LocalizationConfigurationScript::GetArchivePath(Target, TEXT("de"));
	REQUIRE(CountExistingFiles(ConfigPaths) == ConfigPaths.Num());

	FFakeSourceControlStateData CheckedOut;
	CheckedOut.bIsCheckedOut = true;
	SetFileState(Provider, GermanArchivePath, CheckedOut);

	SECTION("Deleting a culture leaves the other cultures, the manifest and the configs")
	{
		const FString Culture = TEXT("de");
		CHECK(FLocalizationTargetSourceControl::DeleteFiles(*Target, &Culture));
		CHECK_FALSE(FPaths::FileExists(GermanArchivePath));
		CHECK(FPaths::FileExists(EnglishArchivePath));
		CHECK(FPaths::FileExists(ManifestPath));
		CHECK(CountExistingFiles(ConfigPaths) == ConfigPaths.Num());

		// It is checked out, so it has to be reverted before it can be opened for delete
		CHECK(Provider.NumReverts == 1);
		CHECK(NormalizePaths(Provider.LastRevertedFiles) == NormalizePaths({ GermanArchivePath }));
		CHECK(Provider.NumDeletes == 1);
		CHECK(NormalizePaths(Provider.LastDeletedFiles) == NormalizePaths({ GermanArchivePath }));
	}

	SECTION("Deleting the target deletes its data and its configs")
	{
		FFakeSourceControlStateData Added;
		Added.bIsAdded = true;
		SetFileState(Provider, ManifestPath, Added);

		CHECK(FLocalizationTargetSourceControl::DeleteFiles(*Target));
		CHECK_FALSE(FPaths::DirectoryExists(LocalizationConfigurationScript::GetDataDirectory(Target)));
		CHECK(CountExistingFiles(ConfigPaths) == 0);

		// The data files are deleted first, then the configs
		CHECK(Provider.NumReverts == 1);
		CHECK(NormalizePaths(Provider.LastRevertedFiles) == NormalizePaths({ ManifestPath, GermanArchivePath }));
		CHECK(Provider.NumDeletes == 2);
		CHECK(NormalizePaths(Provider.LastDeletedFiles) == NormalizePaths(ConfigPaths));
	}
}

}

#endif // WITH_DEV_AUTOMATION_TESTS
