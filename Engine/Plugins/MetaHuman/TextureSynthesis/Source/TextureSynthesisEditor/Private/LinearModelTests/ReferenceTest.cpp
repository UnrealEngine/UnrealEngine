// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModelTests/LinearModelTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "LinearModel.h"
#include "LinearModel/LinearModelTypes.h"
#include "ResourceSource.h"
#include "Tests/TextureSynthesisTestModel.h"

namespace UE::TextureSynthesis::LinearModel::ReferenceTests
{
using namespace UE::TextureSynthesis::LinearModel::Tests;

constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/**
 * Compares a loaded FLinearModel with the reference results under Prefix: the accessors, GetSkinTone on the parity
 * grid, and the bytes of every request (each request's own digest when bPerRequest, and the digest of all of them).
 */
void CompareWithReference(FAutomationTestBase& Test, const FString& Prefix, const FString& What, const FLinearModel& Model, TConstArrayView<FParityRequest> Requests, bool bPerRequest)
{
	TestReferenceResult(Test, Prefix + TEXT(".ModelVersion"), Model.GetModelVersion());
	TestReferenceResult(Test, Prefix + TEXT(".NumCharacters"), FString::FromInt(Model.GetNumCharacters()));
	TestReferenceResult(Test, Prefix + TEXT(".TextureSize"), FString::FromInt(Model.GetTextureSize()));
	TestReferenceResult(Test, Prefix + TEXT(".AllocatedSize"), FString::Printf(TEXT("%lld"), static_cast<int64>(Model.GetAllocatedSize())));

	FResultDigest Tones;
	for (int32 Y = 0; Y < ParitySkinToneGridSize; ++Y)
	{
		for (int32 X = 0; X < ParitySkinToneGridSize; ++X)
		{
			const FVector2f VUi(static_cast<float>(X) / static_cast<float>(ParitySkinToneGridSize - 1), static_cast<float>(Y) / static_cast<float>(ParitySkinToneGridSize - 1));
			FLinearColor Tone(-1.0f, -1.0f, -1.0f, -1.0f);
			Tones.AddInt(Model.GetSkinTone(VUi, Tone) ? 1 : 0);
			Tones.AddColor(Tone);
		}
	}
	TestReferenceResult(Test, Prefix + TEXT(".SkinToneGrid"), Tones.Finish());

	TArray<FColor> Pixels;
	Pixels.SetNumZeroed(Model.GetTextureSize() * Model.GetTextureSize());
	FResultDigest All;
	int32 NumFailed = 0;
	int32 NumDiffering = 0;
	for (int32 Index = 0; Index < Requests.Num(); ++Index)
	{
		FString Error;
		const bool bSynthesized = Model.SynthesizeAlbedo(Requests[Index].HFIndex, Requests[Index].VUi, Pixels, Error);
		if (!bSynthesized && NumFailed++ < 5)
		{
			Test.AddError(FString::Printf(TEXT("%s: SynthesizeAlbedo(%d, (%.9g, %.9g)) failed: %s"), *What, Requests[Index].HFIndex, Requests[Index].VUi.X, Requests[Index].VUi.Y, *Error));
		}
		if (bPerRequest && !TestReferenceResult(Test, FString::Printf(TEXT("%s.%d"), *Prefix, Index), HashPixels(Pixels)))
		{
			++NumDiffering;
		}
		All.AddPixels(Pixels);
	}
	TestReferenceResult(Test, Prefix + TEXT(".Albedo"), All.Finish());
	Test.TestEqual(What + TEXT(": failed syntheses"), NumFailed, 0);
	Test.TestEqual(What + TEXT(": syntheses that differ from the reference results"), NumDiffering, 0);
	Test.AddInfo(FString::Printf(TEXT("%s: %d skin tones and %d syntheses (%lld bytes) compared with the reference results; %d differ"), *What,
		ParitySkinToneGridSize * ParitySkinToneGridSize, Requests.Num(), All.GetNumBytes(), NumDiffering));
}

struct FInitErrorCase
{
	FString Name;
	FMemoryResourceSource Source;
	FString ExpectedError;
};

/** The tiny model without ts_params.json, without yellow_mask.npy, and with each NumPy error case. */
TArray<FInitErrorCase> MakeInitErrorCases()
{
	TArray<FInitErrorCase> Cases;
	{
		FInitErrorCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = TEXT("the tiny model without ts_params.json");
		MakeTinyModel(Case.Source, false);
		Case.ExpectedError = FString::Printf(TEXT("Could not load the linear model parameters memory:ts_params.json: No file ts_params.json (model version , required %s)"), RequiredModelVersion);
	}
	{
		FInitErrorCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = TEXT("a missing yellow_mask.npy");
		MakeTinyModel(Case.Source);
		Case.Source.Files.Remove(TEXT("yellow_mask.npy"));
		Case.ExpectedError = TEXT("Cannot read the linear model file memory:yellow_mask.npy: No file yellow_mask.npy");
	}
	for (const FNpyErrorCase& FileCase : MakeNpyErrorCases())
	{
		FInitErrorCase& Case = Cases.AddDefaulted_GetRef();
		Case.Name = FString::Printf(TEXT("%s in %s"), FileCase.Name, FileCase.File);
		MakeTinyModel(Case.Source);
		Case.Source.Files.Add(FileCase.File, FileCase.Bytes);
		Case.ExpectedError = FileCase.ExpectedError;
	}
	return Cases;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeReferenceTest, "TextureSynthesis.Native.Reference", UE::TextureSynthesis::LinearModel::ReferenceTests::TestFlags)

bool FTextureSynthesisNativeReferenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModel;
	using namespace UE::TextureSynthesis::LinearModel::ReferenceTests;

