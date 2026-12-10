// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationRun.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "LocalizationPipelineTestUtil.h"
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
			TEXT("ResourceName=%s.locres\n")
			TEXT("NativeCulture=en\n")
			TEXT("CulturesToGenerate=en\n")
			TEXT("CulturesToGenerate=fr\n"),
			*TargetName, *TargetName, *TargetName, *TargetName, *TargetName, *TargetName);
	}
}

TEST_CASE("System::Localization::Pipeline::Run::CanRunWithoutEditor", "[LocalizationPipeline]")
{
	SECTION("Every step but Gather runs without an editor")
	{
		CHECK(CanRunWithoutEditor({ TEXT("Download") }));
		CHECK(CanRunWithoutEditor({ TEXT("Import") }));
		CHECK(CanRunWithoutEditor({ TEXT("Export") }));
		CHECK(CanRunWithoutEditor({ TEXT("Compile") }));
		CHECK(CanRunWithoutEditor({ TEXT("Upload") }));
		CHECK(CanRunWithoutEditor({ TEXT("GenerateReports") }));
		CHECK(CanRunWithoutEditor({ TEXT("Download"), TEXT("Import"), TEXT("Export"), TEXT("Compile"), TEXT("GenerateReports") }));
	}

	SECTION("A Gather anywhere in the set needs an editor for the whole run")
	{
		// This is the decision that saves the editor boot, so it is worth being explicit that one Gather
		// in an otherwise native set pulls the whole run back onto the spawned-editor path.
		CHECK_FALSE(CanRunWithoutEditor({ TEXT("Gather") }));
		CHECK_FALSE(CanRunWithoutEditor({ TEXT("Import"), TEXT("Gather"), TEXT("Export") }));
	}

	SECTION("An empty set needs no editor")
	{
		CHECK(CanRunWithoutEditor({}));
	}
}

TEST_CASE("System::Localization::Pipeline::Run::Guards", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;
	const FString ProjectRoot = TestDirectory.GetPath();
	const FString ProjectDirectory = TEXT("MyProject");

	REQUIRE(WriteTestFile(
		ProjectRoot / ProjectDirectory / TEXT("Config") / TEXT("Localization") / TEXT("Alpha_Import.ini"),
		MakeCommonSettings(TEXT("Alpha"))));

	FRunRequest Request;
	Request.BatchRequest.ProjectRoot = ProjectRoot;
	Request.BatchRequest.ProjectDirectory = ProjectDirectory;
	Request.BatchRequest.ProjectName = TEXT("MyProject");
	Request.BatchRequest.ProjectNames = { TEXT("Alpha") };

	SECTION("A run asked to gather refuses rather than quietly skipping it")
	{
		// Skipping would write a manifest with nothing gathered into it and report success, which looks
		// exactly like a project that has no localizable text.
		Request.RequestedStepNames = { TEXT("Gather") };

		CHECK_FALSE(RunLocalization(Request).bSucceeded);
	}

	SECTION("A download with no provider named fails rather than finding no translations")
	{
		Request.RequestedStepNames = { TEXT("Download"), TEXT("Import") };
		Request.VendorId.Reset();

		CHECK_FALSE(RunLocalization(Request).bSucceeded);
	}

	SECTION("A download naming a provider nothing can supply fails")
	{
		// A licensee's own provider is only implemented in UAT; the native path has to say so rather
		// than run the remaining steps against .po files it never fetched.
		Request.RequestedStepNames = { TEXT("Download") };
		Request.VendorId = TEXT("SomeProviderOnlyUATKnows");

		CHECK_FALSE(RunLocalization(Request).bSucceeded);
	}

	SECTION("A run with nothing to do succeeds, having reported that it found nothing")
	{
		// Alpha has only an _Import.ini, so an export-only run finds no config file to run - and nothing
		// requires one, since neither a gather nor an upload was asked for. That is a target with no work
		// rather than a target set up wrongly, so the run succeeds having done nothing.
		Request.RequestedStepNames = { TEXT("Export") };

		const FRunResult Result = RunLocalization(Request);
		CHECK(Result.bSucceeded);
		CHECK(Result.NumConfigFiles == 0);
	}

	SECTION("A target missing a config file for a requested step fails the run")
	{
		Request.BatchRequest.ProjectNames = { TEXT("Alpha"), TEXT("Beta") };
		Request.RequestedStepNames = { TEXT("Import") };

		CHECK_FALSE(RunLocalization(Request).bSucceeded);
	}
}


