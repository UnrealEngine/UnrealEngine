// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationProjectInfo.h"

#include "HAL/FileManager.h"
#include "LocalizationPipelineTestUtil.h"
#include "Misc/Paths.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	/** The [CommonSettings] keys a config file must have for its import/export settings to be readable. */
	FString MakeCommonSettings(const FString& TargetName)
	{
		return FString::Printf(
			TEXT("[CommonSettings]\n")
			TEXT("SourcePath=Content/Localization/%s\n")
			TEXT("DestinationPath=Content/Localization/%s\n")
			TEXT("ManifestName=%s.manifest\n")
			TEXT("ArchiveName=%s.archive\n")
			TEXT("PortableObjectName=%s.po\n")
			TEXT("NativeCulture=en\n")
			TEXT("CulturesToGenerate=en\n")
			TEXT("CulturesToGenerate=fr\n"),
			*TargetName, *TargetName, *TargetName, *TargetName, *TargetName);
	}

	bool WriteConfig(const FString& RootDirectory, const FString& FileName, const FString& Contents)
	{
		return WriteTestFile(RootDirectory / TEXT("Config") / TEXT("Localization") / FileName, Contents);
	}
}

TEST_CASE("System::Localization::Pipeline::ProjectInfo::Modular", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;
	const FString Root = TestDirectory.GetPath();

	REQUIRE(WriteConfig(Root, TEXT("MyTarget_Gather.ini"), MakeCommonSettings(TEXT("MyTarget"))));
	REQUIRE(WriteConfig(Root, TEXT("MyTarget_Import.ini"), MakeCommonSettings(TEXT("MyTarget"))));
	REQUIRE(WriteConfig(Root, TEXT("MyTarget_Export.ini"), MakeCommonSettings(TEXT("MyTarget"))));
	REQUIRE(WriteConfig(Root, TEXT("MyTarget_Compile.ini"), MakeCommonSettings(TEXT("MyTarget"))));

	SECTION("The steps come back in the order they have to run, not the order they were found")
	{
		FProjectInfo ProjectInfo;
		REQUIRE(GenerateProjectInfo(Root, TEXT("MyTarget"), { TEXT("Import") }, ProjectInfo));

		REQUIRE(ProjectInfo.LocalizationSteps.Num() == 4);
		CHECK(ProjectInfo.LocalizationSteps[0].Name == TEXT("Gather"));
		CHECK(ProjectInfo.LocalizationSteps[1].Name == TEXT("Import"));
		CHECK(ProjectInfo.LocalizationSteps[2].Name == TEXT("Export"));
		CHECK(ProjectInfo.LocalizationSteps[3].Name == TEXT("Compile"));
	}

	SECTION("Import and Export settings are read from their own config files")
	{
		FProjectInfo ProjectInfo;
		REQUIRE(GenerateProjectInfo(Root, TEXT("MyTarget"), { TEXT("Import") }, ProjectInfo));

		CHECK(ProjectInfo.bHasImportInfo);
		CHECK(ProjectInfo.bHasExportInfo);
		CHECK(ProjectInfo.ImportInfo.ManifestName == TEXT("MyTarget.manifest"));
		CHECK(ProjectInfo.ImportInfo.PortableObjectName == TEXT("MyTarget.po"));
		CHECK(ProjectInfo.ImportInfo.NativeCulture == TEXT("en"));
		CHECK(ProjectInfo.ImportInfo.CulturesToGenerate == TArray<FString>{ TEXT("en"), TEXT("fr") });

		// Optional, and true unless the config says otherwise.
		CHECK(ProjectInfo.ImportInfo.bUseCultureDirectory);
	}

	SECTION("Asking for a gather leaves out the separate reports config, as the gather writes them itself")
	{
		REQUIRE(WriteConfig(Root, TEXT("MyTarget_GenerateReports.ini"), MakeCommonSettings(TEXT("MyTarget"))));

		FProjectInfo ProjectInfo;
		REQUIRE(GenerateProjectInfo(Root, TEXT("MyTarget"), { TEXT("Gather"), TEXT("GenerateReports") }, ProjectInfo));

		const TArray<FString> GatherAndReports = ProjectInfo.GetConfigFilesToRun({ TEXT("Gather"), TEXT("GenerateReports") });
		REQUIRE(GatherAndReports.Num() == 1);
		CHECK(FPaths::GetCleanFilename(GatherAndReports[0]) == TEXT("MyTarget_Gather.ini"));

		const TArray<FString> ReportsOnly = ProjectInfo.GetConfigFilesToRun({ TEXT("GenerateReports") });
		REQUIRE(ReportsOnly.Num() == 1);
		CHECK(FPaths::GetCleanFilename(ReportsOnly[0]) == TEXT("MyTarget_GenerateReports.ini"));
	}

	SECTION("Only the requested steps' config files are returned")
	{
		FProjectInfo ProjectInfo;
		REQUIRE(GenerateProjectInfo(Root, TEXT("MyTarget"), { TEXT("Import") }, ProjectInfo));

		const TArray<FString> ImportOnly = ProjectInfo.GetConfigFilesToRun({ TEXT("Import") });
		REQUIRE(ImportOnly.Num() == 1);
		CHECK(FPaths::GetCleanFilename(ImportOnly[0]) == TEXT("MyTarget_Import.ini"));

		const TArray<FString> ImportAndCompile = ProjectInfo.GetConfigFilesToRun({ TEXT("Import"), TEXT("Compile") });
		CHECK(ImportAndCompile.Num() == 2);

		CHECK(ProjectInfo.GetConfigFilesToRun({ TEXT("Upload") }).IsEmpty());
	}

	SECTION("A missing config file for a requested step is an error, not a target with nothing to do")
	{
		FProjectInfo ProjectInfo;
		// Nothing wrote MyTarget_GenerateReports.ini, but no step requires it.
		CHECK(GenerateProjectInfo(Root, TEXT("MyTarget"), { TEXT("Compile") }, ProjectInfo));

		// A target that has no config files at all cannot satisfy a requested Import.
		CHECK_FALSE(GenerateProjectInfo(Root, TEXT("Absent"), { TEXT("Import") }, ProjectInfo));

		// ...but asking for nothing in particular is fine.
		CHECK(GenerateProjectInfo(Root, TEXT("Absent"), {}, ProjectInfo));
	}

	SECTION("Downloading requires the Import config, and uploading the Export config, for their settings")
	{
		FScopedTestDirectory GatherOnlyDirectory;
		REQUIRE(WriteConfig(GatherOnlyDirectory.GetPath(), TEXT("Lonely_Gather.ini"), MakeCommonSettings(TEXT("Lonely"))));

		FProjectInfo ProjectInfo;
		CHECK_FALSE(GenerateProjectInfo(GatherOnlyDirectory.GetPath(), TEXT("Lonely"), { TEXT("Download") }, ProjectInfo));
		CHECK_FALSE(GenerateProjectInfo(GatherOnlyDirectory.GetPath(), TEXT("Lonely"), { TEXT("Upload") }, ProjectInfo));
	}
}

