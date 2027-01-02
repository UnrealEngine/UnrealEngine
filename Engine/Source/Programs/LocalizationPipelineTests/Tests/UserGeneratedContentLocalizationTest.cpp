// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "UserGeneratedContentLocalizationExport.h"

#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/TextKey.h"
#include "Internationalization/TextLocalizationResource.h"
#include "LocalizationPipelineTestUtil.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "TestHarness.h"
#include "Tests/FakeSourceControlProvider.h"

namespace UE::Localization::Pipeline::Tests
{

using UE::SourceControl::Testing::FFakeSourceControlProvider;
using UE::SourceControl::Testing::FFakeSourceControlStateData;
using UE::SourceControl::Testing::FScopedFakeSourceControl;

namespace
{
	const TCHAR* const TargetName = TEXT("TestUGC");

	FString MakePOEntry(const TCHAR* Key, const TCHAR* Source, const TCHAR* Translation)
	{
		return FString::Printf(TEXT("#. Key:\t%s\n#: Test\nmsgctxt \"TestNamespace,%s\"\nmsgid \"%s\"\nmsgstr \"%s\"\n\n"), Key, Key, Source, Translation);
	}

	bool WritePOFile(const FString& TargetDirectory, const TCHAR* Culture, const FString& Entries)
	{
		const FString Header = FString::Printf(TEXT("msgid \"\"\nmsgstr \"\"\n\"Language: %s\\n\"\n\"Content-Type: text/plain; charset=UTF-8\\n\"\n\n"), Culture);
		return WriteTestFile(UserGeneratedContentLocalization::GetLocalizationTargetPOFile(TargetName, TargetDirectory, Culture), Header + Entries);
	}

	FString ReadPOFile(const FString& TargetDirectory, const TCHAR* Culture)
	{
		FString Contents;
		FFileHelper::LoadFileToString(Contents, *UserGeneratedContentLocalization::GetLocalizationTargetPOFile(TargetName, TargetDirectory, Culture));
		return Contents;
	}

	FString FindLocalizedString(const FTextLocalizationResource& LocRes, const TCHAR* Key)
	{
		const FTextLocalizationResource::FEntry* Entry = LocRes.Entries.Find(FTextId(TEXT("TestNamespace"), Key));
		return Entry && Entry->LocalizedString ? **Entry->LocalizedString : FString();
	}

	/** The directory the gather commandlet works in, which its config names. */
	FString GetGatherDirectory(const FString& ConfigFilename)
	{
		FConfigFile GatherConfig;
		GatherConfig.Read(ConfigFilename);
		FString Directory;
		REQUIRE(GatherConfig.GetString(TEXT("CommonSettings"), TEXT("DestinationPath"), Directory));
		return Directory;
	}

	/** A content plugin on disk that the plugin manager knows, and whose localization target is called TargetName. */
	class FScopedTestPlugin
	{
	public:
		FScopedTestPlugin()
		{
			const FString PluginName = TEXT("TestPlugin") + FGuid::NewGuid().ToString();
			Filename = FPaths::ConvertRelativePathToFull(TestDirectory.GetPath() / PluginName / PluginName + TEXT(".uplugin"));
			REQUIRE(WriteTestFile(Filename, FString::Printf(TEXT("{ \"FileVersion\": 3, \"CanContainContent\": true, \"UGCLocalizationTargetName\": \"%s\" }"), TargetName)));
			REQUIRE(IPluginManager::Get().AddToPluginsList(Filename));
			Plugin = IPluginManager::Get().FindPlugin(PluginName);
			REQUIRE(Plugin.IsValid());
		}

		~FScopedTestPlugin()
		{
			Plugin.Reset();
			IPluginManager::Get().RemoveFromPluginsList(Filename);
		}

		FString Filename;
		TSharedPtr<IPlugin> Plugin;