TEST_CASE("System::Localization::Pipeline::Run::MonolithicConfig", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;
	const FString ProjectRoot = TestDirectory.GetPath();
	const FString ProjectDirectory = TEXT("MyProject");

	// A single-file config declaring a gather and a compile - the shape the platform targets ship, and
	// the one a caller cannot select within.
	REQUIRE(WriteTestFile(
		ProjectRoot / ProjectDirectory / TEXT("Config") / TEXT("Localization") / TEXT("Legacy.ini"),
		MakeCommonSettings(TEXT("Legacy"))
		+ TEXT("\n[GatherTextStep0]\nCommandletClass=GatherTextFromSource\n")
		+ TEXT("\n[GatherTextStep1]\nCommandletClass=GenerateTextLocalizationResource\n")));

	FRunRequest Request;
	Request.BatchRequest.ProjectRoot = ProjectRoot;
	Request.BatchRequest.ProjectDirectory = ProjectDirectory;
	Request.BatchRequest.ProjectName = TEXT("MyProject");
	Request.BatchRequest.ProjectNames = { TEXT("Legacy") };

	// Scheduled but not executed: what is being tested is which steps the job takes on, and executing
	// them would additionally depend on the target having real manifests and archives on disk.
	Request.bScheduleOnly = true;

	// As UAT's -FilterMonolithicConfigSteps, which the platform targets are run with
	Request.bFilterMonolithicConfigSteps = true;

	SECTION("Without filtering, the run refuses the file, as UAT would run its gather, which needs an editor")
	{
		Request.bFilterMonolithicConfigSteps = false;
		Request.RequestedStepNames = { TEXT("Compile") };

		const FRunResult Result = RunLocalization(Request);
		CHECK_FALSE(Result.bSucceeded);
		CHECK(Result.NumConfigFiles == 0);
	}

	SECTION("A compile-only run takes the file on and filters the gather step out of it")
	{
		// Creating a gather step needs an editor, so this only succeeds if the gather was filtered out
		// before creation - by name, since a step's phase is not known until it exists.
		Request.RequestedStepNames = { TEXT("Compile") };

		const FRunResult Result = RunLocalization(Request);
		CHECK(Result.bSucceeded);

		// The file reached the job at all, which is the half that used to be missing: before this, a
		// monolithic target contributed nothing to an import-only run and was silently not localized.
		CHECK(Result.NumConfigFiles == 1);
	}

	SECTION("An import-only run takes the file on for the same reason")
	{
		Request.RequestedStepNames = { TEXT("Import") };

		const FRunResult Result = RunLocalization(Request);
		CHECK(Result.bSucceeded);
		CHECK(Result.NumConfigFiles == 1);
	}

	SECTION("A run that does ask for the gather fails, because this process cannot run one")
	{
		// The gather is no longer filtered out, so the job tries to create it and finds nothing that
		// can supply it. Failing is right: the alternative is a manifest gathered from nothing.
		Request.RequestedStepNames = { TEXT("Gather"), TEXT("Compile") };

		CHECK_FALSE(RunLocalization(Request).bSucceeded);
	}

	SECTION("A vendor-only run takes nothing from the file")
	{
		Request.RequestedStepNames = { TEXT("Download") };

		const FRunResult Result = RunLocalization(Request);
		CHECK(Result.NumConfigFiles == 0);
	}
}


