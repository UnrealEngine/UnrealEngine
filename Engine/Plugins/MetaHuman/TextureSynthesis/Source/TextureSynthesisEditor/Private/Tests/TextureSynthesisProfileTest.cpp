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
#include "ResourceSource.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TextureModel.h"
#include "TextureSynthesisTestUtils.h"

namespace UE::TextureSynthesis::Tests
{
	/** The step times of repeated calls, by step name in the order of the first call. */
	struct FProfileSamples
	{
		TArray<FString> StepNames;
		TMap<FString, TArray<double>> StepSeconds;
		TArray<double> TotalSeconds;

		void Add(const FSynthesisTimings& Timings)
		{
			for (const FSynthesisStep& Step : Timings.Steps)
			{
				if (!StepSeconds.Contains(Step.Name))
				{
					StepNames.Add(Step.Name);
				}
				StepSeconds.FindOrAdd(Step.Name).Add(Step.CPUSeconds + Step.GPUSeconds);
			}
			TotalSeconds.Add(Timings.TotalSeconds);
		}
	};

	static double MedianMs(TArray<double> Values)
	{
		if (Values.IsEmpty())
		{
			return 0.0;
		}
		Values.Sort();
		const int32 Middle = Values.Num() / 2;
		const double Median = Values.Num() % 2 == 1 ? Values[Middle] : 0.5 * (Values[Middle - 1] + Values[Middle]);
		return Median * 1000.0;
	}

	static TSharedRef<FJsonObject> ReportSamples(FAutomationTestBase& Test, const FString& Label, const FProfileSamples& Samples)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("calls"), Samples.TotalSeconds.Num());
		Object->SetNumberField(TEXT("total_ms"), MedianMs(Samples.TotalSeconds));
		Test.AddInfo(FString::Printf(TEXT("TS profile | %s | whole call | %.2f ms"), *Label, MedianMs(Samples.TotalSeconds)));
		TArray<TSharedPtr<FJsonValue>> Steps;
		for (const FString& Name : Samples.StepNames)
		{
			const double Ms = MedianMs(Samples.StepSeconds[Name]);
			TSharedRef<FJsonObject> StepObject = MakeShared<FJsonObject>();
			StepObject->SetStringField(TEXT("name"), Name);
			StepObject->SetNumberField(TEXT("ms"), Ms);
			Steps.Add(MakeShared<FJsonValueObject>(StepObject));
			Test.AddInfo(FString::Printf(TEXT("TS profile | %s | %s | %.2f ms"), *Label, *Name, Ms));
		}
		Object->SetArrayField(TEXT("steps"), Steps);
		return Object;
	}

	/**
	 * Writes the bundled process config with per_step_diagnostics set to a file of the test's output folder.
	 * MaskBlurDivisor above 0 sets bake.mask_blur_resolution_divisor.
	 */
	static bool WriteProfileConfig(const FString& Path, bool bPerStepDiagnostics, FString& OutError, int32 MaskBlurDivisor = 0)
	{
		const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(OutError);
		TArray<uint8> Bytes;
		if (!Source.IsValid() || !Source->Read(TEXT("Config/texture_synthesis.json"), Bytes, OutError))
		{
			return false;
		}
		FString Text;
		FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			OutError = TEXT("The bundled process config is not JSON.");
			return false;
		}
		Root->GetObjectField(TEXT("timing"))->SetBoolField(TEXT("per_step_diagnostics"), bPerStepDiagnostics);
		if (MaskBlurDivisor > 0)
		{
			Root->GetObjectField(TEXT("bake"))->SetNumberField(TEXT("mask_blur_resolution_divisor"), MaskBlurDivisor);
		}
		FString Json;
		FJsonSerializer::Serialize(Root.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
		if (!FFileHelper::SaveStringToFile(Json, *Path))
		{
			OutError = FString::Printf(TEXT("Cannot write %s"), *Path);
			return false;
		}
		return true;
	}
}