TEST_CASE("System::Localization::Pipeline::ProjectInfo::Monolithic", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;
	const FString Root = TestDirectory.GetPath();

	REQUIRE(WriteConfig(Root, TEXT("Legacy.ini"), MakeCommonSettings(TEXT("Legacy"))));

	SECTION("A single config file becomes one Monolithic step covering everything")
	{
		FProjectInfo ProjectInfo;
		REQUIRE(GenerateProjectInfo(Root, TEXT("Legacy"), { TEXT("Import") }, ProjectInfo));

		REQUIRE(ProjectInfo.LocalizationSteps.Num() == 1);
		CHECK(ProjectInfo.LocalizationSteps[0].Name == TEXT("Monolithic"));
		CHECK(ProjectInfo.bHasImportInfo);
		CHECK(ProjectInfo.bHasExportInfo);

		// One config file means one set of settings, used in both directions.
		CHECK(ProjectInfo.ImportInfo.ManifestName == ProjectInfo.ExportInfo.ManifestName);
	}

	SECTION("A monolithic target contributes its one config file whenever any config-driven step is asked for")
	{
		FProjectInfo ProjectInfo;
		REQUIRE(GenerateProjectInfo(Root, TEXT("Legacy"), { TEXT("Import") }, ProjectInfo));

		// The file cannot be selected by step, so it contributes whole and the job narrows it by phase.
		// Were it skipped instead, an import-only run would silently not import this target at all -
		// indistinguishable from a target with no new translations.
		CHECK(ProjectInfo.GetConfigFilesToRun({ TEXT("Import") }).Num() == 1);
		CHECK(ProjectInfo.GetConfigFilesToRun({ TEXT("Compile") }).Num() == 1);
		CHECK(ProjectInfo.GetConfigFilesToRun({ TEXT("Gather") }).Num() == 1);
		CHECK(ProjectInfo.GetConfigFilesToRun({ TEXT("Monolithic") }).Num() == 1);

		// Its report step runs when the reports alone are asked for
		CHECK(ProjectInfo.GetConfigFilesToRun({ TEXT("GenerateReports") }).Num() == 1);
	}

	SECTION("A run of only vendor exchanges gets nothing from a monolithic target")
	{
		FProjectInfo ProjectInfo;
		REQUIRE(GenerateProjectInfo(Root, TEXT("Legacy"), { TEXT("Import") }, ProjectInfo));

		// Download and Upload have no config of their own, so there is nothing in this file for them -
		// scheduling it anyway would load a manifest to run no steps against.
		CHECK(ProjectInfo.GetConfigFilesToRun({ TEXT("Download") }).IsEmpty());
		CHECK(ProjectInfo.GetConfigFilesToRun({ TEXT("Upload") }).IsEmpty());
		CHECK(ProjectInfo.GetConfigFilesToRun({}).IsEmpty());
	}

	SECTION("Cultures written as +CulturesToGenerate= count as well as plain ones, as UAT reads them")
	{
		FScopedTestDirectory AddedDirectory;
		REQUIRE(WriteConfig(AddedDirectory.GetPath(), TEXT("Added.ini"), MakeCommonSettings(TEXT("Added")) + TEXT("+CulturesToGenerate=de\n")));

		FProjectInfo ProjectInfo;
		REQUIRE(GenerateProjectInfo(AddedDirectory.GetPath(), TEXT("Added"), { TEXT("Import") }, ProjectInfo));
		CHECK(ProjectInfo.ImportInfo.CulturesToGenerate == TArray<FString>{ TEXT("en"), TEXT("fr"), TEXT("de") });
	}

	SECTION("A required key missing from CommonSettings fails rather than yielding partial settings")
	{
		FScopedTestDirectory BrokenDirectory;
		REQUIRE(WriteConfig(BrokenDirectory.GetPath(), TEXT("Broken.ini"),
			TEXT("[CommonSettings]\n")
			TEXT("DestinationPath=Content/Localization/Broken\n")));

		FProjectInfo ProjectInfo;
		CHECK_FALSE(GenerateProjectInfo(BrokenDirectory.GetPath(), TEXT("Broken"), {}, ProjectInfo));
	}
}