TEST_CASE("System::Localization::Pipeline::Run::DeleteDryRunFiles", "[LocalizationPipeline]")
{
	FScopedTestDirectory TestDirectory;

	FLocalizationBatch Batch;
	Batch.LocalizationTargetDirectory = TEXT("MyProject");

	const FString LocalizationPath = TestDirectory.GetPath() / TEXT("MyProject") / TEXT("Content") / TEXT("Localization") / TEXT("MyTarget");

	REQUIRE(WriteTestFile(LocalizationPath / TEXT("MyTarget_dryrun.manifest"), TEXT("{}")));
	REQUIRE(WriteTestFile(LocalizationPath / TEXT("MyTarget_dryrun.csv"), TEXT("Date/Time,Word Count")));
	REQUIRE(WriteTestFile(LocalizationPath / TEXT("fr") / TEXT("MyTarget_dryrun.po"), TEXT("")));
	REQUIRE(WriteTestFile(LocalizationPath / TEXT("MyTarget.manifest"), TEXT("{}")));
	REQUIRE(WriteTestFile(LocalizationPath / TEXT("MyTarget.csv"), TEXT("Date/Time,Word Count")));
	REQUIRE(WriteTestFile(LocalizationPath / TEXT("fr") / TEXT("MyTarget.po"), TEXT("")));

	SECTION("Every kind of dry run file is removed, however deeply nested")
	{
		REQUIRE(WriteTestFile(LocalizationPath / TEXT("Platforms") / TEXT("PS5") / TEXT("fr") / TEXT("MyTarget_dryrun.archive"), TEXT("{}")));

		CHECK(DeleteDryRunFiles({ Batch }, TestDirectory.GetPath()) == 4);
	}

	SECTION("The real files they stand in for are left alone")
	{
		DeleteDryRunFiles({ Batch }, TestDirectory.GetPath());

		IFileManager& FileManager = IFileManager::Get();
		CHECK(FileManager.FileExists(*(LocalizationPath / TEXT("MyTarget.manifest"))));
		CHECK(FileManager.FileExists(*(LocalizationPath / TEXT("MyTarget.csv"))));
		CHECK(FileManager.FileExists(*(LocalizationPath / TEXT("fr") / TEXT("MyTarget.po"))));

		CHECK_FALSE(FileManager.FileExists(*(LocalizationPath / TEXT("MyTarget_dryrun.manifest"))));
		CHECK_FALSE(FileManager.FileExists(*(LocalizationPath / TEXT("fr") / TEXT("MyTarget_dryrun.po"))));
	}

	SECTION("A file that merely looks like one of ours is not touched")
	{
		// Only the extensions a run actually writes are matched, so someone else's _dryrun file of a
		// different kind survives.
		REQUIRE(WriteTestFile(LocalizationPath / TEXT("Notes_dryrun.md"), TEXT("mine")));

		DeleteDryRunFiles({ Batch }, TestDirectory.GetPath());

		CHECK(IFileManager::Get().FileExists(*(LocalizationPath / TEXT("Notes_dryrun.md"))));
	}

#if PLATFORM_WINDOWS
	SECTION("A file that cannot be deleted is counted, so a run can refuse to read it")
	{
		// Windows will not delete a file another handle has open
		const TUniquePtr<IFileHandle> OpenDryRunFile(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*(LocalizationPath / TEXT("MyTarget_dryrun.manifest"))));
		REQUIRE(OpenDryRunFile.IsValid());

		int32 NumFailed = 0;
		CHECK(DeleteDryRunFiles({ Batch }, TestDirectory.GetPath(), &NumFailed) == 2);
		CHECK(NumFailed == 1);
	}
#endif

	SECTION("A batch with no localization directory is no trouble")
	{
		FLocalizationBatch AbsentBatch;
		AbsentBatch.LocalizationTargetDirectory = TEXT("NotHere");

		CHECK(DeleteDryRunFiles({ AbsentBatch }, TestDirectory.GetPath()) == 0);
	}
}

}