/**
 * Where the time of a head change (bake) and of a color request goes on this machine: forced bakes and requests that
 * follow each other at once, with one render graph per step group (timing.per_step_diagnostics) and without. Writes
 * the medians to the log and to profile.json in -TSBaselineDir=<dir> (default Saved/TextureSynthesisBaseline).
 * -TSProfileCalls=<n> sets the calls (default 15). A measurement, so in the performance filter. Needs a real RHI and the
 * test head; skipped without them. The times are wall-clock times of blocking render commands, as FSynthesisTimings states.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisProfileFNv1ArchetypeTest,
	"TextureSynthesis.Profile.FNv1Archetype", EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::PerfFilter)

bool FTextureSynthesisProfileFNv1ArchetypeTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("The profile renders and needs a GPU; skipping."));
		return true;
	}
	FString OutputDir = FPaths::ProjectSavedDir() / TEXT("TextureSynthesisBaseline");
	FParse::Value(FCommandLine::Get(), TEXT("TSBaselineDir="), OutputDir);
	IFileManager::Get().MakeDirectory(*OutputDir, true);
	int32 NumCalls = 15;
	FParse::Value(FCommandLine::Get(), TEXT("TSProfileCalls="), NumCalls);
	NumCalls = FMath::Clamp(NumCalls, 1, 200);

	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	FString Error;

	TSharedRef<FJsonObject> Results = MakeShared<FJsonObject>();
	Results->SetStringField(TEXT("rhi"), GDynamicRHI ? FString(GDynamicRHI->GetName()) : FString(TEXT("none")));
	Results->SetStringField(TEXT("adapter"), GRHIGlobals.GpuInfo.AdapterName);
	Results->SetNumberField(TEXT("calls"), NumCalls);
	for (const bool bPerStepDiagnostics : {false, true})
	{
		const FString Mode = bPerStepDiagnostics ? TEXT("diagnostic") : TEXT("normal");
		const FString ConfigPath = FPaths::ConvertRelativePathToFull(OutputDir / FString::Printf(TEXT("profile_config_%s.json"), *Mode));
		if (!TestTrueWithError(*this, TEXT("Profile config written"), WriteProfileConfig(ConfigPath, bPerStepDiagnostics, Error), Error))
		{
			return false;
		}
		FTextureModel Model;
		FColor SkinColor(ForceInit);
		FColor LipColor(ForceInit);
		if (!TestTrueWithError(*this, TEXT("Model loads"), Model.Load(ConfigPath, Error), Error)
			|| !TestTrueWithError(*this, TEXT("SetHeadMesh"), Model.SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error), Error)
			|| !TestTrue(TEXT("Skin picker color"), Model.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, SkinColor, Error))
			|| !TestTrue(TEXT("Lip picker color"), Model.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, LipColor, Error)))
		{
			return false;
		}
		const FIntPoint Size = Model.GetTextureSize();
		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(Size.X * Size.Y);
		FSynthesizeParams Params;
		Params.SkinColor = SkinColor;
		Params.LipColor = LipColor;
		Params.HFIndex = 94;
		Params.Resolution = Size;
		// The first request bakes and warms the shaders and the pools; it is not counted.
		if (!TestTrueWithError(*this, TEXT("Warm-up request"), Model.GetTexture(Pixels, Params, Error), Error))
		{
			return false;
		}

		FProfileSamples Bakes;
		for (int32 Call = 0; Call < NumCalls; ++Call)
		{
			if (!TestTrueWithError(*this, TEXT("Forced bake"), Model.BakeHeadMaps(Error, true), Error))
			{
				return false;
			}
			Bakes.Add(Model.GetLastBakeTimings());
		}
		FProfileSamples Requests;
		static const int32 HFIndices[] = { 94, 15, 62, 19 };
		for (int32 Call = 0; Call < NumCalls; ++Call)
		{
			Params.HFIndex = HFIndices[Call % UE_ARRAY_COUNT(HFIndices)];
			if (!TestTrueWithError(*this, TEXT("Request"), Model.GetTexture(Pixels, Params, Error), Error))
			{
				return false;
			}
			Requests.Add(Model.GetLastRequestTimings());
		}
		Results->SetObjectField(Mode + TEXT("_bake"), ReportSamples(*this, Mode + TEXT(" bake"), Bakes));
		Results->SetObjectField(Mode + TEXT("_request"), ReportSamples(*this, Mode + TEXT(" request"), Requests));
	}

	FString Json;
	FJsonSerializer::Serialize(Results, TJsonWriterFactory<>::Create(&Json));
	TestTrue(TEXT("profile.json written"), FFileHelper::SaveStringToFile(Json, *(OutputDir / TEXT("profile.json"))));
	return true;
}

/**
 * The blurs of the layer masks at a reduced size (bake.mask_blur_resolution_divisor, default 1): for divisors 2 and 4,
 * the image difference against divisor 1 for the four baseline characters (largest and mean absolute difference per
 * channel in 8-bit levels, and a difference image, |a - b| times 16, in -TSBaselineDir), and the bake times with
 * per-step diagnostics. Outputs go to -TSBaselineDir (default Saved/TextureSynthesisBaseline). A measurement, so in
 * the performance filter. Needs a real RHI and the test head; skipped without them. The divisor 1 result is the
 * delivered one; this test changes no default.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisProfileReducedMaskBlurTest,
	"TextureSynthesis.Profile.ReducedMaskBlur", EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::PerfFilter)

bool FTextureSynthesisProfileReducedMaskBlurTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("The profile renders and needs a GPU; skipping."));
		return true;
	}
	FString OutputDir = FPaths::ProjectSavedDir() / TEXT("TextureSynthesisBaseline");
	FParse::Value(FCommandLine::Get(), TEXT("TSBaselineDir="), OutputDir);
	IFileManager::Get().MakeDirectory(*OutputDir, true);
	int32 NumCalls = 15;
	FParse::Value(FCommandLine::Get(), TEXT("TSProfileCalls="), NumCalls);
	NumCalls = FMath::Clamp(NumCalls, 1, 200);

	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	FString Error;

	static const int32 HFIndices[] = { 94, 15, 62, 19 };
	TArray<TArray<FColor>> Reference;
	TSharedRef<FJsonObject> Results = MakeShared<FJsonObject>();
	for (const int32 Divisor : {1, 2, 4})
	{
		const FString ConfigPath = FPaths::ConvertRelativePathToFull(OutputDir / FString::Printf(TEXT("profile_config_mask_blur_%d.json"), Divisor));
		if (!TestTrueWithError(*this, TEXT("Profile config written"), WriteProfileConfig(ConfigPath, true, Error, Divisor), Error))
		{
			return false;
		}
		FTextureModel Model;
		FColor SkinColor(ForceInit);
		FColor LipColor(ForceInit);
		if (!TestTrueWithError(*this, TEXT("Model loads"), Model.Load(ConfigPath, Error), Error)
			|| !TestTrueWithError(*this, TEXT("SetHeadMesh"), Model.SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error), Error)
			|| !TestTrue(TEXT("Skin picker color"), Model.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, SkinColor, Error))
			|| !TestTrue(TEXT("Lip picker color"), Model.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, LipColor, Error)))
		{
			return false;
		}
		const FIntPoint Size = Model.GetTextureSize();
		TSharedRef<FJsonObject> DivisorObject = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Cases;
		for (int32 CaseIndex = 0; CaseIndex < UE_ARRAY_COUNT(HFIndices); ++CaseIndex)
		{
			FSynthesizeParams Params;
			Params.SkinColor = SkinColor;
			Params.LipColor = LipColor;
			Params.HFIndex = HFIndices[CaseIndex];
			Params.Resolution = Size;
			TArray<FColor> Pixels;
			Pixels.SetNumUninitialized(Size.X * Size.Y);
			if (!TestTrueWithError(*this, TEXT("GetTexture"), Model.GetTexture(Pixels, Params, Error), Error))
			{
				return false;
			}
			if (Divisor == 1)
			{
				Reference.Add(MoveTemp(Pixels));
				continue;
			}
			const TArray<FColor>& Base = Reference[CaseIndex];
			TArray<FColor> Diff;
			Diff.SetNumUninitialized(Pixels.Num());
			int32 Max[3] = {};
			double Sum[3] = {};
			int64 Changed = 0;
			for (int32 Index = 0; Index < Pixels.Num(); ++Index)
			{
				const int32 D[3] = { FMath::Abs(Pixels[Index].R - Base[Index].R), FMath::Abs(Pixels[Index].G - Base[Index].G), FMath::Abs(Pixels[Index].B - Base[Index].B) };
				for (int32 Channel = 0; Channel < 3; ++Channel)
				{
					Max[Channel] = FMath::Max(Max[Channel], D[Channel]);
					Sum[Channel] += D[Channel];
				}
				Changed += FMath::Max3(D[0], D[1], D[2]) > 1 ? 1 : 0;
				Diff[Index] = FColor(FMath::Min(D[0] * 16, 255), FMath::Min(D[1] * 16, 255), FMath::Min(D[2] * 16, 255), 255);
			}
			const FString Character = Model.GetCharacterName(Params.HFIndex);
			const FString DiffFile = FString::Printf(TEXT("mask_blur_d%d_diff_x16_%s.png"), Divisor, *Character);
			const FString ImageFile = FString::Printf(TEXT("mask_blur_d%d_%s.png"), Divisor, *Character);
			TestTrue(TEXT("Difference PNG written"), FImageUtils::SaveImageByExtension(*(OutputDir / DiffFile), FImageView(Diff.GetData(), Size.X, Size.Y, EGammaSpace::sRGB)));
			TestTrue(TEXT("Result PNG written"), FImageUtils::SaveImageByExtension(*(OutputDir / ImageFile), FImageView(Pixels.GetData(), Size.X, Size.Y, EGammaSpace::sRGB)));
			const double Count = static_cast<double>(Pixels.Num());
			AddInfo(FString::Printf(TEXT("TS mask blur | divisor %d | %s | max abs R %d G %d B %d | mean abs R %.4f G %.4f B %.4f | texels beyond 1 level %.3f %%"), Divisor, *Character,
				Max[0], Max[1], Max[2], Sum[0] / Count, Sum[1] / Count, Sum[2] / Count, 100.0 * Changed / Count));
			TSharedRef<FJsonObject> CaseObject = MakeShared<FJsonObject>();
			CaseObject->SetStringField(TEXT("character"), Character);
			CaseObject->SetStringField(TEXT("diff_file"), DiffFile);
			CaseObject->SetStringField(TEXT("file"), ImageFile);
			CaseObject->SetStringField(TEXT("max_abs_rgb"), FString::Printf(TEXT("%d %d %d"), Max[0], Max[1], Max[2]));
			CaseObject->SetStringField(TEXT("mean_abs_rgb"), FString::Printf(TEXT("%.5f %.5f %.5f"), Sum[0] / Count, Sum[1] / Count, Sum[2] / Count));
			CaseObject->SetNumberField(TEXT("texels_beyond_1_level_percent"), 100.0 * Changed / Count);
			Cases.Add(MakeShared<FJsonValueObject>(CaseObject));
		}
		DivisorObject->SetArrayField(TEXT("cases"), Cases);

		FProfileSamples Bakes;
		for (int32 Call = 0; Call < NumCalls; ++Call)
		{
			if (!TestTrueWithError(*this, TEXT("Forced bake"), Model.BakeHeadMaps(Error, true), Error))
			{
				return false;
			}
			Bakes.Add(Model.GetLastBakeTimings());
		}
		DivisorObject->SetObjectField(TEXT("diagnostic_bake"), ReportSamples(*this, FString::Printf(TEXT("mask blur divisor %d, diagnostic bake"), Divisor), Bakes));
		Results->SetObjectField(FString::Printf(TEXT("divisor_%d"), Divisor), DivisorObject);
	}

	FString Json;
	FJsonSerializer::Serialize(Results, TJsonWriterFactory<>::Create(&Json));
	TestTrue(TEXT("mask_blur.json written"), FFileHelper::SaveStringToFile(Json, *(OutputDir / TEXT("mask_blur.json"))));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
