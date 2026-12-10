// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationJobPlan.h"

#include "LocalizationPipelineTestUtil.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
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
			TEXT("CulturesToGenerate=en\n"),
			*TargetName, *TargetName, *TargetName, *TargetName, *TargetName);
	}

	bool WriteTargetConfig(const FString& TargetDirectory, const FString& TargetName, const TCHAR* StepSuffix)
	{
		return WriteTestFile(
			TargetDirectory / TEXT("Config") / TEXT("Localization") / (TargetName + StepSuffix + TEXT(".ini")),
			MakeCommonSettings(TargetName));
	}
}

TEST_CASE("System::Localization::Pipeline::JobPlan::Build", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;
	const FString ProjectRoot = TestDirectory.GetPath();
	const FString ProjectDirectory = TEXT("MyProject");
	const FString TargetDirectory = ProjectRoot / ProjectDirectory;

	REQUIRE(WriteTargetConfig(TargetDirectory, TEXT("Alpha"), TEXT("_Gather")));
	REQUIRE(WriteTargetConfig(TargetDirectory, TEXT("Alpha"), TEXT("_Import")));
	REQUIRE(WriteTargetConfig(TargetDirectory, TEXT("Alpha"), TEXT("_Export")));
	REQUIRE(WriteTargetConfig(TargetDirectory, TEXT("Alpha"), TEXT("_Compile")));
	REQUIRE(WriteTargetConfig(TargetDirectory, TEXT("Beta"), TEXT("_Gather")));
	REQUIRE(WriteTargetConfig(TargetDirectory, TEXT("Beta"), TEXT("_Import")));
	REQUIRE(WriteTargetConfig(TargetDirectory, TEXT("Beta"), TEXT("_Export")));
	REQUIRE(WriteTargetConfig(TargetDirectory, TEXT("Beta"), TEXT("_Compile")));

	FBatchRequest BatchRequest;
	BatchRequest.ProjectRoot = ProjectRoot;
	BatchRequest.ProjectDirectory = ProjectDirectory;
	BatchRequest.ProjectName = TEXT("MyProject");
	BatchRequest.ProjectNames = { TEXT("Alpha"), TEXT("Beta") };

	SECTION("Only the requested steps' config files are planned, across every target")
	{
		FJobPlan Plan;
		REQUIRE(BuildJobPlan(BatchRequest, { TEXT("Import") }, Plan));

		REQUIRE(Plan.ConfigFilePaths.Num() == 2);
		CHECK(FPaths::GetCleanFilename(Plan.ConfigFilePaths[0]) == TEXT("Alpha_Import.ini"));
		CHECK(FPaths::GetCleanFilename(Plan.ConfigFilePaths[1]) == TEXT("Beta_Import.ini"));
		CHECK_FALSE(Plan.IsEmpty());
	}

	SECTION("Planned paths are the normalized form of each step's own path, which is what dropping a step looks for")
	{
		FJobPlan Plan;
		REQUIRE(BuildJobPlan(BatchRequest, { TEXT("Import") }, Plan));
		REQUIRE(!Plan.Batches.IsEmpty());
		REQUIRE(!Plan.Batches[0].ProjectInfos.IsEmpty());

		const FProjectStepInfo* ImportStep = Plan.Batches[0].ProjectInfos[0].LocalizationSteps.FindByPredicate([](const FProjectStepInfo& Step) { return Step.Name == TEXT("Import"); });
		REQUIRE(ImportStep != nullptr);
		CHECK(Plan.ConfigFilePaths.Contains(FConfigCacheIni::NormalizeConfigIniPath(ImportStep->ConfigFilePath)));
	}

	SECTION("Within a target, steps are planned in running order whatever order they were requested in")
	{
		FJobPlan Plan;
		REQUIRE(BuildJobPlan(BatchRequest, { TEXT("Compile"), TEXT("Import"), TEXT("Export") }, Plan));

		REQUIRE(Plan.ConfigFilePaths.Num() == 6);

		// Import before Export before Compile, for Alpha and then for Beta: an export must not run before
		// the import that produced what it exports.
		CHECK(FPaths::GetCleanFilename(Plan.ConfigFilePaths[0]) == TEXT("Alpha_Import.ini"));
		CHECK(FPaths::GetCleanFilename(Plan.ConfigFilePaths[1]) == TEXT("Alpha_Export.ini"));
		CHECK(FPaths::GetCleanFilename(Plan.ConfigFilePaths[2]) == TEXT("Alpha_Compile.ini"));
		CHECK(FPaths::GetCleanFilename(Plan.ConfigFilePaths[3]) == TEXT("Beta_Import.ini"));
	}

	SECTION("A target with nothing to contribute is skipped rather than failing the plan")
	{
		// GenerateReports exists for neither target, and nothing requires it.
		FJobPlan Plan;
		REQUIRE(BuildJobPlan(BatchRequest, { TEXT("GenerateReports") }, Plan));

		CHECK(Plan.ConfigFilePaths.IsEmpty());
		CHECK(Plan.IsEmpty());

		// The batch and its targets were still resolved, so a caller can report on what it found.
		REQUIRE(Plan.Batches.Num() == 1);
		CHECK(Plan.Batches[0].ProjectInfos.Num() == 2);
	}

	SECTION("A target missing a config file for a requested step fails the whole plan")
	{
		FBatchRequest MissingRequest = BatchRequest;
		MissingRequest.ProjectNames = { TEXT("Alpha"), TEXT("Gamma") };

		FJobPlan Plan;
		CHECK_FALSE(BuildJobPlan(MissingRequest, { TEXT("Import") }, Plan));
	}

	SECTION("A request naming no targets at all plans nothing, and says so rather than failing")
	{
		FBatchRequest EmptyRequest;
		EmptyRequest.ProjectRoot = ProjectRoot;
		EmptyRequest.ProjectDirectory = ProjectDirectory;

		FJobPlan Plan;
		CHECK(BuildJobPlan(EmptyRequest, { TEXT("Import") }, Plan));
		CHECK(Plan.IsEmpty());
		CHECK(Plan.Batches.IsEmpty());
	}

	SECTION("The planned batch records where its targets' relative paths resolve against")
	{
		FJobPlan Plan;
		REQUIRE(BuildJobPlan(BatchRequest, { TEXT("Import") }, Plan));

		REQUIRE(Plan.Batches.Num() == 1);
		CHECK(Plan.Batches[0].RootLocalizationTargetDirectory == TargetDirectory);
		CHECK(Plan.Batches[0].Batch.LocalizationTargetDirectory == ProjectDirectory);
	}
}