	TestReferenceResult(*this, TEXT("RequiredModelVersion"), FLinearModel::GetRequiredModelVersion());

	// The bundled model on several thread settings against the same recorded bytes.
	FModelData Data;
	const TSharedPtr<const IResourceSource> BundledSource = GetBundledModelSource(*this);
	if (BundledSource.IsValid() && LoadBundledModel(*this, Data))
	{
		const TArray<FParityRequest> Requests = MakeBundledParityRequests(Data.Params);
		TestEqual(TEXT("Bundled parity requests: every character x the v_ui cases"), Requests.Num(), BundledNumCharacters * VUiCasesPerCharacter);
		for (const int32 NumThreads : {0, 8, 7})
		{
			FLinearModel Model;
			FString Error;
			const bool bInit = Model.Init(*BundledSource, UE::TextureSynthesis::Tests::BundledLinearModelFolder, Error, NumThreads);
			if (!TestTrue(FString::Printf(TEXT("The bundled model loads with %d threads: %s"), NumThreads, *Error), bInit))
			{
				continue;
			}
			CompareWithReference(*this, TEXT("Parity.Bundled"), FString::Printf(TEXT("Bundled model, %d threads"), NumThreads), Model, Requests, true);
		}
	}

	// The synthetic model with each axis transform.
	for (int32 AxisTransform = 0; AxisTransform < 4; ++AxisTransform)
	{
		FSyntheticOptions Options;
		Options.AxisTransform = AxisTransform;
		FMemoryResourceSource Source;
		MakeSyntheticModel(Source, Options);
		FLinearModel Model;
		FString Error;
		const FString What = FString::Printf(TEXT("Synthetic model, axis transform %d"), AxisTransform);
		const bool bInit = Model.Init(Source, FString(), Error);
		if (TestTrue(FString::Printf(TEXT("%s loads: %s"), *What, *Error), bInit))
		{
			CompareWithReference(*this, FString::Printf(TEXT("Parity.Synthetic.%d"), AxisTransform), What, Model, MakeSyntheticParityRequests(2), false);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeInitErrorsTest, "TextureSynthesis.Native.InitErrors", UE::TextureSynthesis::LinearModel::ReferenceTests::TestFlags)

bool FTextureSynthesisNativeInitErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModel;
	using namespace UE::TextureSynthesis::LinearModel::ReferenceTests;

	for (const FInitErrorCase& Case : MakeInitErrorCases())
	{
		FLinearModel Model;
		FString Error;
		const bool bInit = Model.Init(Case.Source, FString(), Error);
		TestFalse(FString::Printf(TEXT("Init rejects %s"), *Case.Name), bInit);
		TestEqual(FString::Printf(TEXT("The Init error of %s"), *Case.Name), Error, Case.ExpectedError);
		TestFalse(FString::Printf(TEXT("The model stays invalid after %s"), *Case.Name), Model.IsValid());
	}

	// Models that load in the reference results and fail only at synthesis there; Init rejects them (DESIGN.md, section 7.1).
	struct FDeferredCase
	{
		const TCHAR* Name;
		FSyntheticOptions Options;
		const TCHAR* ExpectedError;
	};
	TArray<FDeferredCase> Cases;
	Cases.Add({TEXT("no albedo map"), FSyntheticOptions(),
		TEXT("Could not load the linear model parameters memory:ts_params.json: model.n_textures_of_type_per_chr declares 0 albedo maps; the neutral albedo needs at least one (model version 1.3-T, required 1.3)")});
	Cases.Last().Options.NumAlbedoMaps = 0;
	Cases.Add({TEXT("no HF color ranges for the resolution"), FSyntheticOptions(),
		TEXT("Could not load the linear model parameters memory:ts_params.json: characters.chr_0001.colour_ranges.HF has no entry \"4\" for the model resolution (model version 1.3-T, required 1.3)")});
	Cases.Last().Options.HFRangeKey = TEXT("8");
	Cases.Add({TEXT("v_ui_axis_transform -1"), FSyntheticOptions(),
		TEXT("Could not load the linear model parameters memory:ts_params.json: model.v_ui_axis_transform is -1; it must be 0, 1, 2 or 3 (model version 1.3-T, required 1.3)")});
	Cases.Last().Options.AxisTransform = -1;
	Cases.Add({TEXT("v_ui_axis_transform 4"), FSyntheticOptions(),
		TEXT("Could not load the linear model parameters memory:ts_params.json: model.v_ui_axis_transform is 4; it must be 0, 1, 2 or 3 (model version 1.3-T, required 1.3)")});
	Cases.Last().Options.AxisTransform = 4;
	for (const FDeferredCase& Case : Cases)
	{
		FMemoryResourceSource Source;
		MakeSyntheticModel(Source, Case.Options);
		FLinearModel Model;
		FString Error;
		const bool bInit = Model.Init(Source, FString(), Error);
		TestFalse(FString::Printf(TEXT("Init rejects a model with %s"), Case.Name), bInit);
		TestEqual(FString::Printf(TEXT("The Init error for %s"), Case.Name), Error, FString(Case.ExpectedError));
		TestFalse(FString::Printf(TEXT("The model stays invalid after %s"), Case.Name), Model.IsValid());
	}
	return true;
}

#endif
