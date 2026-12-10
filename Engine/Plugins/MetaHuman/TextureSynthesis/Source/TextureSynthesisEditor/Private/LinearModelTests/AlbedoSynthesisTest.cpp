// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModelTests/LinearModelTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "LinearModel.h"
#include "LinearModel/AlbedoSynthesis.h"
#include "LinearModel/ModelData.h"
#include "LinearModel/SkinToneModel.h"
#include "Math/RandomStream.h"
#include "ResourceSource.h"
#include "Tests/TextureSynthesisTestModel.h"

namespace UE::TextureSynthesis::LinearModel::Tests
{
namespace AlbedoSynthesisTestPrivate
{
constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
constexpr EAutomationTestFlags PerfTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter;
constexpr int32 BGRASeed = 0x5EED;
constexpr int32 SizesSeed = 0x512E;
constexpr int32 ParallelThreads = 8;
/** Thread counts that split 512 rows unevenly, and more threads than rows. */
constexpr int32 UnevenThreadCounts[] = {3, 7, 1000};
/** EndToEnd runs UnevenThreadCounts on every UnevenCharacterStep-th character. */
constexpr int32 UnevenCharacterStep = 16;
constexpr int32 TimingSamples = 20;
constexpr int32 TimingWarmUps = 2;
/** A loose bound of the median synthesis time at NumThreads 0 (about 1 ms measured on Linux): it catches a lost optimization. */
constexpr double SynthesisBudgetMs = 50.0;

/** The LF texture of a request: the LF image plus GainLF times the LF complement. */
void MakeReferenceLFTexture(const FModelData& Data, const FAlbedoRequest& Request, TArray<float>& OutRGB)
{
	const int32 NumValues = 3 * Data.Arrays.ResolutionLF * Data.Arrays.ResolutionLF;
	TArray<float> Complement;
	OutRGB.SetNumUninitialized(NumValues);
	Complement.SetNumUninitialized(NumValues);
	ReferenceNeutralLF(Data.Arrays, Request.V, Request.Calibration.YellownessLF, OutRGB);
	ReferenceDecodeLFComplement(Data.Arrays, Request.HFIndex, Data.Params.Characters[Request.HFIndex].LFRanges.Maps[0], Complement);
	for (int32 Index = 0; Index < NumValues; ++Index)
	{
		OutRGB[Index] = OutRGB[Index] + Request.Calibration.GainLF * Complement[Index];
	}
}

/** A model in memory with random arrays: one character, LF and HF sizes as given. */
struct FSizedModel
{
	FModelParams Params;
	FModelArrays Arrays;
	TArray<uint8> HF;
	TArray<uint16> LF;
	TArray<float> LFModel;
	TArray<float> YellowMask;
	TArray<float> V1Ranges;
};

void MakeSizedModel(int32 ResolutionLF, int32 Resolution, bool bZeroSkinTone, FRandomStream& Random, FSizedModel& Out)
{
	const int32 ValuesLF = 3 * ResolutionLF * ResolutionLF;
	const int32 ValuesHF = 3 * Resolution * Resolution;
	for (int32 Index = 0; Index < ValuesHF; ++Index)
	{
		Out.HF.Add(static_cast<uint8>(Random.RandRange(0, 255)));
	}
	for (int32 Index = 0; Index < ValuesLF; ++Index)
	{
		Out.LF.Add(static_cast<uint16>(Random.RandRange(0, 65535)));
	}
	// Mean, v0 and v1 images; values beyond 0 to 1 after the synthesis exercise both clamps.
	for (int32 Index = 0; Index < 3 * ValuesLF; ++Index)
	{
		Out.LFModel.Add(Index < ValuesLF ? Random.FRandRange(-0.2f, 1.2f) : Random.FRandRange(-0.5f, 0.5f));
	}
	for (int32 Index = 0; Index < ValuesLF; ++Index)
	{
		Out.YellowMask.Add(Random.GetFraction());
	}
	for (int32 Row = 0; Row < 5; ++Row)
	{
		Out.V1Ranges.Add(-0.3f + 0.02f * Row);
		Out.V1Ranges.Add(0.2f + 0.03f * Row);
	}

	FModelArrays& Arrays = Out.Arrays;
	Arrays.NumCharacters = 1;
	Arrays.Resolution = Resolution;
	Arrays.ResolutionLF = ResolutionLF;
	Arrays.NumV1Ranges = 5;
	Arrays.AlbedoHF = TArrayView64<const uint8>(Out.HF.GetData(), Out.HF.Num());
	Arrays.AlbedoLF = TArrayView64<const uint16>(Out.LF.GetData(), Out.LF.Num());
	Arrays.AlbedoLFModel = TArrayView64<const float>(Out.LFModel.GetData(), Out.LFModel.Num());
	Arrays.YellowMask = TArrayView64<const float>(Out.YellowMask.GetData(), Out.YellowMask.Num());
	Arrays.V1Ranges = TArrayView64<const float>(Out.V1Ranges.GetData(), Out.V1Ranges.Num());
	if (!bZeroSkinTone)
	{
		Arrays.PcaMu = FVector3f(0.12f, 0.08f, 0.05f);
		const float PcaT[6] = {0.4f, 0.1f, 0.3f, -0.15f, 0.2f, 0.2f};
		FMemory::Memcpy(Arrays.PcaT, PcaT, sizeof(PcaT));
	}

	FModelParams& Params = Out.Params;
	Params.ModelVersion = TEXT("1.3-T");
	Params.ResolutionLF = ResolutionLF;
	Params.NumCharacters = 1;
	Params.NumAlbedoMaps = 1;
	Params.V0RangeMin = -0.25f;
	Params.V0RangeMax = 0.5f;
	FCharacterParams& Character = Params.Characters.AddDefaulted_GetRef();
	Character.GainLF = {1.1f, 0.1f};
	Character.GainHF = {1.1f, 0.9f};
	Character.YellownessLF = {0.3f, -0.2f};
	Character.RednessHF = {0.41f, 0.0f};
	Character.SaturationHF = {1.2f, 0.4f};
	Character.VUiChr0 = 0.25f;
	for (int32 Map = 0; Map < NumColorRanges; ++Map)
	{
		Character.LFRanges.Maps[Map].Min = FVector3f(-0.05f, -0.04f, -0.03f);
		Character.LFRanges.Maps[Map].Max = FVector3f(0.05f, 0.06f, 0.07f);
	}
	FColorRanges HFRanges;
	for (int32 Map = 0; Map < NumColorRanges; ++Map)
	{
		HFRanges.Maps[Map].Min = FVector3f(-0.15f, -0.12f, -0.1f);
		HFRanges.Maps[Map].Max = FVector3f(0.15f, 0.17f, 0.2f);
	}
	Character.HFRanges.Add(Resolution, HFRanges);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSynthesisNeutralLFTest, "TextureSynthesis.Native.Synthesis.NeutralLF", AlbedoSynthesisTestPrivate::TestFlags)

bool FTextureSynthesisNativeSynthesisNeutralLFTest::RunTest(const FString& Parameters)
{
	FModelData Data;
	if (!LoadBundledModel(*this, Data))
	{
		return true;
	}
	const FModelParams& Params = Data.Params;
	const FModelArrays& Arrays = Data.Arrays;
	TArray<float> LF;
	LF.SetNumUninitialized(3 * Arrays.ResolutionLF * Arrays.ResolutionLF);

	// -0 must take the ungraded path as +0 does; 0.3 and -0.3 are graded.
	const TConstArrayView<float> Yellowness = GetNeutralLFYellownessValues();
	for (int32 Case = 0; Case < Yellowness.Num(); ++Case)
	{
		FResultDigest Digest;
		for (int32 HFIndex = 0; HFIndex < Params.Characters.Num(); ++HFIndex)
		{
			for (const FVector2f& VUi : MakeCharacterVUiCases(Params.Characters[HFIndex], HFIndex))
			{
				ReferenceNeutralLF(Arrays, VUiToV(Params, Arrays, VUi), Yellowness[Case], LF);
				Digest.AddFloats(LF);
			}
		}
		ReportDigest(*this, FString::Printf(TEXT("Synthesis.NeutralLF.%d"), Case),
			FString::Printf(TEXT("ReferenceNeutralLF floats, yellowness %g, %d characters x %d v_ui"), Yellowness[Case], Params.Characters.Num(), VUiCasesPerCharacter), Digest);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSynthesisDecodeTest, "TextureSynthesis.Native.Synthesis.Decode", AlbedoSynthesisTestPrivate::TestFlags)

bool FTextureSynthesisNativeSynthesisDecodeTest::RunTest(const FString& Parameters)
{
	FModelData Data;
	if (!LoadBundledModel(*this, Data))
	{
		return true;
	}
	const FModelParams& Params = Data.Params;
	const FModelArrays& Arrays = Data.Arrays;
	TArray<float> LF;
	TArray<float> HF;
	LF.SetNumUninitialized(3 * Arrays.ResolutionLF * Arrays.ResolutionLF);
	HF.SetNumUninitialized(3 * Arrays.Resolution * Arrays.Resolution);

	FResultDigest LFDigest;
	FResultDigest HFDigest;
	for (int32 HFIndex = 0; HFIndex < Params.Characters.Num(); ++HFIndex)
	{
		const FCharacterParams& Character = Params.Characters[HFIndex];
		ReferenceDecodeLFComplement(Arrays, HFIndex, Character.LFRanges.Maps[0], LF);
		LFDigest.AddFloats(LF);

		const FColorRanges* HFRanges = Character.HFRanges.Find(Arrays.Resolution);
		if (!TestNotNull(TEXT("HF color range at the model resolution"), HFRanges))
		{
			continue;
		}
		ReferenceDecodeHF(Arrays, HFIndex, HFRanges->Maps[0], HF);
		HFDigest.AddFloats(HF);
	}
	ReportDigest(*this, TEXT("Synthesis.DecodeLF"), FString::Printf(TEXT("ReferenceDecodeLFComplement floats, %d characters"), Params.Characters.Num()), LFDigest);
	ReportDigest(*this, TEXT("Synthesis.DecodeHF"), FString::Printf(TEXT("ReferenceDecodeHF floats, %d characters"), Params.Characters.Num()), HFDigest);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSynthesisResizeTest, "TextureSynthesis.Native.Synthesis.Resize", AlbedoSynthesisTestPrivate::TestFlags)

bool FTextureSynthesisNativeSynthesisResizeTest::RunTest(const FString& Parameters)
{
	using namespace AlbedoSynthesisTestPrivate;

	FModelData Data;
	if (!LoadBundledModel(*this, Data))
	{
		return true;
	}
	const FModelParams& Params = Data.Params;
	const FModelArrays& Arrays = Data.Arrays;
	TArray<float> Input;
	TArray<float> Resized;

	// The model's own LF textures and skin tone offsets, ResolutionLF -> Resolution.
	FResultDigest ModelDigest;
	Resized.SetNumUninitialized(3 * Arrays.Resolution * Arrays.Resolution);
	for (int32 HFIndex = 0; HFIndex < Params.Characters.Num(); HFIndex += ResizeCharacterStep)
	{
		for (const FVector2f& VUi : MakeCharacterVUiCases(Params.Characters[HFIndex], HFIndex))
		{
			const FAlbedoRequest Request = MakeAlbedoRequest(Params, Arrays, HFIndex, VUi);
			MakeReferenceLFTexture(Data, Request, Input);
			ReferenceResizeCubic(Input, Arrays.ResolutionLF, Arrays.Resolution, Request.SkinTone, Resized);
			ModelDigest.AddFloats(Resized);
		}
	}
	ReportDigest(*this, TEXT("Synthesis.Resize.Model"), TEXT("ReferenceResizeCubic of model LF textures with the skin tone offset"), ModelDigest);

	// Other sizes, where InSize / OutSize is not exact, downscales and the equal-size cases with and without offset.
	FResultDigest RandomDigest;
	for (const FResizeInput& Case : MakeResizeInputs())
	{
		Resized.SetNumUninitialized(3 * Case.Case.OutSize * Case.Case.OutSize);
		ReferenceResizeCubic(Case.RGB, Case.Case.InSize, Case.Case.OutSize, Case.Offset, Resized);
		RandomDigest.AddFloats(Resized);
	}
	ReportDigest(*this, TEXT("Synthesis.Resize.Random"), FString::Printf(TEXT("ReferenceResizeCubic of random images, %d size cases"), GetResizeCases().Num()), RandomDigest);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSynthesisEndToEndTest, "TextureSynthesis.Native.Synthesis.EndToEnd", AlbedoSynthesisTestPrivate::TestFlags)

bool FTextureSynthesisNativeSynthesisEndToEndTest::RunTest(const FString& Parameters)
{
	using namespace AlbedoSynthesisTestPrivate;

	FModelData Data;
	if (!LoadBundledModel(*this, Data))
	{
		return true;
	}
	const FModelParams& Params = Data.Params;
	const FModelArrays& Arrays = Data.Arrays;
	const int32 NumPixels = Arrays.Resolution * Arrays.Resolution;
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(NumPixels);
	TArray<FColor> Uneven;
	Uneven.SetNumUninitialized(NumPixels);

	int32 NumMatching[2] = {};
	int32 NumUnevenCompared = 0;
	int32 NumUnevenDiffering = 0;
	int32 NumReferenceMatching = 0;
	for (int32 HFIndex = 0; HFIndex < Params.Characters.Num(); ++HFIndex)
	{
		const TArray<FVector2f> VUis = MakeCharacterVUiCases(Params.Characters[HFIndex], HFIndex);
		for (int32 Index = 0; Index < VUis.Num(); ++Index)
		{
			const FAlbedoRequest Request = MakeAlbedoRequest(Params, Arrays, HFIndex, VUis[Index]);
			const FString Key = FString::Printf(TEXT("Synthesis.EndToEnd.%d.%d"), HFIndex, Index);
			for (int32 Threads = 0; Threads < 2; ++Threads)
			{
				FMemory::Memset(Pixels.GetData(), 0x5A, NumPixels * sizeof(FColor));
				SynthesizeNeutralAlbedo(Params, Arrays, Request, Threads ? ParallelThreads : 0, Pixels);
				NumMatching[Threads] += TestReferenceResult(*this, Key, HashPixels(Pixels)) ? 1 : 0;
			}
			if (HFIndex % UnevenCharacterStep == 0)
			{
				for (const int32 NumThreads : UnevenThreadCounts)
				{
					FMemory::Memset(Uneven.GetData(), 0x5A, NumPixels * sizeof(FColor));
					SynthesizeNeutralAlbedo(Params, Arrays, Request, NumThreads, Uneven);
					++NumUnevenCompared;
					NumUnevenDiffering += Uneven == Pixels ? 0 : 1;
				}
				ReferenceSynthesizeAlbedo(Params, Arrays, Request, Uneven);
				NumReferenceMatching += TestReferenceResult(*this, Key, HashPixels(Uneven)) ? 1 : 0;
			}
		}
	}
	const int32 NumCases = Params.Characters.Num() * VUiCasesPerCharacter;
	const int32 NumUnevenCases = FMath::DivideAndRoundUp(Params.Characters.Num(), UnevenCharacterStep) * VUiCasesPerCharacter;
	for (int32 Threads = 0; Threads < 2; ++Threads)
	{
		AddInfo(FString::Printf(TEXT("SynthesizeNeutralAlbedo, NumThreads %d: %d syntheses, %d equal to the reference results"), Threads ? ParallelThreads : 0, NumCases, NumMatching[Threads]));
		TestEqual(FString::Printf(TEXT("Syntheses with NumThreads %d equal to the reference results"), Threads ? ParallelThreads : 0), NumMatching[Threads], NumCases);
	}
	AddInfo(FString::Printf(TEXT("NumThreads 3, 7 and 1000: %d syntheses compared with NumThreads 8, %d differ"), NumUnevenCompared, NumUnevenDiffering));
	TestEqual(TEXT("Syntheses with NumThreads 3, 7 and 1000"), NumUnevenCompared, NumUnevenCases * static_cast<int32>(UE_ARRAY_COUNT(UnevenThreadCounts)));
	TestEqual(TEXT("Syntheses with NumThreads 3, 7 and 1000 that differ from NumThreads 8"), NumUnevenDiffering, 0);
	TestEqual(TEXT("ReferenceSynthesizeAlbedo results equal to the reference results"), NumReferenceMatching, NumUnevenCases);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSynthesisSizesTest, "TextureSynthesis.Native.Synthesis.Sizes", AlbedoSynthesisTestPrivate::TestFlags)

/**
 * SynthesizeNeutralAlbedo against ReferenceSynthesizeAlbedo at sizes the bundled model does not have: resize ratios 8,
 * 12 and 16 (more than one group of four phases; at LF 8 each of them has a regular range of four or more K, so the vector
 * path runs for every group), ratio 4 with only clamped taps (5 -> 20) and with a regular range that
 * is not a multiple of 4 (13 -> 52), ratios without a phase filter (3, a downscale, non-integer ratios), resolutions
 * that are not a multiple of 4 (scalar pixels), and the equal-size path with and without an offset. Every case runs at
 * several thread counts.
 */
bool FTextureSynthesisNativeSynthesisSizesTest::RunTest(const FString& Parameters)
{
	using namespace AlbedoSynthesisTestPrivate;

	struct FSizeCase
	{
		int32 ResolutionLF;
		int32 Resolution;
		bool bZeroSkinTone;
	};
	const FSizeCase Cases[] = {
		{8, 64, false},
		{8, 96, false},
		{8, 128, false},
		{5, 20, false},
		{13, 52, false},
		{2, 6, false},
		{3, 9, false},
		{8, 4, false},
		{7, 5, false},
		{6, 13, false},
		{4, 4, true},
		{6, 6, false},
		{5, 5, true},
	};
	const int32 ThreadCounts[] = {0, 3, 1000};
	const FVector2f VUis[] = {FVector2f(0.0f, 0.0f), FVector2f(0.25f, 0.6f), FVector2f(0.7f, 0.3f), FVector2f(1.0f, 1.0f)};
	FRandomStream Random(SizesSeed);
	int32 NumCompared = 0;
	int32 NumDiffering = 0;
	for (const FSizeCase& Case : Cases)
	{
		FSizedModel Model;
		MakeSizedModel(Case.ResolutionLF, Case.Resolution, Case.bZeroSkinTone, Random, Model);
		const int32 NumPixels = Case.Resolution * Case.Resolution;
		TArray<FColor> Expected;
		TArray<FColor> Actual;
		Expected.SetNumUninitialized(NumPixels);
		Actual.SetNumUninitialized(NumPixels);
		for (const FVector2f& VUi : VUis)
		{
			const FAlbedoRequest Request = MakeAlbedoRequest(Model.Params, Model.Arrays, 0, VUi);
			if (Case.bZeroSkinTone && !TestTrue(FString::Printf(TEXT("%d -> %d: the skin tone offset is zero"), Case.ResolutionLF, Case.Resolution), Request.SkinTone == FVector3f::ZeroVector))
			{
				continue;
			}
			ReferenceSynthesizeAlbedo(Model.Params, Model.Arrays, Request, Expected);
			for (const int32 NumThreads : ThreadCounts)
			{
				FMemory::Memset(Actual.GetData(), 0x5A, NumPixels * sizeof(FColor));
				SynthesizeNeutralAlbedo(Model.Params, Model.Arrays, Request, NumThreads, Actual);
				++NumCompared;
				if (Actual != Expected)
				{
					++NumDiffering;
					AddError(FString::Printf(TEXT("LF %d -> %d, v_ui (%g, %g), NumThreads %d: SynthesizeNeutralAlbedo differs from ReferenceSynthesizeAlbedo"),
						Case.ResolutionLF, Case.Resolution, VUi.X, VUi.Y, NumThreads));
				}
			}
		}
	}
	AddInfo(FString::Printf(TEXT("SynthesizeNeutralAlbedo against ReferenceSynthesizeAlbedo: %d size cases, %d syntheses, %d differ"), static_cast<int32>(UE_ARRAY_COUNT(Cases)), NumCompared, NumDiffering));
	TestEqual(TEXT("Syntheses compared"), NumCompared, static_cast<int32>(UE_ARRAY_COUNT(Cases) * UE_ARRAY_COUNT(VUis) * UE_ARRAY_COUNT(ThreadCounts)));
	TestEqual(TEXT("Syntheses that differ from ReferenceSynthesizeAlbedo"), NumDiffering, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSynthesisYellownessTest, "TextureSynthesis.Native.Synthesis.Yellowness", AlbedoSynthesisTestPrivate::TestFlags)

bool FTextureSynthesisNativeSynthesisYellownessTest::RunTest(const FString& Parameters)
{
	FString Json;
	FString Error;
	const bool bJson = MakeYellownessJson(Json, Error);
	if (!TestTrue(FString::Printf(TEXT("The yellowness ts_params.json is made: %s"), *Error), bJson))
	{
		return true;
	}
	FModelData Data;
	if (!LoadBundledModel(*this, Data, &Json))
	{
		return true;
	}
	const FModelParams& Params = Data.Params;
	const FModelArrays& Arrays = Data.Arrays;
	TArray<FColor> Pixels;
	Pixels.SetNumUninitialized(Arrays.Resolution * Arrays.Resolution);

	const TArray<FYellownessCase> Cases = MakeYellownessCases(Params);
	int32 NumGraded = 0;
	int32 NumMatching = 0;
	for (int32 Case = 0; Case < Cases.Num(); ++Case)
	{
		const FAlbedoRequest Request = MakeAlbedoRequest(Params, Arrays, Cases[Case].HFIndex, Cases[Case].VUi);
		NumGraded += Request.Calibration.YellownessLF != 0.0f ? 1 : 0;
		SynthesizeNeutralAlbedo(Params, Arrays, Request, Cases[Case].NumThreads, Pixels);
		NumMatching += TestReferenceResult(*this, FString::Printf(TEXT("Synthesis.Yellowness.%d"), Case), HashPixels(Pixels)) ? 1 : 0;
	}
	AddInfo(FString::Printf(TEXT("SynthesizeNeutralAlbedo with yellowness_LF overridden: %d cases, %d equal to the reference results"), Cases.Num(), NumMatching));
	TestEqual(TEXT("Cases with a non-zero calibrated yellowness"), NumGraded, Cases.Num());
	TestEqual(TEXT("Cases equal to the reference results"), NumMatching, Cases.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisNativeSynthesisBGRAToUnitRGBTest, "TextureSynthesis.Native.Synthesis.BGRAToUnitRGB", AlbedoSynthesisTestPrivate::TestFlags)

bool FTextureSynthesisNativeSynthesisBGRAToUnitRGBTest::RunTest(const FString& Parameters)
{
	using namespace AlbedoSynthesisTestPrivate;

	// Every byte value in every channel, then random images whose pixel counts leave every remainder of a 4-pixel block.
	TArray<FColor> Image;
	for (int32 Value = 0; Value < 256; ++Value)
	{
		Image.Add(FColor(static_cast<uint8>(Value), static_cast<uint8>(255 - Value), static_cast<uint8>((Value * 7) & 0xff), static_cast<uint8>(Value ^ 0x5A)));
	}
	FRandomStream Random(BGRASeed);
	int64 NumCompared = 0;
	int64 NumMismatches = 0;
	TArray<float> UnitRGB;
	TArray<float> Expected;
	for (const int32 NumPixels : {256, 0, 1, 2, 3, 5, 4099, BundledTextureSize * BundledTextureSize})
	{
		if (NumPixels != 256)
		{
			Image.SetNumUninitialized(NumPixels);
			for (FColor& Pixel : Image)
			{
				Pixel = FColor(static_cast<uint32>(Random.GetUnsignedInt()));
			}
		}
		Expected.SetNumUninitialized(3 * NumPixels);
		for (int32 Pixel = 0; Pixel < NumPixels; ++Pixel)
		{
			Expected[3 * Pixel + 0] = static_cast<float>(Image[Pixel].R) / 255.0f;
			Expected[3 * Pixel + 1] = static_cast<float>(Image[Pixel].G) / 255.0f;
			Expected[3 * Pixel + 2] = static_cast<float>(Image[Pixel].B) / 255.0f;
		}
		// A previous, larger output must be resized, not appended to.
		UnitRGB.Init(-1.0f, 7);
		FLinearModel::BGRAToUnitRGB(Image, UnitRGB);
		if (!TestEqual(FString::Printf(TEXT("BGRAToUnitRGB of %d pixels gives 3 floats per pixel"), NumPixels), UnitRGB.Num(), 3 * NumPixels))
		{
			continue;
		}
		for (int32 Index = 0; Index < UnitRGB.Num(); ++Index)
		{
			NumMismatches += FMemory::Memcmp(&UnitRGB[Index], &Expected[Index], sizeof(float)) != 0 ? 1 : 0;
		}
		NumCompared += UnitRGB.Num();
	}
	AddInfo(FString::Printf(TEXT("BGRAToUnitRGB floats against float(byte) / 255.0f: %lld compared, %lld mismatches"), NumCompared, NumMismatches));
	TestEqual(TEXT("BGRAToUnitRGB mismatches"), NumMismatches, static_cast<int64>(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisPerfNativeSynthesisTest, "TextureSynthesis.Perf.NativeSynthesis", AlbedoSynthesisTestPrivate::PerfTestFlags)

/**
 * FLinearModel::SynthesizeAlbedo for the perf characters at two v_ui and NumThreads 0, 1, 4, 8 and 16: the median of
 * TimingSamples calls after TimingWarmUps warm-ups, logged as TSPERF_SYNTH lines. Fails when the bytes differ from the
 * reference results or when the median at NumThreads 0 exceeds SynthesisBudgetMs. Also times BGRAToUnitRGB. Runs only
 * when IsPerfRequested.
 */
bool FTextureSynthesisPerfNativeSynthesisTest::RunTest(const FString& Parameters)
{
	using namespace AlbedoSynthesisTestPrivate;

	if (!IsPerfRequested())
	{
		AddInfo(PerfSkippedMessage);
		return true;
	}
	const TSharedPtr<const IResourceSource> Source = UE::TextureSynthesis::Tests::GetDefaultModelSourceOrSkip(*this);
	if (!Source.IsValid())
	{
		return true;
	}
	const int32 ThreadCounts[] = {0, 1, 4, 8, 16};

	AddInfo(TEXT("TSPERF_SYNTH,threads,character,vui0,vui1,native_ms"));
	for (const int32 NumThreads : ThreadCounts)
	{
		FString Error;
		FLinearModel Model;
		const bool bInit = Model.Init(*Source, UE::TextureSynthesis::Tests::BundledLinearModelFolder, Error, NumThreads);
		if (!TestTrue(FString::Printf(TEXT("Init with NumThreads %d: %s"), NumThreads, *Error), bInit))
		{
			return true;
		}
		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(Model.GetTextureSize() * Model.GetTextureSize());
		TArray<double> AllMs;
		for (const int32 HFIndex : GetPerfCharacters())
		{
			const TConstArrayView<FVector2f> VUis = GetPerfVUis();
			for (int32 VUiIndex = 0; VUiIndex < VUis.Num(); ++VUiIndex)
			{
				const FVector2f& VUi = VUis[VUiIndex];
				TArray<double> Samples;
				for (int32 Sample = -TimingWarmUps; Sample < TimingSamples; ++Sample)
				{
					const double Start = FPlatformTime::Seconds();
					const bool bResult = Model.SynthesizeAlbedo(HFIndex, VUi, Pixels, Error);
					const double End = FPlatformTime::Seconds();
					if (!TestTrue(FString::Printf(TEXT("SynthesizeAlbedo(%d, (%g, %g)): %s"), HFIndex, VUi.X, VUi.Y, *Error), bResult))
					{
						return true;
					}
					if (Sample >= 0)
					{
						Samples.Add((End - Start) * 1000.0);
					}
				}
				TestReferenceResult(*this, FString::Printf(TEXT("Perf.%d.%d"), HFIndex, VUiIndex), HashPixels(Pixels));
				AddInfo(FString::Printf(TEXT("TSPERF_SYNTH,%d,%d,%.2f,%.2f,%.3f"), NumThreads, HFIndex, VUi.X, VUi.Y, Median(Samples)));
				AllMs.Append(Samples);
			}
		}
		const double MedianMs = Median(AllMs);
		AddInfo(FString::Printf(TEXT("TSPERF_SYNTH,%d,all,,,%.3f"), NumThreads, MedianMs));
		if (NumThreads == 0)
		{
			TestTrue(FString::Printf(TEXT("The median synthesis time at NumThreads 0, %.3f ms, is within the budget of %.0f ms"), MedianMs, SynthesisBudgetMs), MedianMs <= SynthesisBudgetMs);
		}
	}

	TArray<FColor> Image;
	Image.SetNumUninitialized(BundledTextureSize * BundledTextureSize);
	FRandomStream Random(BGRASeed);
	for (FColor& Pixel : Image)
	{
		Pixel = FColor(static_cast<uint32>(Random.GetUnsignedInt()));
	}
	TArray<float> UnitRGB;
	TArray<double> ConvertMs;
	for (int32 Sample = -TimingWarmUps; Sample < TimingSamples; ++Sample)
	{
		const double Start = FPlatformTime::Seconds();
		FLinearModel::BGRAToUnitRGB(Image, UnitRGB);
		const double End = FPlatformTime::Seconds();
		if (Sample >= 0)
		{
			ConvertMs.Add((End - Start) * 1000.0);
		}
	}
	AddInfo(FString::Printf(TEXT("TSPERF_BGRA_TO_UNIT_RGB,512x512,%.3f"), Median(ConvertMs)));
	return true;
}
}

#endif
