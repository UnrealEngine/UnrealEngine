// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "DynamicRHI.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TextureModel.h"
#include "TextureSynthesisTestUtils.h"

namespace UE::TextureSynthesis::Tests
{
	/** The four test characters of DESIGN.md section 19, from light to dark skin, as 0-based HF indices. */
	static const int32 BaselineHFIndices[] = { 94, 15, 62, 19 };

	static TSharedRef<FJsonObject> MakeTimingsJson(const FSynthesisTimings& Timings)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("total_seconds"), Timings.TotalSeconds);

		TArray<TSharedPtr<FJsonValue>> Steps;
		for (const FSynthesisStep& Step : Timings.Steps)
		{
			TSharedRef<FJsonObject> StepObject = MakeShared<FJsonObject>();
			StepObject->SetStringField(TEXT("name"), Step.Name);
			StepObject->SetNumberField(TEXT("cpu_seconds"), Step.CPUSeconds);
			StepObject->SetNumberField(TEXT("gpu_seconds"), Step.GPUSeconds);
			StepObject->SetBoolField(TEXT("cached"), Step.bCached);
			Steps.Add(MakeShared<FJsonValueObject>(StepObject));
		}
		Object->SetArrayField(TEXT("steps"), Steps);
		return Object;
	}

	static FString ColorToHex(const FColor& Color)
	{
		return FString::Printf(TEXT("#%02X%02X%02X"), Color.R, Color.G, Color.B);
	}

	/**
	 * Facing rule of FHeadMeshView: Z up, face along +Y. The nose tip (largest Y) must be in front of the ears (the
	 * corners with the largest |X|), and the top of the head must be above the nose.
	 */
	static TSharedRef<FJsonObject> CheckFacing(const FHeadMesh& Head, bool& bOutFacingOk)
	{
		FBox3f Bounds(ForceInit);
		FVector3f NoseTip(0.0f, -UE_BIG_NUMBER, 0.0f);
		for (const FVector3f& Position : Head.Positions)
		{
			Bounds += Position;
			if (Position.Y > NoseTip.Y)
			{
				NoseTip = Position;
			}
		}

		const float EarThresholdX = 0.95f * FMath::Max(FMath::Abs(Bounds.Min.X), FMath::Abs(Bounds.Max.X));
		double EarYSum = 0.0;
		int32 NumEarCorners = 0;
		for (const FVector3f& Position : Head.Positions)
		{
			if (FMath::Abs(Position.X) >= EarThresholdX)
			{
				EarYSum += Position.Y;
				++NumEarCorners;
			}
		}
		const double EarY = NumEarCorners > 0 ? EarYSum / NumEarCorners : 0.0;

		bOutFacingOk = NumEarCorners > 0 && NoseTip.Y > EarY && Bounds.Max.Z > NoseTip.Z;

		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("nose_y"), NoseTip.Y);
		Object->SetNumberField(TEXT("nose_z"), NoseTip.Z);
		Object->SetNumberField(TEXT("ear_y"), EarY);
		Object->SetNumberField(TEXT("top_z"), Bounds.Max.Z);
		Object->SetNumberField(TEXT("min_z"), Bounds.Min.Z);
		Object->SetBoolField(TEXT("ok"), bOutFacingOk);
		return Object;
	}
}

