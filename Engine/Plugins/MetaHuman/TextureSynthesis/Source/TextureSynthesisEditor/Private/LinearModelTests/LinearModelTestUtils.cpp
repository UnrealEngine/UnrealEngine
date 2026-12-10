// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModelTests/LinearModelTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/StringConv.h"
#include "HAL/IConsoleManager.h"
#include "LinearModel/AlbedoSynthesis.h"
#include "LinearModel/ModelData.h"
#include "LinearModel/SkinToneModel.h"
#include "Math/RandomStream.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Sha256.h"
#include "Tests/TextureSynthesisTestModel.h"

#include <float.h>
#include <math.h>

namespace UE::TextureSynthesis::LinearModel::Tests
{
namespace TestUtilsPrivate
{
static_assert(PLATFORM_LITTLE_ENDIAN, "The recorded digests hash little-endian values");

TAutoConsoleVariable<bool> CVarLinearModelPerf(
	TEXT("TextureSynthesis.LinearModelPerf"),
	false,
	TEXT("Runs the timings of TextureSynthesis.Perf.* and TextureSynthesis.LinearModel.Perf when a broader filter selects them."));

constexpr int64 DigestChunkSize = 1 << 20;
constexpr int32 SynthesisVUiSeed = 0x5EED;
constexpr int32 NumRandomVUi = 5;
constexpr int32 ParitySeed = 20261124;
constexpr int32 NumYellownessCases = 40;
constexpr int32 YellownessThreads = 8;
constexpr int32 BoundaryUlps = 3;
constexpr int32 CalibrationSteps = 2000;

class FParamsOverrideSource final : public IResourceSource
{
public:
	FParamsOverrideSource(TSharedRef<const IResourceSource> InInner, const FString* ParamsJson)
		: Inner(MoveTemp(InInner))
	{
		if (ParamsJson)
		{
			const FTCHARToUTF8 Utf8(**ParamsJson);
			ParamsBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
			bOverride = true;
		}
	}

	virtual bool Exists(const FString& RelativePath) const override
	{
		return (bOverride && IsParams(RelativePath)) || Inner->Exists(RelativePath);
	}

	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
	{
		if (bOverride && IsParams(RelativePath))
		{
			OutBytes = ParamsBytes;
			return true;
		}
		return Inner->Read(RelativePath, OutBytes, OutError);
	}

	virtual FString GetDescription() const override
	{
		return Inner->GetDescription();
	}

	virtual FString DescribeFile(const FString& RelativePath) const override
	{
		return Inner->DescribeFile(RelativePath);
	}

private:
	static bool IsParams(const FString& RelativePath)
	{
		return FPaths::GetCleanFilename(RelativePath) == ParamsFileName;
	}

	TSharedRef<const IResourceSource> Inner;
	TArray<uint8> ParamsBytes;
	bool bOverride = false;
};

class FLooseFileAllocationSource final : public IResourceSource
{
public:
	explicit FLooseFileAllocationSource(TSharedRef<const IResourceSource> InInner)
		: Inner(MoveTemp(InInner))
	{
	}

	virtual bool Exists(const FString& RelativePath) const override
	{
		return Inner->Exists(RelativePath);
	}

	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
	{
		TArray<uint8> Bytes;
		if (!Inner->Read(RelativePath, Bytes, OutError))
		{
			OutBytes.Reset();
			return false;
		}
		OutBytes.Empty(Bytes.Num() + 2);
		OutBytes.Append(Bytes);
		return true;
	}

	virtual FString GetDescription() const override
	{
		return Inner->GetDescription();
	}

	virtual FString DescribeFile(const FString& RelativePath) const override
	{
		return Inner->DescribeFile(RelativePath);
	}

	virtual bool IsCurrent() const override
	{
		return Inner->IsCurrent();
	}

private:
	TSharedRef<const IResourceSource> Inner;
};

void AddUlpNeighbours(float Center, TArray<float>& OutValues)
{
	float Below = Center;
	float Above = Center;
	OutValues.Add(Center);
	for (int32 Step = 0; Step < BoundaryUlps; ++Step)
	{
		Below = nextafterf(Below, -FLT_MAX);
		Above = nextafterf(Above, FLT_MAX);
		OutValues.Add(Below);
		OutValues.Add(Above);
	}
}

float GridValue(int32 Index, int32 Steps)
{
	return static_cast<float>(Index) / static_cast<float>(Steps);
}

FString GetReferenceResultsPath()
{
	const FString TestsDirectory = UE::TextureSynthesis::Tests::GetPluginTestsDirectory();
	return TestsDirectory.IsEmpty() ? FString() : FPaths::Combine(TestsDirectory, TEXT("LinearModel/ReferenceResults.txt"));
}

struct FReferenceResultsFile
{
	TMap<FString, FString> Values;
	FString Error;
};

FReferenceResultsFile LoadReferenceResultsFile()
{
	FReferenceResultsFile File;
	const FString Path = GetReferenceResultsPath();
	TArray<FString> Lines;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToStringArray(Lines, *Path))
	{
		File.Error = FString::Printf(TEXT("Cannot read the reference results %s"), Path.IsEmpty() ? TEXT("(the plugin is not found)") : *Path);
		return File;
	}
	for (const FString& Line : Lines)
	{
		const FString Trimmed = Line.TrimStartAndEnd();
		if (Trimmed.IsEmpty() || Trimmed.StartsWith(TEXT("#")))
		{
			continue;
		}
		FString Key;
		FString Value;
		if (!Trimmed.Split(TEXT(" "), &Key, &Value) || Value.IsEmpty() || File.Values.Contains(Key))
		{
			File.Error = FString::Printf(TEXT("%s: malformed or repeated line '%s'"), *Path, *Trimmed);
			File.Values.Reset();
			return File;
		}
		File.Values.Add(Key, Value);
	}
	return File;
}
}

bool FMemoryResourceSource::Exists(const FString& RelativePath) const
{
	return Files.Contains(RelativePath);
}

bool FMemoryResourceSource::Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const
{
	if (const TArray<uint8>* Found = Files.Find(RelativePath))
	{
		OutBytes = *Found;
		return true;
	}
	OutBytes.Reset();
	OutError = FString::Printf(TEXT("No file %s"), *RelativePath);
	return false;
}

FString FMemoryResourceSource::GetDescription() const
{
	return TEXT("memory");
}

FString FMemoryResourceSource::DescribeFile(const FString& RelativePath) const
{
	return TEXT("memory:") + RelativePath;
}

TSharedRef<const IResourceSource> MakeParamsOverrideSource(TSharedRef<const IResourceSource> Inner, const FString* ParamsJson)
{
	return MakeShared<TestUtilsPrivate::FParamsOverrideSource>(MoveTemp(Inner), ParamsJson);
}

TArray<uint8> MakeNpyWithHeader(const FString& HeaderText, TConstArrayView<uint8> Data)
{
	TArray<uint8> Bytes;
	const uint8 Magic[] = {0x93, 'N', 'U', 'M', 'P', 'Y', 1, 0};
	Bytes.Append(Magic, UE_ARRAY_COUNT(Magic));
	Bytes.Add(static_cast<uint8>(HeaderText.Len() & 0xff));
	Bytes.Add(static_cast<uint8>(HeaderText.Len() >> 8));
	for (const TCHAR Character : HeaderText)
	{
		Bytes.Add(static_cast<uint8>(Character));
	}
	Bytes.Append(Data.GetData(), Data.Num());
	return Bytes;
}