TEST_CASE("System::Localization::Pipeline::JobPlan::ConfigListFile", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;

	const TArray<FString> ConfigFilePaths = {
		TEXT("C:/Project/Config/Localization/Alpha_Import.ini"),
		TEXT("C:/Project/Config/Localization/Beta_Import.ini"),
	};

	SECTION("The list is written one path per line, for a process that takes -ConfigList")
	{
		const FString FilePath = WriteConfigListFile(ConfigFilePaths, TestDirectory.GetPath());
		REQUIRE_FALSE(FilePath.IsEmpty());

		TArray<FString> Lines;
		REQUIRE(FFileHelper::LoadFileToStringArray(Lines, *FilePath));
		CHECK(Lines == ConfigFilePaths);
	}

	SECTION("Two runs write to different files, so concurrent gathers do not overwrite each other")
	{
		const FString FirstPath = WriteConfigListFile(ConfigFilePaths, TestDirectory.GetPath());
		const FString SecondPath = WriteConfigListFile(ConfigFilePaths, TestDirectory.GetPath());

		REQUIRE_FALSE(FirstPath.IsEmpty());
		REQUIRE_FALSE(SecondPath.IsEmpty());
		CHECK(FirstPath != SecondPath);
	}

	SECTION("A directory that does not exist yet is created")
	{
		const FString NestedDirectory = TestDirectory.GetPath() / TEXT("Saved") / TEXT("Localization");

		const FString FilePath = WriteConfigListFile(ConfigFilePaths, NestedDirectory);
		CHECK_FALSE(FilePath.IsEmpty());
	}
}

}
