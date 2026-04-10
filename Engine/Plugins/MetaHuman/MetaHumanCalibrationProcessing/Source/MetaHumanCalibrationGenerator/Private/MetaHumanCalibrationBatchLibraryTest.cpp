// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationBatchLibrary.h"
#include "MetaHumanCalibrationGeneratorConfig.h"
#include "MetaHumanCalibrationGeneratorOptions.h"
#include "CaptureData.h"

#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

#if WITH_AUTOMATION_TESTS

namespace UE::MetaHuman::CalibrationBatch::Tests
{

/**
 * Test coverage:
 *
 * These tests cover input validation and error handling only — null inputs, empty arrays,
 * mismatched array lengths, null entries among valid data, and ConstructDefaultOptionsForCaptureData
 * property derivation.
 *
 * NOT covered (requires real CaptureData assets with image sequences on disk):
 * - Successful calibration (happy path): bSuccess=true, RMSError, CalibrationAssetPath
 * - Auto frame selection with real footage
 * - Generator Init/Process failure propagation
 * - AOI construction from actual image dimensions
 * - Cancellation via FScopedSlowTask
 *
 * The happy path is verified by manual Python scripts (see test_all_functions.py).
 *
 * Future: Synthetic chessboard image generation (via OpenCV, already a module dependency)
 * could enable automated happy-path tests without shipping test data.
 */

// ============================================================
// Helpers
// ============================================================

static UMetaHumanCalibrationGeneratorConfig* MakeDefaultBoardConfig()
{
	UMetaHumanCalibrationGeneratorConfig* Config = NewObject<UMetaHumanCalibrationGeneratorConfig>();
	Config->BoardPatternWidth = 11;
	Config->BoardPatternHeight = 16;
	Config->BoardSquareSize = 0.75f;
	return Config;
}

static UMetaHumanCalibrationGeneratorOptions* MakeDefaultOptions()
{
	UMetaHumanCalibrationGeneratorOptions* Options = NewObject<UMetaHumanCalibrationGeneratorOptions>();
	Options->PackagePath.Path = TEXT("/Game/Test/BatchLibTest");
	Options->AssetName = TEXT("CC_Test");
	Options->bAutoSaveAssets = false;
	return Options;
}

static UFootageCaptureData* MakeEmptyCaptureData()
{
	return NewObject<UFootageCaptureData>();
}

// ============================================================
// 1. Input Validation — BatchGenerateCalibration (Simple API)
// ============================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchSimple_EmptyInput,
	"MetaHuman.Calibration.Batch.Simple.EmptyInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatchSimple_EmptyInput::RunTest(const FString& Parameters)
{
	TArray<FMetaHumanCalibrationBatchResult> Results =
		UMetaHumanCalibrationBatchLibrary::BatchGenerateCalibration(
			{}, MakeDefaultBoardConfig());

	TestEqual(TEXT("Empty input returns empty results"), Results.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchSimple_NullConfig,
	"MetaHuman.Calibration.Batch.Simple.NullConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatchSimple_NullConfig::RunTest(const FString& Parameters)
{
	TArray<UFootageCaptureData*> Assets = { MakeEmptyCaptureData() };

	AddExpectedError(TEXT("InBoardConfig must not be null"), EAutomationExpectedErrorFlags::Contains);

	TArray<FMetaHumanCalibrationBatchResult> Results =
		UMetaHumanCalibrationBatchLibrary::BatchGenerateCalibration(
			Assets, nullptr);

	TestEqual(TEXT("Null config returns empty results"), Results.Num(), 0);
	return true;
}

// ============================================================
// 2. Input Validation — BatchGenerateCalibrationWithOptions
// ============================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchWithOptions_EmptyInput,
	"MetaHuman.Calibration.Batch.WithOptions.EmptyInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatchWithOptions_EmptyInput::RunTest(const FString& Parameters)
{
	TArray<FMetaHumanCalibrationBatchResult> Results =
		UMetaHumanCalibrationBatchLibrary::BatchGenerateCalibrationWithOptions(
			{}, MakeDefaultBoardConfig(), {});

	TestEqual(TEXT("Empty input returns empty results"), Results.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchWithOptions_NullConfig,
	"MetaHuman.Calibration.Batch.WithOptions.NullConfig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatchWithOptions_NullConfig::RunTest(const FString& Parameters)
{
	TArray<UFootageCaptureData*> Assets = { MakeEmptyCaptureData() };
	TArray<UMetaHumanCalibrationGeneratorOptions*> Options = { MakeDefaultOptions() };

	AddExpectedError(TEXT("InBoardConfig must not be null"), EAutomationExpectedErrorFlags::Contains);

	TArray<FMetaHumanCalibrationBatchResult> Results =
		UMetaHumanCalibrationBatchLibrary::BatchGenerateCalibrationWithOptions(
			Assets, nullptr, Options);

	TestEqual(TEXT("Null config returns empty results"), Results.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchWithOptions_MismatchedArrayLengths,
	"MetaHuman.Calibration.Batch.WithOptions.MismatchedArrayLengths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatchWithOptions_MismatchedArrayLengths::RunTest(const FString& Parameters)
{
	TArray<UFootageCaptureData*> Assets = {
		MakeEmptyCaptureData(),
		MakeEmptyCaptureData(),
		MakeEmptyCaptureData()
	};
	TArray<UMetaHumanCalibrationGeneratorOptions*> Options = {
		MakeDefaultOptions(),
		MakeDefaultOptions()
	};

	AddExpectedError(TEXT("must be the same length"), EAutomationExpectedErrorFlags::Contains);

	TArray<FMetaHumanCalibrationBatchResult> Results =
		UMetaHumanCalibrationBatchLibrary::BatchGenerateCalibrationWithOptions(
			Assets, MakeDefaultBoardConfig(), Options);

	TestEqual(TEXT("Mismatched arrays return empty results"), Results.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchWithOptions_NullCaptureData,
	"MetaHuman.Calibration.Batch.WithOptions.NullCaptureData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatchWithOptions_NullCaptureData::RunTest(const FString& Parameters)
{
	TArray<UFootageCaptureData*> Assets = { nullptr };
	TArray<UMetaHumanCalibrationGeneratorOptions*> Options = { MakeDefaultOptions() };

	TArray<FMetaHumanCalibrationBatchResult> Results =
		UMetaHumanCalibrationBatchLibrary::BatchGenerateCalibrationWithOptions(
			Assets, MakeDefaultBoardConfig(), Options);

	TestEqual(TEXT("Returns one result"), Results.Num(), 1);
	TestFalse(TEXT("Result is not success"), Results[0].bSuccess);
	TestTrue(TEXT("Error message mentions null"),
		Results[0].ErrorMessage.Contains(TEXT("null")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchWithOptions_NullOptions,
	"MetaHuman.Calibration.Batch.WithOptions.NullOptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatchWithOptions_NullOptions::RunTest(const FString& Parameters)
{
	TArray<UFootageCaptureData*> Assets = { MakeEmptyCaptureData() };
	TArray<UMetaHumanCalibrationGeneratorOptions*> Options = { nullptr };

	TArray<FMetaHumanCalibrationBatchResult> Results =
		UMetaHumanCalibrationBatchLibrary::BatchGenerateCalibrationWithOptions(
			Assets, MakeDefaultBoardConfig(), Options);

	TestEqual(TEXT("Returns one result"), Results.Num(), 1);
	TestFalse(TEXT("Result is not success"), Results[0].bSuccess);
	TestTrue(TEXT("Error message mentions null"),
		Results[0].ErrorMessage.Contains(TEXT("null")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBatchWithOptions_NullAmongValid,
	"MetaHuman.Calibration.Batch.WithOptions.NullAmongValidAssets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatchWithOptions_NullAmongValid::RunTest(const FString& Parameters)
{
	// First and third are valid (but empty — they'll fail at frame selection, not null check).
	// Second is null. Verifies the loop continues past null entries.
	TArray<UFootageCaptureData*> Assets = {
		MakeEmptyCaptureData(),
		nullptr,
		MakeEmptyCaptureData()
	};
	TArray<UMetaHumanCalibrationGeneratorOptions*> Options = {
		MakeDefaultOptions(),
		MakeDefaultOptions(),
		MakeDefaultOptions()
	};

	// The two non-null entries will fail at auto frame selection (no image sequences).
	AddExpectedError(TEXT("expects 2 cameras"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedError(TEXT("No frames selected"), EAutomationExpectedErrorFlags::Contains, 2);

	TArray<FMetaHumanCalibrationBatchResult> Results =
		UMetaHumanCalibrationBatchLibrary::BatchGenerateCalibrationWithOptions(
			Assets, MakeDefaultBoardConfig(), Options);

	TestEqual(TEXT("Returns three results"), Results.Num(), 3);

	// Second entry (null) should have null error
	TestFalse(TEXT("Null entry is not success"), Results[1].bSuccess);
	TestTrue(TEXT("Null entry error mentions null"),
		Results[1].ErrorMessage.Contains(TEXT("null")));

	// First and third should have results (will fail at frame selection since no image sequences,
	// but they should NOT be skipped — they should have their own error messages).
	TestFalse(TEXT("First entry is not success (no image sequences)"), Results[0].bSuccess);
	TestFalse(TEXT("Third entry is not success (no image sequences)"), Results[2].bSuccess);
	TestFalse(TEXT("First entry error is not about null"),
		Results[0].ErrorMessage.Contains(TEXT("null")));
	TestFalse(TEXT("Third entry error is not about null"),
		Results[2].ErrorMessage.Contains(TEXT("null")));

	return true;
}

// ============================================================
// 3. ConstructDefaultOptionsForCaptureData
// ============================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConstructOptions_NullInput,
	"MetaHuman.Calibration.Batch.ConstructOptions.NullInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FConstructOptions_NullInput::RunTest(const FString& Parameters)
{
	AddExpectedError(TEXT("InCaptureData is null"), EAutomationExpectedErrorFlags::Contains);

	UMetaHumanCalibrationGeneratorOptions* Result =
		UMetaHumanCalibrationBatchLibrary::ConstructDefaultOptionsForCaptureData(nullptr);

	TestNull(TEXT("Null input returns nullptr"), Result);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConstructOptions_AssetNameDerived,
	"MetaHuman.Calibration.Batch.ConstructOptions.AssetNameDerived",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FConstructOptions_AssetNameDerived::RunTest(const FString& Parameters)
{
	UFootageCaptureData* CD = MakeEmptyCaptureData();

	UMetaHumanCalibrationGeneratorOptions* Options =
		UMetaHumanCalibrationBatchLibrary::ConstructDefaultOptionsForCaptureData(CD);

	TestNotNull(TEXT("Options created"), Options);
	TestTrue(TEXT("AssetName starts with CC_ prefix"),
		Options->AssetName.StartsWith(TEXT("CC_")));
	TestTrue(TEXT("AssetName contains the CaptureData object name"),
		Options->AssetName.Contains(CD->GetName()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConstructOptions_PackagePathDerived,
	"MetaHuman.Calibration.Batch.ConstructOptions.PackagePathDerived",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FConstructOptions_PackagePathDerived::RunTest(const FString& Parameters)
{
	UFootageCaptureData* CD = MakeEmptyCaptureData();

	UMetaHumanCalibrationGeneratorOptions* Options =
		UMetaHumanCalibrationBatchLibrary::ConstructDefaultOptionsForCaptureData(CD);

	TestNotNull(TEXT("Options created"), Options);
	// PackagePath should be the parent directory of the CaptureData asset (no subfolder).
	const FString ExpectedPath = FPackageName::GetLongPackagePath(CD->GetPackage()->GetName());
	TestEqual(TEXT("PackagePath matches CaptureData parent directory"),
		Options->PackagePath.Path, ExpectedPath);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConstructOptions_DefaultSharpness,
	"MetaHuman.Calibration.Batch.ConstructOptions.DefaultSharpness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FConstructOptions_DefaultSharpness::RunTest(const FString& Parameters)
{
	UFootageCaptureData* CD = MakeEmptyCaptureData();

	UMetaHumanCalibrationGeneratorOptions* Options =
		UMetaHumanCalibrationBatchLibrary::ConstructDefaultOptionsForCaptureData(CD);

	TestNotNull(TEXT("Options created"), Options);
	TestEqual(TEXT("Default sharpness threshold is 5.0"), Options->SharpnessThreshold, 5.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConstructOptions_AutoSaveEnabled,
	"MetaHuman.Calibration.Batch.ConstructOptions.AutoSaveEnabled",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FConstructOptions_AutoSaveEnabled::RunTest(const FString& Parameters)
{
	UFootageCaptureData* CD = MakeEmptyCaptureData();

	UMetaHumanCalibrationGeneratorOptions* Options =
		UMetaHumanCalibrationBatchLibrary::ConstructDefaultOptionsForCaptureData(CD);

	TestNotNull(TEXT("Options created"), Options);
	TestTrue(TEXT("Auto-save is enabled"), Options->bAutoSaveAssets);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConstructOptions_MultipleAssets,
	"MetaHuman.Calibration.Batch.ConstructOptions.MultipleAssetsIndependent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FConstructOptions_MultipleAssets::RunTest(const FString& Parameters)
{
	UFootageCaptureData* CD_A = MakeEmptyCaptureData();
	UFootageCaptureData* CD_B = MakeEmptyCaptureData();

	UMetaHumanCalibrationGeneratorOptions* Opts_A =
		UMetaHumanCalibrationBatchLibrary::ConstructDefaultOptionsForCaptureData(CD_A);
	UMetaHumanCalibrationGeneratorOptions* Opts_B =
		UMetaHumanCalibrationBatchLibrary::ConstructDefaultOptionsForCaptureData(CD_B);

	TestNotNull(TEXT("Options A created"), Opts_A);
	TestNotNull(TEXT("Options B created"), Opts_B);

	// Each asset gets independently derived names.
	TestTrue(TEXT("A AssetName contains CD_A name"), Opts_A->AssetName.Contains(CD_A->GetName()));
	TestTrue(TEXT("B AssetName contains CD_B name"), Opts_B->AssetName.Contains(CD_B->GetName()));

	// Not aliased — different objects with different AssetNames.
	TestFalse(TEXT("AssetNames are different"), Opts_A->AssetName == Opts_B->AssetName);

	// Both share the same PackagePath (same parent directory for transient objects)
	// but have different AssetNames, so they won't collide.
	TestTrue(TEXT("Not aliased — different UObject pointers"), Opts_A != Opts_B);

	return true;
}

// NOTE: Happy-path tests (successful calibration, AOI computation with real ImageSequences,
// Generator Init/Process failure propagation, cancellation) require real CaptureData assets
// with image sequences on disk. These are covered by manual Python verification scripts
// rather than automated tests, as the automation framework cannot generate synthetic
// calibration data.

} // namespace UE::MetaHuman::CalibrationBatch::Tests

#endif // WITH_AUTOMATION_TESTS