TArray<uint8> MakeNpyFromData(const FString& Descr, const FString& Shape, TConstArrayView<uint8> Data, bool bFortranOrder)
{
	FString Header = FString::Printf(TEXT("{'descr': '%s', 'fortran_order': %s, 'shape': %s, }"), *Descr, bFortranOrder ? TEXT("True") : TEXT("False"), *Shape);
	while ((10 + Header.Len() + 1) % 64 != 0)
	{
		Header += TEXT(" ");
	}
	Header += TEXT("\n");
	return MakeNpyWithHeader(Header, Data);
}

TArray<uint8> MakeNpy(const FString& Descr, const FString& Shape, int32 NumDataBytes, bool bFortranOrder)
{
	TArray<uint8> Data;
	Data.AddZeroed(NumDataBytes);
	return MakeNpyFromData(Descr, Shape, Data, bFortranOrder);
}

TArray<uint8> FloatBytes(TConstArrayView<float> Values)
{
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(Values.Num() * sizeof(float));
	FMemory::Memcpy(Bytes.GetData(), Values.GetData(), Bytes.Num());
	return Bytes;
}

bool IsPerfRequested()
{
	const TCHAR* const CommandLine = FCommandLine::Get();
	return FCString::Strifind(CommandLine, TEXT("TextureSynthesis.Perf")) != nullptr
		|| FCString::Strifind(CommandLine, TEXT("TextureSynthesis.LinearModel.Perf")) != nullptr
		|| FParse::Param(CommandLine, TEXT("TSPerf"))
		|| TestUtilsPrivate::CVarLinearModelPerf.GetValueOnAnyThread();
}

FString ReplaceFirst(const FString& Text, const TCHAR* From, const TCHAR* To)
{
	const int32 Index = Text.Find(From, ESearchCase::CaseSensitive);
	if (Index == INDEX_NONE)
	{
		return FString();
	}
	return Text.Left(Index) + To + Text.Mid(Index + FCString::Strlen(From));
}

void SetText(FMemoryResourceSource& Source, const FString& Path, const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text);
	TArray<uint8>& Bytes = Source.Files.Add(Path);
	Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
}

FString MakeTinyParams()
{
	const TCHAR* const Ranges = TEXT("[[-0.1, -0.2, -0.3, 0.1, 0.2, 0.3], [-0.4, -0.5, -0.6, 0.4, 0.5, 0.6], [0, 0, 0, 1, 1, 1], [0, 0, 0, 1, 1, 1]]");
	const FString Character = FString::Printf(TEXT("{\"gain_LF\": [1.1, 0.1], \"gain_HF\": [1.1, 0.9], \"yellowness_LF\": [0.0, 0.0], ")
		TEXT("\"redness_HF\": [0.41, 0.0], \"saturation_HF\": [1.2, 0.4], \"v_ui_chr_0\": 0.25, ")
		TEXT("\"colour_ranges\": {\"LF\": %s, \"HF\": {\"4\": %s}}}"), Ranges, Ranges);
	return FString::Printf(TEXT("{\"model\": {\"ts_version\": \"1.3-F\", \"resolution_LF\": 2, \"n_characters\": 2, ")
		TEXT("\"n_textures_of_type_per_chr\": {\"albedo\": 1, \"normal\": 0, \"cavity\": 0}, \"v_ui_axis_transform\": 0, ")
		TEXT("\"v0_range\": [\"-0.1\", \"0.2\"]}, \"characters\": {\"chr_0001\": %s, \"chr_0002\": %s}}"), *Character, *Character);
}

void MakeTinyModel(FMemoryResourceSource& Source, bool bWithParams)
{
	Source.Files.Add(TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("|u1"), TEXT("(2, 48)"), 2 * 48));
	Source.Files.Add(TEXT("albedo_LF_0.npy"), MakeNpy(TEXT("<u2"), TEXT("(2, 12)"), 2 * 12 * 2));
	Source.Files.Add(TEXT("albedo_LF_model.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 12)"), 3 * 12 * 4));
	Source.Files.Add(TEXT("skin_tones_pca_mu.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 1)"), 3 * 4));
	Source.Files.Add(TEXT("skin_tones_pca_S.npy"), MakeNpy(TEXT("<f4"), TEXT("(2,)"), 2 * 4));
	Source.Files.Add(TEXT("skin_tones_pca_T.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 2)"), 3 * 2 * 4));
	Source.Files.Add(TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4));
	Source.Files.Add(TEXT("yellow_mask.npy"), MakeNpy(TEXT("<f4"), TEXT("(12,)"), 12 * 4));
	if (bWithParams)
	{
		SetText(Source, ParamsFileName, MakeTinyParams());
	}
}

void ReportDigest(FAutomationTestBase& Test, const FString& Key, const FString& What, const FResultDigest& Digest)
{
	Test.AddInfo(FString::Printf(TEXT("%s: %lld bytes compared with the reference results (%s)"), *What, Digest.GetNumBytes(), *Key));
	Test.TestTrue(FString::Printf(TEXT("%s compared values"), *What), Digest.GetNumBytes() > 0);
	TestReferenceResult(Test, Key, Digest.Finish());
}

double Median(TArray<double> Values)
{
	if (Values.IsEmpty())
	{
		return 0.0;
	}
	Values.Sort();
	const int32 Middle = Values.Num() / 2;
	return (Values.Num() % 2 != 0) ? Values[Middle] : 0.5 * (Values[Middle - 1] + Values[Middle]);
}