	private:
		FScopedTestDirectory TestDirectory;
	};
}

TEST_CASE("System::Localization::UserGeneratedContent::CompileLocalization", "[LocalizationPipeline]")
{
	const FScopedTestDirectory TestDirectory;
	const FString InputDirectory = TestDirectory.GetPath() / TEXT("Input");
	const FString OutputDirectory = TestDirectory.GetPath() / TEXT("Output");

	SECTION("A target without a descriptor has nothing to compile, which is not an error")
	{
		CHECK(UserGeneratedContentLocalization::CompileLocalization(TargetName, InputDirectory, OutputDirectory));
		CHECK_FALSE(FPaths::DirectoryExists(OutputDirectory));
	}

	SECTION("The source data is compiled to the files the game loads, without the cultures the project doesn't have")
	{
		FUserGeneratedContentLocalizationDescriptor Descriptor;
		Descriptor.NativeCulture = TEXT("en");
		Descriptor.CulturesToGenerate = { TEXT("en"), TEXT("de"), TEXT("fr") };
		REQUIRE(Descriptor.ToJsonFile(*UserGeneratedContentLocalization::GetLocalizationTargetUGCLocFile(TargetName, InputDirectory)));
		REQUIRE(WritePOFile(InputDirectory, TEXT("en"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Hello"))));
		REQUIRE(WritePOFile(InputDirectory, TEXT("de"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Hallo"))));
		REQUIRE(WritePOFile(InputDirectory, TEXT("fr"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Bonjour"))));

		FUserGeneratedContentLocalizationDescriptor ProjectDescriptor;
		ProjectDescriptor.NativeCulture = TEXT("en");
		ProjectDescriptor.CulturesToGenerate = { TEXT("en"), TEXT("de") };
		REQUIRE(UserGeneratedContentLocalization::CompileLocalization(TargetName, InputDirectory, OutputDirectory, &ProjectDescriptor));

		FTextLocalizationMetaDataResource LocMeta;
		REQUIRE(LocMeta.LoadFromFile(OutputDirectory / TEXT("TestUGC.locmeta")));
		CHECK(LocMeta.bIsUGC);
		CHECK(LocMeta.NativeCulture == TEXT("en"));

		FTextLocalizationResource LocRes;
		REQUIRE(LocRes.LoadFromFile(OutputDirectory / TEXT("de/TestUGC.locres"), /*Priority*/0));
		CHECK(FindLocalizedString(LocRes, TEXT("Hello")) == TEXT("Hallo"));
		CHECK(FPaths::FileExists(OutputDirectory / TEXT("en/TestUGC.locres")));
		CHECK_FALSE(FPaths::FileExists(OutputDirectory / TEXT("fr/TestUGC.locres")));
	}
}

TEST_CASE("System::Localization::UserGeneratedContent::MergeLocalization", "[LocalizationPipeline]")
{
	using namespace UserGeneratedContentLocalization;

	const FScopedTestDirectory TestDirectory;
	const FString SourceDirectory = TestDirectory.GetPath() / TEXT("Source");
	const FString DestDirectory = TestDirectory.GetPath() / TEXT("Dest");
	FScopedFakeSourceControl SourceControl;

	REQUIRE(WritePOFile(SourceDirectory, TEXT("de"),
		MakePOEntry(TEXT("Translated"), TEXT("One"), TEXT("Source one"))
		+ MakePOEntry(TEXT("Untranslated"), TEXT("Two"), TEXT("Source two"))
		+ MakePOEntry(TEXT("Missing"), TEXT("Three"), TEXT("Source three"))));
	REQUIRE(WritePOFile(DestDirectory, TEXT("de"),
		MakePOEntry(TEXT("Translated"), TEXT("One"), TEXT("Dest one"))
		+ MakePOEntry(TEXT("Untranslated"), TEXT("Two"), TEXT(""))));

	SECTION("Untranslated keeps the translations dest already has")
	{
		REQUIRE(MergeLocalization(TargetName, SourceDirectory, TargetName, DestDirectory, EMergeLocalizationMode::Untranslated, /*bOnlyIfSourceFileNewer*/false));
		const FString Contents = ReadPOFile(DestDirectory, TEXT("de"));
		CHECK(Contents.Contains(TEXT("\"Dest one\"")));
		CHECK_FALSE(Contents.Contains(TEXT("\"Source one\"")));
		CHECK(Contents.Contains(TEXT("\"Source two\"")));
		CHECK(Contents.Contains(TEXT("\"Source three\"")));

		CHECK(SourceControl.GetFake().NumCheckOuts == 1);
		CHECK(SourceControl.GetFake().LastCheckedOutFiles == TArray<FString>{ FPaths::ConvertRelativePathToFull(GetLocalizationTargetPOFile(TargetName, DestDirectory, TEXT("de"))) });
	}

	SECTION("All replaces them")
	{
		REQUIRE(MergeLocalization(TargetName, SourceDirectory, TargetName, DestDirectory, EMergeLocalizationMode::All, /*bOnlyIfSourceFileNewer*/false));
		const FString Contents = ReadPOFile(DestDirectory, TEXT("de"));
		CHECK_FALSE(Contents.Contains(TEXT("\"Dest one\"")));
		CHECK(Contents.Contains(TEXT("\"Source one\"")));
	}

	SECTION("A source file older than dest is skipped when asked to")
	{
		const FString SourceFilename = GetLocalizationTargetPOFile(TargetName, SourceDirectory, TEXT("de"));
		REQUIRE(IFileManager::Get().SetTimeStamp(*SourceFilename, FDateTime(2020, 1, 1)));
		const FString ContentsBefore = ReadPOFile(DestDirectory, TEXT("de"));
		REQUIRE(MergeLocalization(TargetName, SourceDirectory, TargetName, DestDirectory, EMergeLocalizationMode::All, /*bOnlyIfSourceFileNewer*/true));
		CHECK(ReadPOFile(DestDirectory, TEXT("de")) == ContentsBefore);
		CHECK(SourceControl.GetFake().NumCheckOuts == 0);
	}

	SECTION("A file dest doesn't have is copied")
	{
		REQUIRE(WritePOFile(SourceDirectory, TEXT("fr"), MakePOEntry(TEXT("Translated"), TEXT("One"), TEXT("Un"))));
		REQUIRE(MergeLocalization(TargetName, SourceDirectory, TargetName, DestDirectory, EMergeLocalizationMode::Untranslated, /*bOnlyIfSourceFileNewer*/false));
		CHECK(ReadPOFile(DestDirectory, TEXT("fr")) == ReadPOFile(SourceDirectory, TEXT("fr")));
	}

	// Catches: the comparison of the two times is the wrong way round, so that new translations never arrive.
	SECTION("A source file newer than dest is merged when only newer ones are asked for")
	{
		REQUIRE(IFileManager::Get().SetTimeStamp(*GetLocalizationTargetPOFile(TargetName, DestDirectory, TEXT("de")), FDateTime(2020, 1, 1)));
		CHECK(MergeLocalization(TargetName, SourceDirectory, TargetName, DestDirectory, EMergeLocalizationMode::All, /*bOnlyIfSourceFileNewer*/true));
		CHECK(ReadPOFile(DestDirectory, TEXT("de")).Contains(TEXT("\"Source one\"")));
	}

	// Catches: merging the same translations again checks out every file.
	SECTION("A file with the same translations is not checked out")
	{
		REQUIRE(WriteTestFile(GetLocalizationTargetPOFile(TargetName, DestDirectory, TEXT("de")), ReadPOFile(SourceDirectory, TEXT("de"))));
		CHECK(MergeLocalization(TargetName, SourceDirectory, TargetName, DestDirectory, EMergeLocalizationMode::All, /*bOnlyIfSourceFileNewer*/false));
		CHECK(SourceControl.GetFake().NumCheckOuts == 0);
	}

	// Catches: a damaged file counts as an empty one, and the merge reports success or writes over the translations.
	SECTION("A file that can't be parsed fails the merge and changes nothing")
	{
		FString DamagedDirectory = SourceDirectory;
		SECTION("Source")
		{
		}
		SECTION("Dest")
		{
			DamagedDirectory = DestDirectory;
		}
		REQUIRE(WriteTestFile(GetLocalizationTargetPOFile(TargetName, DamagedDirectory, TEXT("de")), TEXT("msgctxt without quotes\n")));
		const FString ContentsBefore = ReadPOFile(DestDirectory, TEXT("de"));
		CHECK_FALSE(MergeLocalization(TargetName, SourceDirectory, TargetName, DestDirectory, EMergeLocalizationMode::All, /*bOnlyIfSourceFileNewer*/false));
		CHECK(ReadPOFile(DestDirectory, TEXT("de")) == ContentsBefore);
		CHECK(SourceControl.GetFake().NumCheckOuts == 0);
	}
}

TEST_CASE("System::Localization::UserGeneratedContent::ExportAndCleanupLocalization", "[LocalizationPipeline]")
{
	using namespace UserGeneratedContentLocalization;

	const FScopedTestPlugin TestPlugin;
	const TArray<TSharedRef<IPlugin>> Plugins = { TestPlugin.Plugin.ToSharedRef() };
	const FString TargetDirectory = GetLocalizationTargetDirectory(Plugins[0]);
	const FString GermanPOFile = GetLocalizationTargetPOFile(TargetName, TargetDirectory, TEXT("de"));
	const FString UGCLocFile = GetLocalizationTargetUGCLocFile(TargetName, TargetDirectory);
	FScopedFakeSourceControl SourceControl;
	FFakeSourceControlProvider& Provider = SourceControl.GetFake();

	FExportLocalizationOptions ExportOptions;
	ExportOptions.UGCLocDescriptor.NativeCulture = TEXT("en");
	ExportOptions.UGCLocDescriptor.CulturesToGenerate = { TEXT("en"), TEXT("de") };

	SECTION("A failed gather changes nothing")
	{
		CHECK_FALSE(ExportLocalization(Plugins, ExportOptions, [](const FString&, FString&) { return 1; }));
		CHECK_FALSE(FPaths::DirectoryExists(TargetDirectory));
		CHECK(Plugins[0]->GetDescriptor().LocalizationTargets.IsEmpty());
		CHECK(Provider.NumCheckOuts == 0);
	}

	SECTION("A successful gather is copied to the plugin, and cleaned up again")
	{
		// Stands in for the gather commandlet, which writes its PO files to the directory its config names
		FString ScratchDirectory;
		const bool bExported = ExportLocalization(Plugins, ExportOptions, [&ScratchDirectory](const FString& ConfigFilename, FString&)
		{
			ScratchDirectory = GetGatherDirectory(ConfigFilename);
			return WritePOFile(ScratchDirectory, TEXT("de"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Hallo"))) ? 0 : 1;
		});
		REQUIRE(bExported);

		CHECK(ReadPOFile(TargetDirectory, TEXT("de")).Contains(TEXT("\"Hallo\"")));
		FUserGeneratedContentLocalizationDescriptor ExportedDescriptor;
		REQUIRE(ExportedDescriptor.FromJsonFile(*UGCLocFile));
		CHECK(ExportedDescriptor.CulturesToGenerate == ExportOptions.UGCLocDescriptor.CulturesToGenerate);
		CHECK_FALSE(FPaths::DirectoryExists(ScratchDirectory));

		// The game only loads the target if the plugin lists it
		FText FailReason;
		FPluginDescriptor PluginDescriptor;
		REQUIRE(PluginDescriptor.Load(TestPlugin.Filename, FailReason));
		REQUIRE(PluginDescriptor.LocalizationTargets.Num() == 1);
		CHECK(PluginDescriptor.LocalizationTargets[0].Name == TargetName);
		CHECK(PluginDescriptor.LocalizationTargets[0].LoadingPolicy == ELocalizationTargetDescriptorLoadingPolicy::Game);

		CHECK(Provider.NumCheckOuts == 1);
		CHECK(Provider.LastCheckedOutFiles.Num() == 3);
		CHECK(Provider.LastCheckedOutFiles.Contains(GermanPOFile));
		CHECK(Provider.LastCheckedOutFiles.Contains(UGCLocFile));
		CHECK(Provider.LastCheckedOutFiles.Contains(TestPlugin.Filename));

		FFakeSourceControlStateData CanDelete;
		CanDelete.bCanDelete = true;
		Provider.SetStateFor(GermanPOFile, CanDelete);
		Provider.SetStateFor(UGCLocFile, CanDelete);

		// A culture the project no longer has loses its file, and nothing else goes
		FUserGeneratedContentLocalizationDescriptor ProjectDescriptor;
		ProjectDescriptor.NativeCulture = TEXT("en");
		CleanupLocalization(Plugins, {}, ProjectDescriptor, /*bSilent*/true);
		CHECK_FALSE(FPaths::FileExists(GermanPOFile));
		CHECK(FPaths::FileExists(UGCLocFile));
		CHECK(Provider.NumDeletes == 1);
		CHECK(Provider.LastDeletedFiles == TArray<FString>{ GermanPOFile });
		CHECK(Plugins[0]->GetDescriptor().LocalizationTargets.Num() == 1);

		// A plugin that is removed loses everything, including the target in its descriptor
		CleanupLocalization({}, Plugins, ProjectDescriptor, /*bSilent*/true);
		CHECK_FALSE(FPaths::FileExists(UGCLocFile));
		CHECK(Provider.NumDeletes == 2);
		CHECK(Provider.LastDeletedFiles == TArray<FString>{ UGCLocFile });
		CHECK(Plugins[0]->GetDescriptor().LocalizationTargets.IsEmpty());
		CHECK(Provider.NumCheckOuts == 2);
		CHECK(Provider.LastCheckedOutFiles == TArray<FString>{ TestPlugin.Filename });
	}

	// Catches: the gather starts from nothing and the plugin loses its translations, or every export checks out every file.
	SECTION("The gather starts from the plugin's translations, and only the files it changed are checked out")
	{
		REQUIRE(WritePOFile(TargetDirectory, TEXT("de"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Hallo"))));
		FString SeededTranslations;
		// The editor can fail after the gather itself went well
		REQUIRE(ExportLocalization(Plugins, ExportOptions, [&SeededTranslations](const FString& ConfigFilename, FString& Output)
		{
			const FString ScratchDirectory = GetGatherDirectory(ConfigFilename);
			SeededTranslations = ReadPOFile(ScratchDirectory, TEXT("de"));
			Output = TEXT("GatherText completed with exit code 0");
			return WritePOFile(ScratchDirectory, TEXT("en"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Hello"))) ? 3 : 1;
		}));

		CHECK(SeededTranslations.Contains(TEXT("\"Hallo\"")));
		CHECK(ReadPOFile(TargetDirectory, TEXT("de")).Contains(TEXT("\"Hallo\"")));
		CHECK(FPaths::FileExists(GetLocalizationTargetPOFile(TargetName, TargetDirectory, TEXT("en"))));

		CHECK(Provider.NumCheckOuts == 1);
		CHECK(Provider.LastCheckedOutFiles.Num() == 3);
		CHECK_FALSE(Provider.LastCheckedOutFiles.Contains(GermanPOFile));
	}

	// Catches: an export to another directory changes the plugin, or mixes up which of the two sets of translations wins.
	SECTION("With another root directory the plugin only fills in what is missing there, and doesn't change")
	{
		const FScopedTestDirectory OtherRoot;
		ExportOptions.LocalizationTargetRootDirectoryOverride = FPaths::ConvertRelativePathToFull(OtherRoot.GetPath());
		ExportOptions.MergeProjectDataWithRootDirectoryOverrideData = EMergeLocalizationMode::Untranslated;
		const FString OtherDirectory = GetLocalizationTargetDirectory(Plugins[0], ExportOptions.LocalizationTargetRootDirectoryOverride);

		REQUIRE(WritePOFile(OtherDirectory, TEXT("de"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Servus")) + MakePOEntry(TEXT("Bye"), TEXT("Bye"), TEXT(""))));
		REQUIRE(WritePOFile(TargetDirectory, TEXT("de"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Hallo")) + MakePOEntry(TEXT("Bye"), TEXT("Bye"), TEXT("Ade"))));
		// The export works on a copy of the other file. The plugin's file only counts as newer if that copy keeps the time.
		REQUIRE(IFileManager::Get().SetTimeStamp(*GetLocalizationTargetPOFile(TargetName, OtherDirectory, TEXT("de")), FDateTime(2020, 1, 1)));
		REQUIRE(IFileManager::Get().SetTimeStamp(*GermanPOFile, FDateTime(2021, 1, 1)));

		const FString PluginTranslations = ReadPOFile(TargetDirectory, TEXT("de"));
		REQUIRE(ExportLocalization(Plugins, ExportOptions, [](const FString&, FString&) { return 0; }));

		const FString Exported = ReadPOFile(OtherDirectory, TEXT("de")).Replace(TEXT("\r\n"), TEXT("\n"));
		CHECK(Exported.Contains(TEXT("msgid \"Hello\"\nmsgstr \"Servus\"")));
		CHECK_FALSE(Exported.Contains(TEXT("\"Hallo\"")));
		CHECK(Exported.Contains(TEXT("msgid \"Bye\"\nmsgstr \"Ade\"")));

		CHECK(ReadPOFile(TargetDirectory, TEXT("de")) == PluginTranslations);
		CHECK_FALSE(FPaths::FileExists(UGCLocFile));
		CHECK(Plugins[0]->GetDescriptor().LocalizationTargets.IsEmpty());
		CHECK(Provider.NumCheckOuts == 0);
	}

	// Catches: without source control nothing is deleted, or a project without cultures keeps a target that has no data.
	SECTION("Without source control and cultures the clean-up removes the files and the plugin's target")
	{
		Provider.bIsEnabled = false;
		REQUIRE(WritePOFile(TargetDirectory, TEXT("de"), MakePOEntry(TEXT("Hello"), TEXT("Hello"), TEXT("Hallo"))));
		REQUIRE(ExportLocalization(Plugins, ExportOptions, [](const FString&, FString&) { return 0; }));
		REQUIRE(FPaths::FileExists(UGCLocFile));
		REQUIRE(Plugins[0]->GetDescriptor().LocalizationTargets.Num() == 1);

		CleanupLocalization(Plugins, {}, FUserGeneratedContentLocalizationDescriptor(), /*bSilent*/true);
		CHECK_FALSE(FPaths::DirectoryExists(FPaths::GetPath(GermanPOFile)));
		CHECK_FALSE(FPaths::FileExists(UGCLocFile));
		CHECK(Plugins[0]->GetDescriptor().LocalizationTargets.IsEmpty());
		CHECK(Provider.NumDeletes == 0);
	}
}

}

#endif // WITH_DEV_AUTOMATION_TESTS