TEST_CASE("System::Localization::Pipeline::ProjectInfo::TargetsFromDirectory", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;
	const FString ConfigDirectory = TestDirectory.GetPath() / TEXT("Config") / TEXT("Localization");

	REQUIRE(WriteTestFile(ConfigDirectory / TEXT("Alpha_Gather.ini"), TEXT("[CommonSettings]\n")));
	REQUIRE(WriteTestFile(ConfigDirectory / TEXT("Alpha_Import.ini"), TEXT("[CommonSettings]\n")));
	REQUIRE(WriteTestFile(ConfigDirectory / TEXT("Alpha_Export.ini"), TEXT("[CommonSettings]\n")));
	REQUIRE(WriteTestFile(ConfigDirectory / TEXT("Beta.ini"), TEXT("[CommonSettings]\n")));

	SECTION("A modular target's per-step files collapse back to the one target name")
	{
		const TArray<FString> Targets = GetLocalizationTargetsFromDirectory(ConfigDirectory);

		CHECK(Targets.Contains(TEXT("Alpha")));
		CHECK(Targets.Contains(TEXT("Beta")));
		CHECK(Targets.Num() == 2);
	}

	SECTION("Only the five step suffixes are stripped, so a file named for anything else stands alone")
	{
		// A file like Alpha_ImportDialogue.ini is not a step of the modular set, so it becomes a target
		// of its own rather than being folded into Alpha.
		REQUIRE(WriteTestFile(ConfigDirectory / TEXT("Alpha_ImportDialogue.ini"), TEXT("[CommonSettings]\n")));

		const TArray<FString> Targets = GetLocalizationTargetsFromDirectory(ConfigDirectory);
		CHECK(Targets.Contains(TEXT("Alpha_ImportDialogue")));
	}

	SECTION("A directory that is not there yields nothing rather than failing")
	{
		CHECK(GetLocalizationTargetsFromDirectory(TestDirectory.GetPath() / TEXT("Nowhere")).IsEmpty());
	}
}

TEST_CASE("System::Localization::Pipeline::ProjectInfo::SplitPlatformNames", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;
	const FString Root = TestDirectory.GetPath();

	const FString PlatformsPath = Root / TEXT("Content") / TEXT("Localization") / TEXT("MyTarget") / FPaths::GetPlatformLocalizationFolderName();
	REQUIRE(WriteTestFile(PlatformsPath / TEXT("PS5") / TEXT("en") / TEXT("MyTarget.po"), TEXT("")));
	REQUIRE(WriteTestFile(PlatformsPath / TEXT("Switch") / TEXT("en") / TEXT("MyTarget.po"), TEXT("")));

	SECTION("The split platforms are whichever sub-folders exist, since the config does not name them")
	{
		FProjectImportExportInfo Info;
		Info.DestinationPath = TEXT("Content/Localization/MyTarget");
		Info.bUseCultureDirectory = true;

		Info.CalculateSplitPlatformNames(Root);

		CHECK(Info.SplitPlatformNames.Num() == 2);
		CHECK(Info.SplitPlatformNames.Contains(TEXT("PS5")));
		CHECK(Info.SplitPlatformNames.Contains(TEXT("Switch")));
	}

	SECTION("A target that puts every culture in one file never splits by platform")
	{
		FProjectImportExportInfo Info;
		Info.DestinationPath = TEXT("Content/Localization/MyTarget");
		Info.bUseCultureDirectory = false;

		Info.CalculateSplitPlatformNames(Root);

		CHECK(Info.SplitPlatformNames.IsEmpty());
	}
}

}