void MakeSyntheticModel(FMemoryResourceSource& Source, const FSyntheticOptions& Options)
{
	constexpr int32 NumCharacters = 2;
	constexpr int32 HFValues = 3 * 4 * 4;
	constexpr int32 LFValues = 3 * 2 * 2;

	TArray<uint8> HF;
	TArray<uint8> LF;
	for (int32 Character = 0; Character < NumCharacters; ++Character)
	{
		for (int32 Index = 0; Index < HFValues; ++Index)
		{
			HF.Add(static_cast<uint8>((37 * Index + 101 * Character + 11) & 0xff));
		}
		for (int32 Index = 0; Index < LFValues; ++Index)
		{
			const uint16 Value = static_cast<uint16>((4099 * Index + 30011 * Character + 517) & 0xffff);
			LF.Add(static_cast<uint8>(Value & 0xff));
			LF.Add(static_cast<uint8>(Value >> 8));
		}
	}
	TArray<float> LFModel;
	for (int32 Index = 0; Index < LFValues; ++Index)
	{
		LFModel.Add(0.15f + 0.01f * Index);
	}
	for (int32 Index = 0; Index < LFValues; ++Index)
	{
		LFModel.Add(0.3f - 0.02f * Index);
	}
	for (int32 Index = 0; Index < LFValues; ++Index)
	{
		LFModel.Add(0.05f * (Index % 3) - 0.05f);
	}
	TArray<float> V1Ranges;
	for (int32 Row = 0; Row < 5; ++Row)
	{
		V1Ranges.Add(-0.2f + 0.01f * Row);
		V1Ranges.Add(0.15f + 0.02f * Row);
	}
	TArray<float> YellowMask;
	for (int32 Index = 0; Index < LFValues; ++Index)
	{
		YellowMask.Add(Index / 11.0f);
	}

	Source.Files.Add(TEXT("albedo_HF_0.npy"), MakeNpyFromData(TEXT("|u1"), TEXT("(2, 48)"), HF));
	Source.Files.Add(TEXT("albedo_LF_0.npy"), MakeNpyFromData(TEXT("<u2"), TEXT("(2, 12)"), LF));
	Source.Files.Add(TEXT("albedo_LF_model.npy"), MakeNpyFromData(TEXT("<f4"), TEXT("(3, 12)"), FloatBytes(LFModel)));
	Source.Files.Add(TEXT("skin_tones_pca_mu.npy"), MakeNpyFromData(TEXT("<f4"), TEXT("(3, 1)"), FloatBytes({0.12f, 0.08f, 0.05f})));
	Source.Files.Add(TEXT("skin_tones_pca_S.npy"), MakeNpyFromData(TEXT("<f4"), TEXT("(2,)"), FloatBytes({0.05f, 0.02f})));
	Source.Files.Add(TEXT("skin_tones_pca_T.npy"), MakeNpyFromData(TEXT("<f4"), TEXT("(3, 2)"), FloatBytes({0.4f, 0.1f, 0.3f, -0.15f, 0.2f, 0.2f})));
	Source.Files.Add(TEXT("v1_ranges.npy"), MakeNpyFromData(TEXT("<f4"), TEXT("(5, 2)"), FloatBytes(V1Ranges)));
	Source.Files.Add(TEXT("yellow_mask.npy"), MakeNpyFromData(TEXT("<f4"), TEXT("(12,)"), FloatBytes(YellowMask)));

	const FString Ranges4 = TEXT("[[-0.05, -0.04, -0.03, 0.05, 0.06, 0.07], [-0.05, -0.04, -0.03, 0.05, 0.06, 0.07], [-0.05, -0.04, -0.03, 0.05, 0.06, 0.07], [-0.05, -0.04, -0.03, 0.05, 0.06, 0.07]]");
	const FString RangesHF = TEXT("[[-0.15, -0.12, -0.1, 0.15, 0.17, 0.2], [-0.15, -0.12, -0.1, 0.15, 0.17, 0.2], [-0.15, -0.12, -0.1, 0.15, 0.17, 0.2], [-0.15, -0.12, -0.1, 0.15, 0.17, 0.2]]");
	const TCHAR* const Calibrations[] = {
		TEXT("\"gain_LF\": [1.1, 0.1], \"gain_HF\": [1.1, 0.9], \"yellowness_LF\": [0.3, -0.2], \"redness_HF\": [0.41, 0.0], \"saturation_HF\": [1.2, 0.4], \"v_ui_chr_0\": 0.25"),
		TEXT("\"gain_LF\": [0.9, 0.3], \"gain_HF\": [1.0, 0.8], \"yellowness_LF\": [0.0, 0.1], \"redness_HF\": [0.2, 0.1], \"saturation_HF\": [0.8, 1.1], \"v_ui_chr_0\": 0.0"),
	};
	FString Params = Options.ParamsText;
	if (Params.IsEmpty())
	{
		TArray<FString> Characters;
		for (int32 Character = 0; Character < Options.NumCharacterEntries; ++Character)
		{
			Characters.Add(FString::Printf(TEXT("\"chr_%04d\": {%s, \"colour_ranges\": {\"LF\": %s, \"HF\": {\"%s\": %s}}}"),
				Character + 1, Calibrations[Character % UE_ARRAY_COUNT(Calibrations)], *Ranges4, *Options.HFRangeKey, *RangesHF));
		}
		Params = FString::Printf(TEXT("{\"model\": {\"ts_version\": \"%s\", \"resolution_LF\": %d, \"n_characters\": %d, ")
			TEXT("\"n_textures_of_type_per_chr\": {\"albedo\": %d, \"normal\": 0, \"cavity\": 0}, \"v_ui_axis_transform\": %d, ")
			TEXT("\"v0_range\": [\"-0.25\", \"0.5\"]}, \"characters\": {%s}}"),
			*Options.Version, Options.ResolutionLF, Options.NumCharactersInParams, Options.NumAlbedoMaps, Options.AxisTransform,
			*FString::Join(Characters, TEXT(", ")));
	}
	const FTCHARToUTF8 Utf8(*Params);
	Source.Files.Add(ParamsFileName, TArray<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
}

TSharedRef<const IResourceSource> MakeLooseFileAllocationSource(TSharedRef<const IResourceSource> Inner)
{
	return MakeShared<TestUtilsPrivate::FLooseFileAllocationSource>(MoveTemp(Inner));
}

TSharedPtr<const IResourceSource> GetBundledModelSource(FAutomationTestBase& Test)
{
	const TSharedPtr<const IResourceSource> Source = UE::TextureSynthesis::Tests::GetDefaultModelSourceOrSkip(Test);
	return Source.IsValid() ? TSharedPtr<const IResourceSource>(MakeLooseFileAllocationSource(Source.ToSharedRef())) : nullptr;
}

bool ReadBundledParams(const IResourceSource& Source, FString& OutJson, FString& OutError)
{
	TArray<uint8> Bytes;
	if (!Source.Read(CombineResourcePath(UE::TextureSynthesis::Tests::BundledLinearModelFolder, ParamsFileName), Bytes, OutError))
	{
		return false;
	}
	FFileHelper::BufferToString(OutJson, Bytes.GetData(), Bytes.Num());
	return true;
}

bool LoadBundledModel(FAutomationTestBase& Test, FModelData& OutData, const FString* ParamsJsonOverride)
{
	const TSharedPtr<const IResourceSource> Source = GetBundledModelSource(Test);
	if (!Source.IsValid())
	{
		return false;
	}
	FString Error;
	if (!LoadModelData(*MakeParamsOverrideSource(Source.ToSharedRef(), ParamsJsonOverride), UE::TextureSynthesis::Tests::BundledLinearModelFolder, OutData, Error))
	{
		Test.AddError(FString::Printf(TEXT("LoadModelData cannot load %s: %s"), *Source->DescribeFile(UE::TextureSynthesis::Tests::BundledLinearModelFolder), *Error));
		return false;
	}
	return true;
}

FAlbedoRequest MakeAlbedoRequest(const FModelParams& Params, const FModelArrays& Arrays, int32 HFIndex, const FVector2f& VUi)
{
	FAlbedoRequest Request;
	Request.HFIndex = HFIndex;
	Request.V = VUiToV(Params, Arrays, VUi);
	Request.Calibration = GetCalibration(Params.Characters[HFIndex], VUi.X);
	Request.SkinTone = SkinToneOfV(Arrays, Request.V);
	return Request;
}

void FResultDigest::AddBytes(const void* Data, int64 Size)
{
	const uint8* Bytes = static_cast<const uint8*>(Data);
	NumBytes += Size;
	while (Size > 0)
	{
		const int64 Take = FMath::Min(Size, TestUtilsPrivate::DigestChunkSize - Pending.Num());
		Pending.Append(Bytes, static_cast<int32>(Take));
		Bytes += Take;
		Size -= Take;
		if (Pending.Num() == TestUtilsPrivate::DigestChunkSize)
		{
			ChunkDigests += Sha256Hex(Pending);
			Pending.Reset();
		}
	}
}

void FResultDigest::AddInt(int32 Value)
{
	AddBytes(&Value, sizeof(Value));
}

void FResultDigest::AddFloat(float Value)
{
	AddBytes(&Value, sizeof(Value));
}

void FResultDigest::AddFloats(TConstArrayView<float> Values)
{
	AddBytes(Values.GetData(), Values.Num() * static_cast<int64>(sizeof(float)));
}

void FResultDigest::AddVector2(const FVector2f& Value)
{
	AddFloat(Value.X);
	AddFloat(Value.Y);
}

void FResultDigest::AddVector3(const FVector3f& Value)
{
	AddFloat(Value.X);
	AddFloat(Value.Y);
	AddFloat(Value.Z);
}

void FResultDigest::AddColor(const FLinearColor& Value)
{
	AddFloat(Value.R);
	AddFloat(Value.G);
	AddFloat(Value.B);
	AddFloat(Value.A);
}

void FResultDigest::AddPixels(TConstArrayView<FColor> Pixels)
{
	AddBytes(Pixels.GetData(), Pixels.Num() * static_cast<int64>(sizeof(FColor)));
}

void FResultDigest::AddString(const FString& Value)
{
	const FTCHARToUTF8 Utf8(*Value);
	AddInt(Utf8.Length());
	AddBytes(Utf8.Get(), Utf8.Length());
}

FString FResultDigest::Finish() const
{
	FString All = ChunkDigests;
	if (!Pending.IsEmpty() || All.IsEmpty())
	{
		All += Sha256Hex(Pending);
	}
	const FTCHARToUTF8 Utf8(*All);
	return Sha256Hex(Utf8.Get(), Utf8.Length());
}

void AddModelParams(FResultDigest& Digest, const FModelParams& Params)
{
	auto AddRanges = [&Digest](const FColorRanges& Ranges)
	{
		for (const FColorRange& Range : Ranges.Maps)
		{
			Digest.AddVector3(Range.Min);
			Digest.AddVector3(Range.Max);
		}
	};
	auto AddPiecewise = [&Digest](const FPiecewiseParam& Param)
	{
		Digest.AddFloat(Param.AtZero);
		Digest.AddFloat(Param.AtOne);
	};
	Digest.AddString(Params.ModelVersion);
	Digest.AddInt(Params.ResolutionLF);
	Digest.AddInt(Params.NumCharacters);
	Digest.AddInt(Params.NumAlbedoMaps);
	Digest.AddInt(Params.VUiAxisTransform);
	Digest.AddFloat(Params.V0RangeMin);
	Digest.AddFloat(Params.V0RangeMax);
	Digest.AddInt(Params.Characters.Num());
	for (const FCharacterParams& Character : Params.Characters)
	{
		AddPiecewise(Character.GainLF);
		AddPiecewise(Character.GainHF);
		AddPiecewise(Character.RednessHF);
		AddPiecewise(Character.SaturationHF);
		AddPiecewise(Character.YellownessLF);
		Digest.AddFloat(Character.VUiChr0);
		AddRanges(Character.LFRanges);
		TArray<int32> Keys;
		Character.HFRanges.GetKeys(Keys);
		Keys.Sort();
		Digest.AddInt(Keys.Num());
		for (const int32 Key : Keys)
		{
			Digest.AddInt(Key);
			AddRanges(Character.HFRanges[Key]);
		}
	}
}

FString HashPixels(TConstArrayView<FColor> Pixels)
{
	return Sha256Hex(Pixels.GetData(), Pixels.Num() * static_cast<int64>(sizeof(FColor)));
}

const TMap<FString, FString>& GetReferenceResults(FString& OutError)
{
	static const TestUtilsPrivate::FReferenceResultsFile File = TestUtilsPrivate::LoadReferenceResultsFile();
	OutError = File.Error;
	return File.Values;
}

bool TestReferenceResult(FAutomationTestBase& Test, const FString& Key, const FString& Actual)
{
	FString Error;
	const TMap<FString, FString>& Reference = GetReferenceResults(Error);
	if (!Error.IsEmpty())
	{
		Test.AddError(Error);
		return false;
	}
	const FString* Expected = Reference.Find(Key);
	if (Expected == nullptr)
	{
		Test.AddError(FString::Printf(TEXT("ReferenceResults.txt has no entry %s"), *Key));
		return false;
	}
	if (*Expected != Actual)
	{
		Test.AddError(FString::Printf(TEXT("%s: '%s', the reference results hold '%s'"), *Key, *Actual, **Expected));
		return false;
	}
	return true;
}

TArray<FVector2f> MakeCharacterVUiCases(const FCharacterParams& Character, int32 HFIndex)
{
	FRandomStream Random(TestUtilsPrivate::SynthesisVUiSeed + HFIndex);
	TArray<FVector2f> Cases = {FVector2f(0.0f, 0.0f), FVector2f(1.0f, 1.0f), FVector2f(Character.VUiChr0, Random.GetFraction())};
	for (int32 Index = 0; Index < TestUtilsPrivate::NumRandomVUi; ++Index)
	{
		const float X = Random.GetFraction();
		Cases.Emplace(X, Random.GetFraction());
	}
	return Cases;
}

TArray<FVector2f> MakeVUiGrid(int32 Steps)
{
	TArray<FVector2f> Grid;
	Grid.Reserve((Steps + 1) * (Steps + 1));
	for (int32 Row = 0; Row <= Steps; ++Row)
	{
		for (int32 Column = 0; Column <= Steps; ++Column)
		{
			Grid.Emplace(TestUtilsPrivate::GridValue(Column, Steps), TestUtilsPrivate::GridValue(Row, Steps));
		}
	}
	return Grid;
}

TArray<float> MakeRowBoundaryValues(int32 NumV1Ranges)
{
	TArray<float> Values;
	for (int32 Row = 0; Row < NumV1Ranges; ++Row)
	{
		TestUtilsPrivate::AddUlpNeighbours(static_cast<float>(static_cast<double>(Row) / (NumV1Ranges - 1.0)), Values);
		TestUtilsPrivate::AddUlpNeighbours(1.0f - static_cast<float>(static_cast<double>(Row) / (NumV1Ranges - 1.0)), Values);
	}
	Values.RemoveAll([](float Value) { return !(Value >= 0.0f && Value <= 1.0f); });
	return Values;
}

TArray<FVector2f> MakeRowBoundaryVUis(int32 NumV1Ranges)
{
	const float CrossValues[] = {0.0f, nextafterf(0.0f, 1.0f), 0.25f, 0.5f, 0.75f, nextafterf(1.0f, 0.0f), 1.0f};
	TArray<FVector2f> VUis;
	for (const float X : MakeRowBoundaryValues(NumV1Ranges))
	{
		for (const float Y : CrossValues)
		{
			VUis.Emplace(X, Y);
			VUis.Emplace(Y, X);
		}
	}
	return VUis;
}

TArray<FVector2f> MakeAxisTransformVUis(int32 NumV1Ranges)
{
	TArray<FVector2f> VUis = MakeVUiGrid(100);
	for (const float X : MakeRowBoundaryValues(NumV1Ranges))
	{
		VUis.Emplace(X, 0.5f);
		VUis.Emplace(X, 1.0f);
		VUis.Emplace(0.25f, X);
	}
	return VUis;
}

TArray<float> MakeCalibrationValues(float VUiChr0)
{
	TArray<float> Values;
	for (int32 Index = 0; Index <= TestUtilsPrivate::CalibrationSteps; ++Index)
	{
		Values.Add(TestUtilsPrivate::GridValue(Index, TestUtilsPrivate::CalibrationSteps));
	}
	for (const float Center : {0.0f, 1.0f, VUiChr0})
	{
		TestUtilsPrivate::AddUlpNeighbours(Center, Values);
		TestUtilsPrivate::AddUlpNeighbours(Center - FLT_EPSILON, Values);
		TestUtilsPrivate::AddUlpNeighbours(Center + FLT_EPSILON, Values);
	}
	return Values;
}

TConstArrayView<float> GetSyntheticVUiChr0Values()
{
	static const float Values[] = {0.0f, 1.0f, 0.5f, FLT_EPSILON, 1.0f - FLT_EPSILON, 0.3333333f, nextafterf(0.0f, 1.0f)};
	return Values;
}

TConstArrayView<float> GetNeutralLFYellownessValues()
{
	static const float Values[] = {0.0f, -0.0f, 0.3f, -0.3f, 0.0123f};
	return Values;
}

TConstArrayView<FResizeCase> GetResizeCases()
{
	static const FResizeCase Cases[] = {{128, 512, false}, {128, 200, true}, {100, 512, true}, {7, 3, true}, {64, 64, false},
		{64, 64, true}, {512, 128, true}, {1, 5, true}, {3, 1000, true}, {255, 256, false}};
	return Cases;
}

TArray<FResizeInput> MakeResizeInputs()
{
	FRandomStream Random(TestUtilsPrivate::SynthesisVUiSeed);
	TArray<FResizeInput> Inputs;
	for (const FResizeCase& Case : GetResizeCases())
	{
		FResizeInput& Input = Inputs.AddDefaulted_GetRef();
		Input.Case = Case;
		Input.RGB.SetNumUninitialized(3 * Case.InSize * Case.InSize);
		for (float& Value : Input.RGB)
		{
			Value = Random.FRandRange(-1.0f, 2.0f);
		}
		if (Case.bOffset)
		{
			// Three separate statements: the order of the calls is the stream's order.
			const float X = Random.FRandRange(-1.0f, 1.0f);
			const float Y = Random.FRandRange(-1.0f, 1.0f);
			const float Z = Random.FRandRange(-1.0f, 1.0f);
			Input.Offset = FVector3f(X, Y, Z);
		}
	}
	return Inputs;
}

bool MakeYellownessJson(FString& OutJson, FString& OutError)
{
	FString Json;
	FString ReadError;
	const TSharedPtr<const IResourceSource> Source = UE::TextureSynthesis::Tests::GetDefaultModelSource(ReadError);
	if (!Source.IsValid() || !ReadBundledParams(*Source, Json, ReadError))
	{
		OutError = FString::Printf(TEXT("Cannot read the bundled ts_params.json: %s"), *ReadError);
		return false;
	}
	const TCHAR* const Values[] = {TEXT("[0.3, -0.3]"), TEXT("[-0.3, 0.3]"), TEXT("[0.3, 0.17]"), TEXT("[-0.11, -0.3]")};
	const FString Key = TEXT("\"yellowness_LF\"");
	int32 NumReplaced = 0;
	int32 Search = 0;
	while (true)
	{
		const int32 KeyAt = Json.Find(Key, ESearchCase::CaseSensitive, ESearchDir::FromStart, Search);
		if (KeyAt == INDEX_NONE)
		{
			break;
		}
		const int32 Open = Json.Find(TEXT("["), ESearchCase::CaseSensitive, ESearchDir::FromStart, KeyAt);
		const int32 Close = Open == INDEX_NONE ? INDEX_NONE : Json.Find(TEXT("]"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Open);
		if (Close == INDEX_NONE)
		{
			OutError = TEXT("A yellowness_LF entry of the bundled ts_params.json is not an array");
			return false;
		}
		const FString Replacement = Values[NumReplaced % UE_ARRAY_COUNT(Values)];
		Json = Json.Left(Open) + Replacement + Json.Mid(Close + 1);
		Search = Open + Replacement.Len();
		++NumReplaced;
	}
	if (NumReplaced == 0)
	{
		OutError = TEXT("The bundled ts_params.json has no yellowness_LF to override");
		return false;
	}
	OutJson = MoveTemp(Json);
	return true;
}

TArray<FYellownessCase> MakeYellownessCases(const FModelParams& Params)
{
	using namespace TestUtilsPrivate;
	FRandomStream Random(SynthesisVUiSeed);
	TArray<FYellownessCase> Cases;
	for (int32 Case = 0; Case < NumYellownessCases; ++Case)
	{
		FYellownessCase& Out = Cases.AddDefaulted_GetRef();
		Out.HFIndex = Case * Params.Characters.Num() / NumYellownessCases;
		const FCharacterParams& Character = Params.Characters[Out.HFIndex];
		// The ends give the override values themselves; every other point but v_ui_chr_0 gives a blend of them.
		const float X = Case % 10 == 0 ? 0.0f : (Case % 10 == 1 ? 1.0f : Random.GetFraction());
		Out.VUi = FVector2f(X, Random.GetFraction());
		if (FMath::Abs(Out.VUi.X - Character.VUiChr0) < 1.0e-3f)
		{
			Out.VUi.X = FMath::Frac(Out.VUi.X + 0.5f);
		}
		Out.NumThreads = (Case % 2 != 0) ? YellownessThreads : 0;
	}
	return Cases;
}

TArray<FParityRequest> MakeBundledParityRequests(const FModelParams& Params)
{
	FRandomStream Stream(TestUtilsPrivate::ParitySeed);
	TArray<FParityRequest> Requests;
	for (int32 HFIndex = 0; HFIndex < Params.NumCharacters; ++HFIndex)
	{
		Requests.Add({HFIndex, FVector2f(0.0f, 0.0f)});
		Requests.Add({HFIndex, FVector2f(1.0f, 1.0f)});
		Requests.Add({HFIndex, FVector2f(Params.Characters[HFIndex].VUiChr0, Stream.GetFraction())});
		for (int32 Index = 0; Index < 5; ++Index)
		{
			const float X = Stream.GetFraction();
			Requests.Add({HFIndex, FVector2f(X, Stream.GetFraction())});
		}
	}
	return Requests;
}

TArray<FParityRequest> MakeSyntheticParityRequests(int32 NumCharacters)
{
	TArray<FParityRequest> Requests;
	for (int32 HFIndex = 0; HFIndex < NumCharacters; ++HFIndex)
	{
		for (int32 Y = 0; Y <= 10; ++Y)
		{
			for (int32 X = 0; X <= 10; ++X)
			{
				Requests.Add({HFIndex, FVector2f(static_cast<float>(X) / 10.0f, static_cast<float>(Y) / 10.0f)});
			}
		}
	}
	return Requests;
}

TConstArrayView<int32> GetPerfCharacters()
{
	static const int32 Characters[] = {0, 95};
	return Characters;
}

TConstArrayView<FVector2f> GetPerfVUis()
{
	static const FVector2f VUis[] = {FVector2f(0.37f, 0.61f), FVector2f(0.85f, 0.2f)};
	return VUis;
}

TArray<FParamsVariant> MakeParamsVariants(const FString& Bundled)
{
	TArray<FParamsVariant> Variants;
	Variants.Add({TEXT("v_ui_axis_transform 1"), ReplaceFirst(Bundled, TEXT("\"v_ui_axis_transform\": 0"), TEXT("\"v_ui_axis_transform\": 1"))});
	Variants.Add({TEXT("v_ui_axis_transform 2"), ReplaceFirst(Bundled, TEXT("\"v_ui_axis_transform\": 0"), TEXT("\"v_ui_axis_transform\": 2"))});
	Variants.Add({TEXT("v_ui_axis_transform 3"), ReplaceFirst(Bundled, TEXT("\"v_ui_axis_transform\": 0"), TEXT("\"v_ui_axis_transform\": 3"))});
	Variants.Add({TEXT("resolution_LF with a fraction (truncated)"), ReplaceFirst(Bundled, TEXT("\"resolution_LF\": 128"), TEXT("\"resolution_LF\": 128.75"))});
	Variants.Add({TEXT("v0_range strings with leading white space"), ReplaceFirst(Bundled, TEXT("\"-0.11722010113\""), TEXT("\" \\t-0.11722010113\""))});
	Variants.Add({TEXT("extra members, an unknown texture type after albedo, a 154th character"),
		ReplaceFirst(ReplaceFirst(ReplaceFirst(Bundled, TEXT("\"model\": {"), TEXT("\"model\": {\"extra\": [1, {\"a\": null}, true], ")),
			TEXT("\"cavity\": 0"), TEXT("\"cavity\": 0, \"zzz\": 7")),
			TEXT("\"characters\": {"), TEXT("\"characters\": {\"chr_0154\": 5, "))});
	{
		FString Text = Bundled;
		Text.ReplaceInline(TEXT(" 0.0,"), TEXT(" 0,"), ESearchCase::CaseSensitive);
		Text.ReplaceInline(TEXT(" 0.0\n"), TEXT(" -0.0\n"), ESearchCase::CaseSensitive);
		Text.ReplaceInline(TEXT(" 1.1,"), TEXT(" 11E-1,"), ESearchCase::CaseSensitive);
		Text.ReplaceInline(TEXT(" 0.9\n"), TEXT(" 0.900000000000000000000000000000000000000001\n"), ESearchCase::CaseSensitive);
		Text.ReplaceInline(TEXT(" 1.2,"), TEXT(" 1,"), ESearchCase::CaseSensitive);
		Variants.Add({TEXT("integer literals, negative zero, exponents and long mantissas"), Text});
	}
	{
		// Two keys of resolution 512: "0512" reads as 512 and "512" sorts after "0512", so "512" wins.
		const FString Ranges = TEXT("[[0, 0, 0, 1, 1, 1], [0, 0, 0, 1, 1, 1], [0, 0, 0, 1, 1, 1], [0, 0, 0, 1, 1, 1]]");
		FString Text = Bundled;
		Text.ReplaceInline(TEXT("\"HF\": {"), *FString::Printf(TEXT("\"HF\": {\"0512\": %s, \"128\": %s, "), *Ranges, *Ranges), ESearchCase::CaseSensitive);
		Variants.Add({TEXT("HF keys 0512 and 128 next to 512"), Text});
	}
	return Variants;
}

TArray<FNpyErrorCase> MakeNpyErrorCases()
{
	TArray<uint8> Truncated = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	Truncated.SetNum(9);
	TArray<uint8> ShortHeader = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	ShortHeader.SetNum(40);
	TArray<uint8> NotNpy = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	NotNpy[1] = 'X';
	TArray<uint8> Version2 = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	Version2[6] = 2;
	TArray<uint8> Version11 = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	Version11[7] = 1;
	TArray<uint8> NotADictionary = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	for (int32 Index = 10; Index < 20; ++Index)
	{
		NotADictionary[Index] = 'x';
	}
	TArray<FNpyErrorCase> Cases;
	Cases.Add({TEXT("a file shorter than the NumPy pre-header"), TEXT("v1_ranges.npy"), Truncated, TEXT("Invalid linear model file: v1_ranges.npy: not a NumPy file")});
	Cases.Add({TEXT("a truncated NumPy header"), TEXT("v1_ranges.npy"), ShortHeader, TEXT("Invalid linear model file: v1_ranges.npy: truncated NumPy header")});
	Cases.Add({TEXT("a wrong magic string"), TEXT("v1_ranges.npy"), NotNpy, TEXT("Invalid linear model file: v1_ranges.npy: not a NumPy file")});
	Cases.Add({TEXT("a Fortran-order array"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4, true), TEXT("Invalid linear model file: v1_ranges.npy: Fortran-order NumPy arrays are not supported")});
	Cases.Add({TEXT("an unsupported element type"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f8"), TEXT("(5, 2)"), 5 * 2 * 8), TEXT("Invalid linear model file: v1_ranges.npy: unsupported NumPy element type <f8")});
	Cases.Add({TEXT("missing data bytes"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4 - 1), TEXT("Invalid linear model file: v1_ranges.npy: NumPy data size does not match the shape")});
	Cases.Add({TEXT("a three-dimensional array that is not flattened"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 2, 1)"), 5 * 2 * 4), TEXT("Invalid linear model file: v1_ranges.npy: unsupported NumPy array rank")});
	Cases.Add({TEXT("a three-dimensional shape whose product overflows"), TEXT("yellow_mask.npy"), MakeNpy(TEXT("<f4"), TEXT("(2000000000, 2000000000, 4)"), 16), TEXT("Invalid linear model file: yellow_mask.npy: NumPy data size does not match the shape")});
	Cases.Add({TEXT("a wrong element type of a known file"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("|u1"), TEXT("(5, 2)"), 5 * 2), TEXT("Invalid linear model: unexpected element type in v1_ranges.npy")});
	Cases.Add({TEXT("v1_ranges with one column"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 1)"), 5 * 4), TEXT("Invalid linear model: v1_ranges.npy must hold at least one row of two values")});
	Cases.Add({TEXT("skin_tones_pca_mu with two values"), TEXT("skin_tones_pca_mu.npy"), MakeNpy(TEXT("<f4"), TEXT("(2,)"), 2 * 4), TEXT("Invalid linear model: skin_tones_pca_mu.npy must hold three values")});
	Cases.Add({TEXT("skin_tones_pca_S with three values"), TEXT("skin_tones_pca_S.npy"), MakeNpy(TEXT("<f4"), TEXT("(3,)"), 3 * 4), TEXT("Invalid linear model: skin_tones_pca_S.npy must hold two values")});
	Cases.Add({TEXT("skin_tones_pca_T as 2 x 3"), TEXT("skin_tones_pca_T.npy"), MakeNpy(TEXT("<f4"), TEXT("(2, 3)"), 6 * 4), TEXT("Invalid linear model: skin_tones_pca_T.npy must be a 3 x 2 array")});
	Cases.Add({TEXT("an LF model of another resolution"), TEXT("albedo_LF_model.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 48)"), 3 * 48 * 4), TEXT("Invalid linear model: the LF model or the yellow mask does not match the LF resolution")});
	Cases.Add({TEXT("HF rows that are not square RGB images"), TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("|u1"), TEXT("(2, 50)"), 2 * 50), TEXT("Invalid linear model: the HF and LF arrays do not hold square RGB images")});
	// TextureSynthesis.LinearModel.InitErrors.
	Cases.Add({TEXT("an empty file"), TEXT("v1_ranges.npy"), TArray<uint8>(), TEXT("Invalid linear model file: v1_ranges.npy: not a NumPy file")});
	Cases.Add({TEXT("NumPy format version 2.0"), TEXT("v1_ranges.npy"), Version2, TEXT("Invalid linear model file: v1_ranges.npy: unsupported NumPy file version")});
	Cases.Add({TEXT("NumPy format version 1.1"), TEXT("v1_ranges.npy"), Version11, TEXT("Invalid linear model file: v1_ranges.npy: unsupported NumPy file version")});
	Cases.Add({TEXT("a header that is not a dictionary"), TEXT("v1_ranges.npy"), NotADictionary, TEXT("Invalid linear model file: v1_ranges.npy: NumPy header: Header parsing error")});
	Cases.Add({TEXT("big-endian float32"), TEXT("v1_ranges.npy"), MakeNpy(TEXT(">f4"), TEXT("(5, 2)"), 5 * 2 * 4), TEXT("Invalid linear model file: v1_ranges.npy: unsupported NumPy element type >f4")});
	Cases.Add({TEXT("int32"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<i4"), TEXT("(5, 2)"), 5 * 2 * 4), TEXT("Invalid linear model file: v1_ranges.npy: unsupported NumPy element type <i4")});
	Cases.Add({TEXT("big-endian uint16"), TEXT("albedo_LF_0.npy"), MakeNpy(TEXT(">u2"), TEXT("(2, 12)"), 2 * 12 * 2), TEXT("Invalid linear model file: albedo_LF_0.npy: unsupported NumPy element type >u2")});
	Cases.Add({TEXT("a Fortran-order HF array"), TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("|u1"), TEXT("(2, 48)"), 2 * 48, true), TEXT("Invalid linear model file: albedo_HF_0.npy: Fortran-order NumPy arrays are not supported")});
	Cases.Add({TEXT("a zero dimension"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(0, 2)"), 0), TEXT("Invalid linear model file: v1_ranges.npy: NumPy data size does not match the shape")});
	Cases.Add({TEXT("a zero-dimensional array"), TEXT("skin_tones_pca_S.npy"), MakeNpy(TEXT("<f4"), TEXT("()"), 4), TEXT("Invalid linear model file: skin_tones_pca_S.npy: NumPy header: Header parsing error")});
	Cases.Add({TEXT("uint8 LF data"), TEXT("albedo_LF_0.npy"), MakeNpy(TEXT("|u1"), TEXT("(2, 12)"), 2 * 12), TEXT("Invalid linear model: unexpected element type in albedo_LF_0.npy")});
	Cases.Add({TEXT("uint16 HF data"), TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("<u2"), TEXT("(2, 48)"), 2 * 48 * 2), TEXT("Invalid linear model: unexpected element type in albedo_HF_0.npy")});
	Cases.Add({TEXT("float32 HF data"), TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("<f4"), TEXT("(2, 48)"), 2 * 48 * 4), TEXT("Invalid linear model: unexpected element type in albedo_HF_0.npy")});
	Cases.Add({TEXT("LF rows of three characters"), TEXT("albedo_LF_0.npy"), MakeNpy(TEXT("<u2"), TEXT("(3, 12)"), 3 * 12 * 2), TEXT("Invalid linear model: the HF and LF arrays hold different character counts")});
	Cases.Add({TEXT("LF rows that are not square RGB images"), TEXT("albedo_LF_0.npy"), MakeNpy(TEXT("<u2"), TEXT("(2, 15)"), 2 * 15 * 2), TEXT("Invalid linear model: the HF and LF arrays do not hold square RGB images")});
	Cases.Add({TEXT("a yellow mask of 13 values"), TEXT("yellow_mask.npy"), MakeNpy(TEXT("<f4"), TEXT("(13,)"), 13 * 4), TEXT("Invalid linear model: the LF model or the yellow mask does not match the LF resolution")});
	Cases.Add({TEXT("an LF model of two rows"), TEXT("albedo_LF_model.npy"), MakeNpy(TEXT("<f4"), TEXT("(2, 12)"), 2 * 12 * 4), TEXT("Invalid linear model: the LF model or the yellow mask does not match the LF resolution")});
	Cases.Add({TEXT("a three-dimensional T"), TEXT("skin_tones_pca_T.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 2, 1)"), 6 * 4), TEXT("Invalid linear model file: skin_tones_pca_T.npy: unsupported NumPy array rank")});
	Cases.Add({TEXT("T as 3 x 3"), TEXT("skin_tones_pca_T.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 3)"), 9 * 4), TEXT("Invalid linear model: skin_tones_pca_T.npy must be a 3 x 2 array")});
	Cases.Add({TEXT("v1_ranges with three columns"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 3)"), 15 * 4), TEXT("Invalid linear model: v1_ranges.npy must hold at least one row of two values")});
	Cases.Add({TEXT("v1_ranges as one dimension"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(10,)"), 10 * 4), TEXT("Invalid linear model: v1_ranges.npy must hold at least one row of two values")});
	return Cases;
}

TConstArrayView<const TCHAR*> GetNpyGrammarHeaders()
{
	static const TCHAR* const Headers[] = {
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (5, 2), }"),
		TEXT("{\"descr\": \"<f4\", \"fortran_order\": False, \"shape\": (5, 2)}"),
		TEXT("{`descr`: `<f4`, `fortran_order`: False, `shape`: (10,)}"),
		TEXT("{'shape': (5L, 2L), 'fortran_order': False, 'descr': '<f4'}"),
		TEXT("{'descr':'<f4','fortran_order':False,'shape':(5,2)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (  5,  2)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (5 , 2)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (5, 2, )}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': ()}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': 5}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (5, 2)"),
		TEXT("{'descr': '<f4', 'fortran_order': False}"),
		TEXT("{'descr': '<f4', 'fortran_order': Maybe, 'shape': (5, 2)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False}, 'shape': (5, 2)}"),
		TEXT("{'descr': '<f4', 'extra': 1, 'fortran_order': False, 'shape': (5, 2)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (5, 2), 'descr': '|u1'}"),
		TEXT("{'descr': '<f4' 'fortran_order': False 'shape': (5, 2)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (5, 2)}trailing"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (5x, 2)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (99999999999, 2)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (1, 1, 10)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (1, 1, 1, 10)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (2, 3)}"),
		TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (3, 4)}"),
		TEXT("{'descr': 'f4', 'fortran_order': False, 'shape': (5, 2)}"),
		TEXT("{'descr"),
		TEXT("{'descr'"),
		TEXT("x"),
		TEXT(""),
	};
	return Headers;
}

TArray<uint8> GetNpyGrammarData()
{
	return FloatBytes({1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 7.0f, 8.0f, 9.0f, 10.0f});
}

FString DescribeParseNpy(TConstArrayView<uint8> Bytes, bool bFlatten)
{
	FNpyArrayView Array;
	FString Error;
	if (!ParseNpy(TArrayView64<const uint8>(Bytes.GetData(), Bytes.Num()), bFlatten, Array, Error))
	{
		return TEXT("error ") + Error;
	}
	if (Array.Data != Bytes.GetData() + Array.DataOffset)
	{
		return TEXT("error the data pointer is not the data offset");
	}
	return FString::Printf(TEXT("ok %lld %lld %d %c %lld"), Array.Rows, Array.Columns, Array.WordSize, static_cast<TCHAR>(Array.Kind), Array.DataOffset);
}
namespace TestUtilsPrivate
{
constexpr float Scale8 = 1.0f / 255.0f;
constexpr float Scale16 = 1.0f / 65535.0f;

template <typename CodeType>
void ReferenceDecode(const CodeType* Codes, int64 NumValues, const FColorRange& Range, float Scale, TArrayView<float> OutRGB)
{
	check(OutRGB.Num() == NumValues);
	const float Min[3] = {Range.Min.X, Range.Min.Y, Range.Min.Z};
	const float Interval[3] = {Range.Max.X - Range.Min.X, Range.Max.Y - Range.Min.Y, Range.Max.Z - Range.Min.Z};
	for (int64 Index = 0; Index < NumValues; ++Index)
	{
		const int32 Channel = static_cast<int32>(Index % 3);
		OutRGB[Index] = Min[Channel] + Scale * (static_cast<float>(Codes[Index]) * Interval[Channel]);
	}
}

struct FReferenceTap
{
	int32 Index[4];
	float Coeff[4];
};

FReferenceTap MakeReferenceTap(int32 OutIndex, int32 InSize, int32 OutSize)
{
	const float Position = (static_cast<float>(OutIndex) + 0.5f) * static_cast<float>(InSize) / static_cast<float>(OutSize) - 0.5f;
	const float Floor = floorf(Position);
	const int32 First = static_cast<int32>(Floor);
	const float T = Position - Floor;
	constexpr float A = -0.75f;
	FReferenceTap Tap;
	Tap.Coeff[0] = ((A * (T + 1.0f) - 5.0f * A) * (T + 1.0f) + 8.0f * A) * (T + 1.0f) - 4.0f * A;
	Tap.Coeff[1] = ((A + 2.0f) * T - (A + 3.0f)) * T * T + 1.0f;
	Tap.Coeff[2] = ((A + 2.0f) * (1.0f - T) - (A + 3.0f)) * (1.0f - T) * (1.0f - T) + 1.0f;
	Tap.Coeff[3] = 1.0f - Tap.Coeff[0] - Tap.Coeff[1] - Tap.Coeff[2];
	for (int32 Tap4 = 0; Tap4 < 4; ++Tap4)
	{
		Tap.Index[Tap4] = FMath::Clamp(First - 1 + Tap4, 0, InSize - 1);
	}
	return Tap;
}

uint8 ReferenceQuantize(float Value)
{
	if (FMath::IsNaN(Value))
	{
		return 0;
	}
	Value = (1.0f < Value) ? 1.0f : Value;
	Value = (Value < 0.0f) ? 0.0f : Value;
	return static_cast<uint8>(Value * 255.0f);
}
}

void ReferenceNeutralLF(const FModelArrays& Arrays, const FVector2f& V, float YellownessLF, TArrayView<float> OutRGB)
{
	const int64 NumValues = 3 * static_cast<int64>(Arrays.ResolutionLF) * Arrays.ResolutionLF;
	check(OutRGB.Num() == NumValues && Arrays.AlbedoLFModel.Num() >= 3 * NumValues && Arrays.YellowMask.Num() >= NumValues);
	const float* Mean = Arrays.AlbedoLFModel.GetData();
	const float* CoeffV0 = Mean + NumValues;
	const float* CoeffV1 = CoeffV0 + NumValues;
	const float Gain[3] = {1.0f + 1.2f * YellownessLF, 1.0f + 0.25f * YellownessLF, 1.0f - 2.0f * YellownessLF};
	for (int64 Index = 0; Index < NumValues; ++Index)
	{
		float Coeff = CoeffV0[Index];
		if (YellownessLF != 0.0f)
		{
			const float Mask = Arrays.YellowMask[Index];
			const float Graded = Coeff * Gain[Index % 3];
			Coeff = Coeff * (1.0f - Mask) + Graded * Mask;
		}
		OutRGB[Index] = (Mean[Index] + Coeff * V.X) + CoeffV1[Index] * V.Y;
	}
}

void ReferenceDecodeLFComplement(const FModelArrays& Arrays, int32 HFIndex, const FColorRange& Range, TArrayView<float> OutRGB)
{
	const int64 NumValues = 3 * static_cast<int64>(Arrays.ResolutionLF) * Arrays.ResolutionLF;
	check((HFIndex + 1) * NumValues <= Arrays.AlbedoLF.Num());
	TestUtilsPrivate::ReferenceDecode(Arrays.AlbedoLF.GetData() + HFIndex * NumValues, NumValues, Range, TestUtilsPrivate::Scale16, OutRGB);
}

void ReferenceDecodeHF(const FModelArrays& Arrays, int32 HFIndex, const FColorRange& Range, TArrayView<float> OutRGB)
{
	const int64 NumValues = 3 * static_cast<int64>(Arrays.Resolution) * Arrays.Resolution;
	check((HFIndex + 1) * NumValues <= Arrays.AlbedoHF.Num());
	TestUtilsPrivate::ReferenceDecode(Arrays.AlbedoHF.GetData() + HFIndex * NumValues, NumValues, Range, TestUtilsPrivate::Scale8, OutRGB);
}

void ReferenceResizeCubic(TConstArrayView<float> InRGB, int32 InSize, int32 OutSize, const FVector3f& Offset, TArrayView<float> OutRGB)
{
	using namespace TestUtilsPrivate;
	check(InSize > 0 && OutSize > 0 && InRGB.Num() == 3 * InSize * InSize && OutRGB.Num() == 3 * OutSize * OutSize);
	if (InSize == OutSize && Offset.X == 0.0f && Offset.Y == 0.0f && Offset.Z == 0.0f)
	{
		FMemory::Memcpy(OutRGB.GetData(), InRGB.GetData(), InRGB.Num() * sizeof(float));
		return;
	}
	TArray<FReferenceTap> Taps;
	for (int32 Index = 0; Index < OutSize; ++Index)
	{
		Taps.Add(MakeReferenceTap(Index, InSize, OutSize));
	}
	const float OffsetRGB[3] = {Offset.X, Offset.Y, Offset.Z};
	TArray<float> Rows;
	Rows.SetNumUninitialized(3 * InSize * OutSize);
	for (int32 Y = 0; Y < InSize; ++Y)
	{
		const float* In = InRGB.GetData() + 3 * Y * InSize;
		for (int32 X = 0; X < OutSize; ++X)
		{
			const FReferenceTap& Tap = Taps[X];
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				Rows[3 * (Y * OutSize + X) + Channel] = (((Tap.Coeff[0] * In[3 * Tap.Index[0] + Channel] + Tap.Coeff[1] * In[3 * Tap.Index[1] + Channel])
					+ Tap.Coeff[2] * In[3 * Tap.Index[2] + Channel]) + Tap.Coeff[3] * In[3 * Tap.Index[3] + Channel]) + OffsetRGB[Channel];
			}
		}
	}
	const int32 RowValues = 3 * OutSize;
	for (int32 Y = 0; Y < OutSize; ++Y)
	{
		const FReferenceTap& Tap = Taps[Y];
		for (int32 Index = 0; Index < RowValues; ++Index)
		{
			OutRGB[Y * RowValues + Index] = ((Tap.Coeff[0] * Rows[Tap.Index[0] * RowValues + Index] + Tap.Coeff[1] * Rows[Tap.Index[1] * RowValues + Index])
				+ Tap.Coeff[2] * Rows[Tap.Index[2] * RowValues + Index]) + Tap.Coeff[3] * Rows[Tap.Index[3] * RowValues + Index];
		}
	}
}

void ReferenceSynthesizeAlbedo(const FModelParams& Params, const FModelArrays& Arrays, const FAlbedoRequest& Request, TArrayView<FColor> OutBGRA)
{
	using namespace TestUtilsPrivate;
	const int32 Resolution = Arrays.Resolution;
	const int32 ResolutionLF = Arrays.ResolutionLF;
	check(OutBGRA.Num() == Resolution * Resolution);
	const FCharacterParams& Character = Params.Characters[Request.HFIndex];
	const FCalibration& Calibration = Request.Calibration;

	TArray<float> LFTexture;
	TArray<float> Complement;
	LFTexture.SetNumUninitialized(3 * ResolutionLF * ResolutionLF);
	Complement.SetNumUninitialized(LFTexture.Num());
	ReferenceNeutralLF(Arrays, Request.V, Calibration.YellownessLF, LFTexture);
	ReferenceDecodeLFComplement(Arrays, Request.HFIndex, Character.LFRanges.Maps[0], Complement);
	for (int32 Index = 0; Index < LFTexture.Num(); ++Index)
	{
		LFTexture[Index] = LFTexture[Index] + Calibration.GainLF * Complement[Index];
	}
	TArray<float> Texture;
	TArray<float> HF;
	Texture.SetNumUninitialized(3 * Resolution * Resolution);
	HF.SetNumUninitialized(Texture.Num());
	ReferenceResizeCubic(LFTexture, ResolutionLF, Resolution, Request.SkinTone, Texture);
	ReferenceDecodeHF(Arrays, Request.HFIndex, Character.HFRanges.FindChecked(Resolution).Maps[0], HF);

	const float Div3 = static_cast<float>(1.0 / 3.0);
	for (int32 Pixel = 0; Pixel < Resolution * Resolution; ++Pixel)
	{
		float* const H = HF.GetData() + 3 * Pixel;
		float* const T = Texture.GetData() + 3 * Pixel;
		const float Luminance = (H[0] + (H[1] + H[2])) * Div3;
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			H[Channel] = Luminance + (H[Channel] - Luminance) * Calibration.SaturationHF;
		}
		H[0] *= 1.0f - Calibration.RednessHF;
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			T[Channel] = T[Channel] + Calibration.GainHF * H[Channel];
		}
		OutBGRA[Pixel] = FColor(ReferenceQuantize(T[0]), ReferenceQuantize(T[1]), ReferenceQuantize(T[2]), 255);
	}
}
}

#endif