/**
 * Baseline of the texture synthesis: synthesizes the FNv1 archetype face for the four test characters and writes the
 * PNGs, the timings and the request reports to -TSBaselineDir=<dir> (default Saved/TextureSynthesisBaseline). Needs a
 * real RHI (skipped under -nullrhi) and the test head (skipped without it). The images are compared outside the test,
 * across machines and RHIs.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisBaselineFNv1ArchetypeTest,
	"TextureSynthesis.Baseline.FNv1Archetype", EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisBaselineFNv1ArchetypeTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("The baseline renders and needs a GPU; skipping."));
		return true;
	}
	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}

	FString OutputDir = FPaths::ProjectSavedDir() / TEXT("TextureSynthesisBaseline");
	FParse::Value(FCommandLine::Get(), TEXT("TSBaselineDir="), OutputDir);
	IFileManager::Get().MakeDirectory(*OutputDir, true);

	FString Error;

	TSharedRef<FJsonObject> Results = MakeShared<FJsonObject>();
	Results->SetStringField(TEXT("rhi"), GDynamicRHI ? FString(GDynamicRHI->GetName()) : FString(TEXT("none")));
	Results->SetStringField(TEXT("adapter"), GRHIGlobals.GpuInfo.AdapterName);
	Results->SetNumberField(TEXT("num_triangles"), Head.NumTriangles());

	bool bFacingOk = false;
	Results->SetObjectField(TEXT("facing"), CheckFacing(Head, bFacingOk));
	TestTrue(TEXT("FNv1 archetype faces +Y with Z up"), bFacingOk);

	FTextureModel Model;
	const double LoadStart = FPlatformTime::Seconds();
	if (!TestTrueWithError(*this, TEXT("Model loads"), Model.Load(FString(), Error), Error))
	{
		return false;
	}
	Results->SetNumberField(TEXT("load_seconds"), FPlatformTime::Seconds() - LoadStart);

	if (!TestTrueWithError(*this, TEXT("SetHeadMesh"), Model.SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error), Error))
	{
		return false;
	}

	const FHeadLayoutReport& LayoutReport = Model.GetHeadLayoutReport();
	TSharedRef<FJsonObject> LayoutObject = MakeShared<FJsonObject>();
	LayoutObject->SetStringField(TEXT("layout"), LexToString(LayoutReport.Layout));
	LayoutObject->SetNumberField(TEXT("overlap_best"), LayoutReport.OverlapBest);
	LayoutObject->SetNumberField(TEXT("overlap_second"), LayoutReport.OverlapSecond);
	LayoutObject->SetStringField(TEXT("status"), LayoutReport.Status);
	Results->SetObjectField(TEXT("layout"), LayoutObject);

	FColor SkinColor;
	FColor LipColor;
	if (!TestTrue(TEXT("Skin picker color"), Model.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, SkinColor, Error))
		|| !TestTrue(TEXT("Lip picker color"), Model.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, LipColor, Error)))
	{
		return false;
	}

	const FIntPoint Size = Model.GetTextureSize();
	TestEqual(TEXT("FNv1 texture size"), Size, FIntPoint(2048, 1024));

	TArray<TSharedPtr<FJsonValue>> Cases;
	TArray<FColor> FirstPixels;
	FSynthesizeParams FirstParams;
	for (int32 CaseIndex = 0; CaseIndex < UE_ARRAY_COUNT(BaselineHFIndices); ++CaseIndex)
	{
		FSynthesizeParams Params;
		Params.SkinColor = SkinColor;
		Params.LipColor = LipColor;
		Params.HFIndex = BaselineHFIndices[CaseIndex];
		Params.Resolution = Size;

		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(Size.X * Size.Y);
		if (!TestTrueWithError(*this, FString::Printf(TEXT("GetTexture %s"), *Model.GetCharacterName(Params.HFIndex)), Model.GetTexture(Pixels, Params, Error), Error))
		{
			return false;
		}

		const FString FileName = FString::Printf(TEXT("fnv1_archetype_%s.png"), *Model.GetCharacterName(Params.HFIndex));
		TestTrue(TEXT("PNG written"), FImageUtils::SaveImageByExtension(*(OutputDir / FileName), FImageView(Pixels.GetData(), Size.X, Size.Y, EGammaSpace::sRGB)));

		const FTextureRequestReport& Report = Model.GetLastRequestReport();
		TSharedRef<FJsonObject> CaseObject = MakeShared<FJsonObject>();
		CaseObject->SetStringField(TEXT("character"), Model.GetCharacterName(Params.HFIndex));
		CaseObject->SetNumberField(TEXT("hf_index"), Params.HFIndex);
		CaseObject->SetStringField(TEXT("file"), FileName);
		CaseObject->SetStringField(TEXT("skin"), ColorToHex(SkinColor));
		CaseObject->SetStringField(TEXT("lip"), ColorToHex(LipColor));
		CaseObject->SetNumberField(TEXT("delta_e00"), Report.DeltaE00);
		CaseObject->SetBoolField(TEXT("baked_head_maps"), Report.bBakedHeadMaps);
		CaseObject->SetObjectField(TEXT("timings"), MakeTimingsJson(Model.GetLastRequestTimings()));
		Cases.Add(MakeShared<FJsonValueObject>(CaseObject));

		if (CaseIndex == 0)
		{
			FirstPixels = MoveTemp(Pixels);
			FirstParams = Params;
			Results->SetObjectField(TEXT("bake_timings"), MakeTimingsJson(Model.GetLastBakeTimings()));
		}
	}
	Results->SetArrayField(TEXT("cases"), Cases);

	// A repeated request must reuse the bake and give the same bytes.
	TArray<FColor> RepeatPixels;
	RepeatPixels.SetNumUninitialized(Size.X * Size.Y);
	TestTrue(TEXT("Repeated request"), Model.GetTexture(RepeatPixels, FirstParams, Error));
	const bool bDeterministic = RepeatPixels == FirstPixels;
	TestTrue(TEXT("Repeated request gives the same bytes"), bDeterministic);
	TestEqual(TEXT("One bake for all requests"), Model.GetBakeCount(), 1);
	Results->SetBoolField(TEXT("deterministic"), bDeterministic);
	Results->SetNumberField(TEXT("bake_count"), Model.GetBakeCount());

	FString Json;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	FJsonSerializer::Serialize(Results, Writer);
	TestTrue(TEXT("results.json written"), FFileHelper::SaveStringToFile(Json, *(OutputDir / TEXT("results.json"))));

	AddInfo(FString::Printf(TEXT("TextureSynthesis baseline written to %s"), *FPaths::ConvertRelativePathToFull(OutputDir)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
