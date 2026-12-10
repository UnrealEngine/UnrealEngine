// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModelTests/LinearModelTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/StringConv.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "LinearModel.h"
#include "LinearModel/ModelData.h"
#include "Math/NumericLimits.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ResourceSource.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sha256.h"
#include "Templates/UniquePtr.h"
#include "Tests/TextureSynthesisTestModel.h"

#include <atomic>
#include <clocale>
#include <locale.h>
#if PLATFORM_WINDOWS
#include <string>
#elif PLATFORM_APPLE
#include <xlocale.h>
#endif
#include <limits>

namespace UE::TextureSynthesis::LinearModel::Tests
{
namespace ModelDataTestPrivate
{
constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
constexpr EAutomationTestFlags PerfTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter;
/**
 * A loose bound of the warm FLinearModel::Init time of the bundled model (15 to 30 ms measured on Linux, 38 to 40 ms on a
 * quiet Win64 Xeon 8375C). It catches a lost overlap only on a quiet host: co-tenant load stretches the reads and the
 * parse, so a tight default would flake. -TSPerfInitBudgetMs=<n> sets a tight bound for a run on a quiet host, for
 * example 45 for the loose folder and the config asset on that Xeon.
 */
constexpr double InitBudgetMs = 500.0;
constexpr int32 NumWarmInits = 5;

/**
 * Compares IResourceSource::StartRead with Read for one file: the result, the bytes, their allocated size and the error
 * are Read's, and the completion function ran once by the time the request is destroyed.
 */
void TestStartReadMatchesRead(FAutomationTestBase& Test, const IResourceSource& Source, const FString& SourceName, const FString& Path)
{
	TArray<uint8> ReadBytes;
	FString ReadError;
	const bool bRead = Source.Read(Path, ReadBytes, ReadError);
	TArray<uint8> Bytes;
	FString Error;
	std::atomic<int32> NumCalls{0};
	std::atomic<bool> bStarted{false};
	{
		const TUniquePtr<IResourceReadRequest> Request = Source.StartRead(Path, Bytes, Error, [&NumCalls, &bStarted](bool bOk)
		{
			bStarted = bOk;
			++NumCalls;
		});
	}
	const FString What = FString::Printf(TEXT("StartRead of %s, %s"), *SourceName, *Path);
	Test.TestEqual(What + TEXT(": calls of the completion function"), NumCalls.load(), 1);
	Test.TestEqual(What + TEXT(": the result of Read"), bStarted.load(), bRead);
	Test.TestTrue(What + TEXT(": the bytes of Read"), Bytes == ReadBytes);
	// The model reports the allocated size of its files; it must not depend on how they were read.
	Test.TestEqual(What + TEXT(": the allocated size of Read"), static_cast<int64>(Bytes.GetAllocatedSize()), static_cast<int64>(ReadBytes.GetAllocatedSize()));
	Test.TestEqual(What + TEXT(": the error of Read"), Error, ReadError);
}

/** Counts float and value comparisons and reports the first mismatches. */
struct FBitCompare
{
	explicit FBitCompare(FAutomationTestBase& InTest)
		: Test(InTest)
	{
	}

	void Float(const FString& Label, float Actual, float Expected)
	{
		++NumCompared;
		if (FMemory::Memcmp(&Actual, &Expected, sizeof(float)) != 0)
		{
			Mismatch(FString::Printf(TEXT("%s: %.9g (0x%08x), expected %.9g (0x%08x)"), *Label, Actual, BitsOf(Actual), Expected, BitsOf(Expected)));
		}
	}

	void Vector(const FString& Label, const FVector3f& Actual, const FVector3f& Expected)
	{
		Float(Label + TEXT(".R"), Actual.X, Expected.X);
		Float(Label + TEXT(".G"), Actual.Y, Expected.Y);
		Float(Label + TEXT(".B"), Actual.Z, Expected.Z);
	}

	void Ranges(const FString& Label, const FColorRanges& Actual, const FColorRanges& Expected)
	{
		for (int32 Map = 0; Map < NumColorRanges; ++Map)
		{
			Vector(FString::Printf(TEXT("%s[%d].Min"), *Label, Map), Actual.Maps[Map].Min, Expected.Maps[Map].Min);
			Vector(FString::Printf(TEXT("%s[%d].Max"), *Label, Map), Actual.Maps[Map].Max, Expected.Maps[Map].Max);
		}
	}

	template <typename T>
	void Value(const FString& Label, const T& Actual, const T& Expected)
	{
		++NumCompared;
		if (!(Actual == Expected))
		{
			Mismatch(Label);
		}
	}

	void Params(const FModelParams& Actual, const FModelParams& Expected)
	{
		Value(TEXT("ModelVersion"), Actual.ModelVersion, Expected.ModelVersion);
		Value(TEXT("ResolutionLF"), Actual.ResolutionLF, Expected.ResolutionLF);
		Value(TEXT("NumCharacters"), Actual.NumCharacters, Expected.NumCharacters);
		Value(TEXT("NumAlbedoMaps"), Actual.NumAlbedoMaps, Expected.NumAlbedoMaps);
		Value(TEXT("VUiAxisTransform"), Actual.VUiAxisTransform, Expected.VUiAxisTransform);
		Float(TEXT("V0RangeMin"), Actual.V0RangeMin, Expected.V0RangeMin);
		Float(TEXT("V0RangeMax"), Actual.V0RangeMax, Expected.V0RangeMax);
		Value(TEXT("Characters.Num"), Actual.Characters.Num(), Expected.Characters.Num());
		for (int32 Index = 0; Index < FMath::Min(Actual.Characters.Num(), Expected.Characters.Num()); ++Index)
		{
			const FCharacterParams& N = Actual.Characters[Index];
			const FCharacterParams& T = Expected.Characters[Index];
			const FString Name = FString::Printf(TEXT("chr_%04d"), Index + 1);
			const auto Piecewise = [this, &Name](const TCHAR* Param, const FPiecewiseParam& A, const FPiecewiseParam& B)
			{
				Float(FString::Printf(TEXT("%s.%s[0]"), *Name, Param), A.AtZero, B.AtZero);
				Float(FString::Printf(TEXT("%s.%s[1]"), *Name, Param), A.AtOne, B.AtOne);
			};
			Piecewise(TEXT("gain_LF"), N.GainLF, T.GainLF);
			Piecewise(TEXT("gain_HF"), N.GainHF, T.GainHF);
			Piecewise(TEXT("redness_HF"), N.RednessHF, T.RednessHF);
			Piecewise(TEXT("saturation_HF"), N.SaturationHF, T.SaturationHF);
			Piecewise(TEXT("yellowness_LF"), N.YellownessLF, T.YellownessLF);
			Float(Name + TEXT(".v_ui_chr_0"), N.VUiChr0, T.VUiChr0);
			Ranges(Name + TEXT(".LF"), N.LFRanges, T.LFRanges);
			Value(Name + TEXT(".HF.Num"), N.HFRanges.Num(), T.HFRanges.Num());
			for (const TPair<int32, FColorRanges>& Pair : T.HFRanges)
			{
				const FColorRanges* Found = N.HFRanges.Find(Pair.Key);
				Value(FString::Printf(TEXT("%s.HF[%d] exists"), *Name, Pair.Key), Found != nullptr, true);
				if (Found)
				{
					Ranges(FString::Printf(TEXT("%s.HF[%d]"), *Name, Pair.Key), *Found, Pair.Value);
				}
			}
		}
	}

	static uint32 BitsOf(float Value)
	{
		uint32 Bits = 0;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		return Bits;
	}

	void Mismatch(const FString& Message)
	{
		if (++NumMismatches <= 20)
		{
			Test.AddError(TEXT("Mismatch: ") + Message);
		}
	}

	FAutomationTestBase& Test;
	int64 NumCompared = 0;
	int64 NumMismatches = 0;
};

template <typename T>
bool IsInside(TArrayView64<const T> View, const TArray<uint8>& File)
{
	const uint8* Begin = reinterpret_cast<const uint8*>(View.GetData());
	return Begin >= File.GetData() && Begin + View.Num() * sizeof(T) <= File.GetData() + File.Num();
}

template <typename T>
bool IsAligned(TArrayView64<const T> View)
{
	return reinterpret_cast<UPTRINT>(View.GetData()) % alignof(T) == 0;
}

template <typename T>
bool SameBytes(TArrayView64<const T> A, TArrayView64<const T> B)
{
	return A.Num() == B.Num() && FMemory::Memcmp(A.GetData(), B.GetData(), static_cast<SIZE_T>(A.Num() * sizeof(T))) == 0;
}

/** The message of LoadModelData for a ts_params.json that ParseModelParams rejects with ParamsError. */
FString MakeParamsLoadError(const FString& ParamsError, const FString& ModelVersion)
{
	return FString::Printf(TEXT("Could not load the linear model parameters memory:ts_params.json: %s (model version %s, required %s)"), *ParamsError, *ModelVersion, RequiredModelVersion);
}

/** ParseModelParams of a text that must parse; Test gets an error otherwise. */
bool ParseExpectingSuccess(FAutomationTestBase& Test, const FString& Name, const FString& Text, FModelParams& OutParams)
{
	FString Error;
	const bool bParsed = ParseModelParams(Text, OutParams, Error);
	return Test.TestTrue(FString::Printf(TEXT("ParseModelParams parses %s: %s"), *Name, *Error), bParsed);
}

/** ParseNpy of Bytes against the reference outcome for the same bytes (Key): the same layout, or the same reason. */
void CompareParseNpy(FAutomationTestBase& Test, const FString& Key, const FString& Name, TConstArrayView<uint8> Bytes, bool bFlatten, int32& OutNumCompared)
{
	const FString Outcome = DescribeParseNpy(Bytes, bFlatten);
	const FTCHARToUTF8 Utf8(*Outcome);
	++OutNumCompared;
	if (!TestReferenceResult(Test, Key, Sha256Hex(Utf8.Get(), Utf8.Length())))
	{
		Test.AddError(FString::Printf(TEXT("ParseNpy %s: '%s' differs from the reference outcome (see the comment of %s in ReferenceResults.txt)"), *Name, *Outcome, *Key));
	}
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeModelDataBundledTest, "TextureSynthesis.Native.ModelData.Bundled", ModelDataTestPrivate::TestFlags)

bool FNativeModelDataBundledTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;
	FModelData Data;
	if (!LoadBundledModel(*this, Data))
	{
		return true;
	}
	const TSharedPtr<const IResourceSource> Source = GetBundledModelSource(*this);
	if (!Source.IsValid())
	{
		return true;
	}

	// Every parameter value and every array byte against the reference reading of the same files.
	int32 NumMatching = 0;
	int32 NumCompared = 0;
	auto Check = [this, &NumMatching, &NumCompared](const FString& Key, const FString& Actual)
	{
		++NumCompared;
		NumMatching += TestReferenceResult(*this, Key, Actual) ? 1 : 0;
	};
	{
		FResultDigest Digest;
		AddModelParams(Digest, Data.Params);
		Check(TEXT("ModelData.Bundled.Params"), Digest.Finish());
	}
	const FModelArrays& Arrays = Data.Arrays;
	Check(TEXT("ModelData.Bundled.NumCharacters"), FString::FromInt(Arrays.NumCharacters));
	Check(TEXT("ModelData.Bundled.Resolution"), FString::FromInt(Arrays.Resolution));
	Check(TEXT("ModelData.Bundled.ResolutionLF"), FString::FromInt(Arrays.ResolutionLF));
	Check(TEXT("ModelData.Bundled.NumV1Ranges"), FString::FromInt(Arrays.NumV1Ranges));
	auto CheckArray = [&Check](EModelFile File, const void* Values, int64 NumBytes)
	{
		FResultDigest Digest;
		Digest.AddBytes(Values, NumBytes);
		Check(FString::Printf(TEXT("ModelData.Bundled.%s"), GetModelFileName(File)), Digest.Finish());
	};
	CheckArray(EModelFile::AlbedoHF, Arrays.AlbedoHF.GetData(), Arrays.AlbedoHF.Num());
	CheckArray(EModelFile::AlbedoLF, Arrays.AlbedoLF.GetData(), Arrays.AlbedoLF.Num() * 2);
	CheckArray(EModelFile::AlbedoLFModel, Arrays.AlbedoLFModel.GetData(), Arrays.AlbedoLFModel.Num() * 4);
	CheckArray(EModelFile::YellowMask, Arrays.YellowMask.GetData(), Arrays.YellowMask.Num() * 4);
	CheckArray(EModelFile::V1Ranges, Arrays.V1Ranges.GetData(), Arrays.V1Ranges.Num() * 4);
	const float Mu[] = {Arrays.PcaMu.X, Arrays.PcaMu.Y, Arrays.PcaMu.Z};
	CheckArray(EModelFile::PcaMu, Mu, sizeof(Mu));
	CheckArray(EModelFile::PcaT, Arrays.PcaT, sizeof(Arrays.PcaT));
	CheckArray(EModelFile::PcaS, Arrays.PcaS, sizeof(Arrays.PcaS));

	TestTrue(TEXT("AlbedoHF is a view into albedo_HF_0.npy"), IsInside(Arrays.AlbedoHF, Data.Files[static_cast<int32>(EModelFile::AlbedoHF)]));
	TestTrue(TEXT("AlbedoLF is a view into albedo_LF_0.npy"), IsInside(Arrays.AlbedoLF, Data.Files[static_cast<int32>(EModelFile::AlbedoLF)]));
	TestTrue(TEXT("AlbedoLFModel is a view into albedo_LF_model.npy"), IsInside(Arrays.AlbedoLFModel, Data.Files[static_cast<int32>(EModelFile::AlbedoLFModel)]));
	TestTrue(TEXT("YellowMask is a view into yellow_mask.npy"), IsInside(Arrays.YellowMask, Data.Files[static_cast<int32>(EModelFile::YellowMask)]));
	TestTrue(TEXT("V1Ranges is a view into v1_ranges.npy"), IsInside(Arrays.V1Ranges, Data.Files[static_cast<int32>(EModelFile::V1Ranges)]));
	TestTrue(TEXT("The views are aligned"), IsAligned(Arrays.AlbedoLF) && IsAligned(Arrays.AlbedoLFModel) && IsAligned(Arrays.YellowMask) && IsAligned(Arrays.V1Ranges));

	int64 FileBytes = 0;
	for (const TArray<uint8>& File : Data.Files)
	{
		FileBytes += File.GetAllocatedSize();
	}
	TestEqual(TEXT("GetAllocatedSize is the size of the file buffers"), Data.GetAllocatedSize(), FileBytes);
	Check(TEXT("ModelData.Bundled.AllocatedSize"), FString::Printf(TEXT("%lld"), static_cast<int64>(Data.GetAllocatedSize())));
	FLinearModel Model;
	FString Error;
	const bool bInit = Model.Init(*Source, UE::TextureSynthesis::Tests::BundledLinearModelFolder, Error);
	TestTrue(FString::Printf(TEXT("FLinearModel::Init loads the bundled model: %s"), *Error), bInit);
	TestEqual(TEXT("GetAllocatedSize equals FLinearModel::GetAllocatedSize"), Data.GetAllocatedSize(), Model.GetAllocatedSize());

	// ParseModelParams alone gives the same values.
	FString ParamsText;
	const bool bParamsRead = ReadBundledParams(*Source, ParamsText, Error);
	TestTrue(FString::Printf(TEXT("ts_params.json reads: %s"), *Error), bParamsRead);
	FModelParams Parsed;
	if (ParseExpectingSuccess(*this, TEXT("the bundled ts_params.json"), ParamsText, Parsed))
	{
		FResultDigest Digest;
		AddModelParams(Digest, Parsed);
		Check(TEXT("ModelData.Bundled.Params"), Digest.Finish());
	}

	TestEqual(TEXT("Values equal to the reference results"), NumMatching, NumCompared);
	AddInfo(FString::Printf(TEXT("ModelData against the reference reading: %d values and digests compared (params twice), %d equal."), NumCompared, NumMatching));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeModelDataParamsVariantsTest, "TextureSynthesis.Native.ModelData.ParamsVariants", ModelDataTestPrivate::TestFlags)

bool FNativeModelDataParamsVariantsTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;
	const TSharedPtr<const IResourceSource> Source = UE::TextureSynthesis::Tests::GetDefaultModelSourceOrSkip(*this);
	if (!Source.IsValid())
	{
		return true;
	}
	FString Bundled;
	FString Error;
	const bool bParamsRead = ReadBundledParams(*Source, Bundled, Error);
	if (!TestTrue(FString::Printf(TEXT("ts_params.json reads: %s"), *Error), bParamsRead))
	{
		return true;
	}

	// Texts that the reference results accept, with number forms and layouts that a JSON reader may treat in its own way.
	const TArray<FParamsVariant> Variants = MakeParamsVariants(Bundled);
	int32 NumMatching = 0;
	for (int32 Index = 0; Index < Variants.Num(); ++Index)
	{
		const FParamsVariant& Variant = Variants[Index];
		if (!TestFalse(FString::Printf(TEXT("The variant '%s' applies to the bundled text"), Variant.Name), Variant.Text.IsEmpty()))
		{
			continue;
		}
		FModelParams Params;
		if (!ParseExpectingSuccess(*this, FString::Printf(TEXT("the variant '%s'"), Variant.Name), Variant.Text, Params))
		{
			continue;
		}
		FResultDigest Digest;
		AddModelParams(Digest, Params);
		NumMatching += TestReferenceResult(*this, FString::Printf(TEXT("ModelData.Variant.%d"), Index), Digest.Finish()) ? 1 : 0;
	}
	AddInfo(FString::Printf(TEXT("ModelData params variants: %d texts, %d parse to the reference values."), Variants.Num(), NumMatching));
	TestEqual(TEXT("Variants that parse to the reference values"), NumMatching, Variants.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeModelDataNpyTest, "TextureSynthesis.Native.ModelData.NpyFiles", ModelDataTestPrivate::TestFlags)

bool FNativeModelDataNpyTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;

	// StartRead gives what Read gives, with one call of the completion function that has returned once the request is
	// destroyed: the folder source on the I/O threads, the in-memory source by the default, the default TS config asset
	// with its decode task.
	{
		const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("TextureSynthesisStartRead"));
		IFileManager::Get().DeleteDirectory(*Folder, /*RequireExists*/ false, /*Tree*/ true);
		TArray<uint8> Data;
		Data.SetNumUninitialized(3 * 1024 * 1024 + 17);
		for (int32 Index = 0; Index < Data.Num(); ++Index)
		{
			Data[Index] = static_cast<uint8>(Index * 31 + (Index >> 11));
		}
		TestTrue(TEXT("The StartRead test files are written"), FFileHelper::SaveArrayToFile(Data, *(Folder / TEXT("data.bin")))
			&& FFileHelper::SaveArrayToFile(TArray<uint8>(), *(Folder / TEXT("empty.bin")))
			&& FFileHelper::SaveArrayToFile(Data, *(Folder / TEXT("sub/nested.bin"))));
		const TSharedRef<const IResourceSource> FolderSource = MakeFolderResourceSource(Folder);
		FMemoryResourceSource Memory;
		Memory.Files.Add(TEXT("data.bin"), Data);
		for (const TCHAR* Path : {TEXT("data.bin"), TEXT("empty.bin"), TEXT("sub/nested.bin"), TEXT("sub"), TEXT("missing.bin")})
		{
			TestStartReadMatchesRead(*this, *FolderSource, TEXT("the folder source"), Path);
			TestStartReadMatchesRead(*this, Memory, TEXT("the memory source"), Path);
		}
		IFileManager::Get().DeleteDirectory(*Folder, /*RequireExists*/ false, /*Tree*/ true);

		FString Error;
		const FString ModelFolder = TEXT("LinearModel/HT_F_512");
		const TSharedPtr<const IResourceSource> DefaultSource = GetDefaultResourceSource(Error);
		if (DefaultSource.IsValid() && DefaultSource->GetLocalFilePath(FString()).IsEmpty() && DefaultSource->Exists(CombineResourcePath(ModelFolder, ParamsFileName)))
		{
			for (const TCHAR* Name : {ParamsFileName, TEXT("albedo_LF_0.npy"), TEXT("albedo_LF_model.npy"), TEXT("skin_tones_pca_mu.npy"), TEXT("yellow_mask.npy"), TEXT("missing.npy")})
			{
				TestStartReadMatchesRead(*this, *DefaultSource, TEXT("the default TS config asset"), CombineResourcePath(ModelFolder, Name));
			}
		}
		else
		{
			AddInfo(TEXT("The default model source is not a TS config asset with the bundled model; its StartRead is not compared."));
		}
	}

	// The tiny model loads.
	{
		FMemoryResourceSource Source;
		MakeTinyModel(Source);
		FModelData Data;
		FString Error;
		const bool bLoaded = LoadModelData(Source, FString(), Data, Error);
		TestTrue(FString::Printf(TEXT("The tiny model loads: %s"), *Error), bLoaded);
		TestEqual(TEXT("The tiny model has two characters"), Data.Arrays.NumCharacters, 2);
		TestEqual(TEXT("The tiny model has resolution 4"), Data.Arrays.Resolution, 4);
		TestEqual(TEXT("The tiny model has LF resolution 2"), Data.Arrays.ResolutionLF, 2);
		TestEqual(TEXT("The tiny model has five v1 ranges"), Data.Arrays.NumV1Ranges, 5);
		TestEqual(TEXT("The tiny model's yellow mask is 12 values"), Data.Arrays.YellowMask.Num(), static_cast<int64>(12));

		FMemoryResourceSource Nested;
		for (const TPair<FString, TArray<uint8>>& File : Source.Files)
		{
			Nested.Files.Add(TEXT("LinearModel/Tiny/") + File.Key, File.Value);
		}
		FModelData NestedData;
		const bool bNested = LoadModelData(Nested, TEXT("LinearModel/Tiny"), NestedData, Error);
		TestTrue(FString::Printf(TEXT("LoadModelData reads under the model folder: %s"), *Error), bNested);
	}

	struct FLoadErrorCase
	{
		FString Name;
		FMemoryResourceSource Source;
		FString ExpectedError;
	};
	TArray<FLoadErrorCase> LoadErrorCases;
	{
		FLoadErrorCase& Case = LoadErrorCases.AddDefaulted_GetRef();
		Case.Name = TEXT("the tiny model without ts_params.json");
		MakeTinyModel(Case.Source, false);
		Case.ExpectedError = MakeParamsLoadError(TEXT("No file ts_params.json"), FString());
	}
	{
		FLoadErrorCase& Case = LoadErrorCases.AddDefaulted_GetRef();
		Case.Name = TEXT("a missing yellow_mask.npy");
		MakeTinyModel(Case.Source);
		Case.Source.Files.Remove(TEXT("yellow_mask.npy"));
		Case.ExpectedError = TEXT("Cannot read the linear model file memory:yellow_mask.npy: No file yellow_mask.npy");
	}
	const TArray<FNpyErrorCase> Cases = MakeNpyErrorCases();
	for (const FNpyErrorCase& NpyCase : Cases)
	{
		FLoadErrorCase& Case = LoadErrorCases.AddDefaulted_GetRef();
		Case.Name = FString::Printf(TEXT("%s in %s"), NpyCase.Name, NpyCase.File);
		MakeTinyModel(Case.Source);
		Case.Source.Files.Add(NpyCase.File, NpyCase.Bytes);
		Case.ExpectedError = NpyCase.ExpectedError;
	}
	for (const FLoadErrorCase& Case : LoadErrorCases)
	{
		FModelData Data;
		FString Error;
		const bool bLoaded = LoadModelData(Case.Source, FString(), Data, Error);
		TestFalse(FString::Printf(TEXT("LoadModelData rejects %s"), *Case.Name), bLoaded);
		TestEqual(FString::Printf(TEXT("The error of %s"), *Case.Name), Error, Case.ExpectedError);
	}

	// Layouts that are accepted: the same bytes in other shapes, uint8 declared as '<u1'.
	struct FAcceptedCase
	{
		const TCHAR* Name;
		const TCHAR* File;
		const TCHAR* Descr;
		const TCHAR* Shape;
	};
	const FAcceptedCase AcceptedCases[] = {
		{TEXT("HF data declared '<u1'"), TEXT("albedo_HF_0.npy"), TEXT("<u1"), TEXT("(2, 48)")},
		{TEXT("a yellow mask stored as an image"), TEXT("yellow_mask.npy"), TEXT("<f4"), TEXT("(2, 2, 3)")},
		{TEXT("a yellow mask stored as a column"), TEXT("yellow_mask.npy"), TEXT("<f4"), TEXT("(12, 1)")},
		{TEXT("a yellow mask stored as a row"), TEXT("yellow_mask.npy"), TEXT("<f4"), TEXT("(1, 12)")},
		{TEXT("mu as one dimension"), TEXT("skin_tones_pca_mu.npy"), TEXT("<f4"), TEXT("(3,)")},
		{TEXT("S as a column"), TEXT("skin_tones_pca_S.npy"), TEXT("<f4"), TEXT("(2, 1)")},
	};
	for (const FAcceptedCase& Case : AcceptedCases)
	{
		FMemoryResourceSource Source;
		MakeTinyModel(Source);
		const TArray<uint8>& Original = Source.Files[Case.File];
		const int32 DataOffset = 10 + (Original[8] | (Original[9] << 8));
		const TArray<uint8> Bytes(Original.GetData() + DataOffset, Original.Num() - DataOffset);
		Source.Files.Add(Case.File, MakeNpyFromData(Case.Descr, Case.Shape, Bytes));
		FModelData Data;
		FString Error;
		const bool bLoaded = LoadModelData(Source, FString(), Data, Error);
		TestTrue(FString::Printf(TEXT("LoadModelData accepts %s: %s"), Case.Name, *Error), bLoaded);
	}

	// The header grammar, quirks included, against the reference outcomes.
	const TArray<uint8> Ten = GetNpyGrammarData();
	const TConstArrayView<const TCHAR*> Headers = GetNpyGrammarHeaders();
	int32 NumNpyCompared = 0;
	for (int32 Index = 0; Index < Headers.Num(); ++Index)
	{
		const TArray<uint8> Bytes = MakeNpyWithHeader(Headers[Index], Ten);
		CompareParseNpy(*this, FString::Printf(TEXT("ModelData.ParseNpy.Header.%d.0"), Index), FString::Printf(TEXT("of \"%s\""), Headers[Index]), Bytes, false, NumNpyCompared);
		CompareParseNpy(*this, FString::Printf(TEXT("ModelData.ParseNpy.Header.%d.1"), Index), FString::Printf(TEXT("of \"%s\" (flattened)"), Headers[Index]), Bytes, true, NumNpyCompared);
	}
	for (int32 Index = 0; Index < Cases.Num(); ++Index)
	{
		const bool bFlatten = FCString::Strcmp(Cases[Index].File, TEXT("yellow_mask.npy")) == 0;
		CompareParseNpy(*this, FString::Printf(TEXT("ModelData.ParseNpy.Case.%d"), Index), Cases[Index].Name, Cases[Index].Bytes, bFlatten, NumNpyCompared);
	}
	AddInfo(FString::Printf(TEXT("ModelData NumPy: %d ParseNpy outcomes compared with the reference results."), NumNpyCompared));

	// NumPy type codes are case-sensitive (NumPy itself rejects '<F4'), unlike FString's operator==.
	const TArray<uint8> UpperCase = MakeNpy(TEXT("<F4"), TEXT("(5, 2)"), 5 * 2 * 4);
	FNpyArrayView UpperCaseView;
	FString UpperCaseError;
	TestFalse(TEXT("ParseNpy rejects the element type <F4"), ParseNpy(TArrayView64<const uint8>(UpperCase.GetData(), UpperCase.Num()), false, UpperCaseView, UpperCaseError));
	TestEqual(TEXT("The error of the element type <F4"), UpperCaseError, FString(TEXT("unsupported NumPy element type <F4")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeModelDataMisalignedTest, "TextureSynthesis.Native.ModelData.MisalignedData", ModelDataTestPrivate::TestFlags)

bool FNativeModelDataMisalignedTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;
	// Headers of a length that puts the array data at an odd offset (numpy pads to 64; these files do not).
	const TArray<float> V1 = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f};
	TArray<uint16> LFCodes;
	for (int32 Index = 0; Index < 24; ++Index)
	{
		LFCodes.Add(static_cast<uint16>(1000 * Index + 7));
	}
	const TArray<uint8> LFBytes(reinterpret_cast<const uint8*>(LFCodes.GetData()), LFCodes.Num() * sizeof(uint16));
	for (int32 Padding = 0; Padding < 4; ++Padding)
	{
		FMemoryResourceSource Source;
		MakeTinyModel(Source);
		const FString Spaces = FString::ChrN(Padding, TEXT(' '));
		Source.Files.Add(TEXT("v1_ranges.npy"), MakeNpyWithHeader(TEXT("{'descr': '<f4', 'fortran_order': False, 'shape': (5, 2), }") + Spaces, FloatBytes(V1)));
		Source.Files.Add(TEXT("albedo_LF_0.npy"), MakeNpyWithHeader(TEXT("{'descr': '<u2', 'fortran_order': False, 'shape': (2, 12)}") + Spaces, LFBytes));
		const int64 V1Offset = Source.Files[TEXT("v1_ranges.npy")].Num() - V1.Num() * 4;
		const int64 LFOffset = Source.Files[TEXT("albedo_LF_0.npy")].Num() - LFBytes.Num();

		FModelData Data;
		FString Error;
		const bool bLoaded = LoadModelData(Source, FString(), Data, Error);
		if (!TestTrue(FString::Printf(TEXT("Data at offsets %lld and %lld loads: %s"), V1Offset, LFOffset, *Error), bLoaded))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("V1Ranges at file offset %lld is aligned"), V1Offset), IsAligned(Data.Arrays.V1Ranges));
		TestTrue(FString::Printf(TEXT("AlbedoLF at file offset %lld is aligned"), LFOffset), IsAligned(Data.Arrays.AlbedoLF));
		TestTrue(FString::Printf(TEXT("V1Ranges at file offset %lld holds the file's values"), V1Offset), SameBytes(Data.Arrays.V1Ranges, TArrayView64<const float>(V1.GetData(), V1.Num())));
		TestTrue(FString::Printf(TEXT("AlbedoLF at file offset %lld holds the file's codes"), LFOffset), SameBytes(Data.Arrays.AlbedoLF, TArrayView64<const uint16>(LFCodes.GetData(), LFCodes.Num())));
		TestTrue(TEXT("The moved data stays in the file buffer"), IsInside(Data.Arrays.V1Ranges, Data.Files[static_cast<int32>(EModelFile::V1Ranges)])
			&& IsInside(Data.Arrays.AlbedoLF, Data.Files[static_cast<int32>(EModelFile::AlbedoLF)]));
		TestEqual(TEXT("Moving the data allocates nothing"), Data.Files[static_cast<int32>(EModelFile::V1Ranges)].Num(), Source.Files[TEXT("v1_ranges.npy")].Num());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeModelDataParamsErrorsTest, "TextureSynthesis.Native.ModelData.ParamsErrors", ModelDataTestPrivate::TestFlags)

bool FNativeModelDataParamsErrorsTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;
	const FString Tiny = MakeTinyParams();
	{
		FModelParams Params;
		if (ParseExpectingSuccess(*this, TEXT("the tiny ts_params.json"), Tiny, Params))
		{
			TestEqual(TEXT("Its version"), Params.ModelVersion, FString(TEXT("1.3-F")));
			TestEqual(TEXT("Its characters"), Params.Characters.Num(), 2);
			TestTrue(TEXT("Its v0 range holds the floats of the strings"), Params.V0RangeMin == -0.1f && Params.V0RangeMax == 0.2f);
			TestTrue(TEXT("Its HF ranges are keyed by resolution"), Params.Characters.Num() == 2 && Params.Characters[1].HFRanges.Contains(4));
			TestTrue(TEXT("Its LF range of map 1"), Params.Characters.Num() == 2 && Params.Characters[0].LFRanges.Maps[1].Min == FVector3f(-0.4f, -0.5f, -0.6f)
				&& Params.Characters[0].LFRanges.Maps[1].Max == FVector3f(0.4f, 0.5f, 0.6f));
		}
	}

	const FString Range6 = TEXT("[-0.1, -0.2, -0.3, 0.1, 0.2, 0.3]");
	auto V0Error = [](const TCHAR* Value)
	{
		return FString::Printf(TEXT("model.v0_range [\"-0.1\", \"%s\"] does not hold two finite numbers in the float range"), Value);
	};
	const FString Chr = TEXT("characters.chr_0001");
	struct FCase
	{
		FString Name;
		FString Text;
		FString ExpectedError;
	};
	TArray<FCase> Cases;
	Cases.Add({TEXT("a missing model"), ReplaceFirst(Tiny, TEXT("\"model\":"), TEXT("\"modelX\":")), TEXT("the document has no member \"model\"")});
	Cases.Add({TEXT("missing characters"), ReplaceFirst(Tiny, TEXT("\"characters\":"), TEXT("\"charactersX\":")), TEXT("the document has no member \"characters\"")});
	Cases.Add({TEXT("model as an array"), ReplaceFirst(Tiny, TEXT("\"model\": {"), TEXT("\"model\": [], \"unused\": {")), TEXT("model is not an object")});
	Cases.Add({TEXT("a missing model key"), ReplaceFirst(Tiny, TEXT("\"v_ui_axis_transform\": 0, "), TEXT("")), TEXT("model has no member \"v_ui_axis_transform\"")});
	// The app's reader (Python) compares keys with case; FJsonObject's map does not, so the reader checks the spelling.
	Cases.Add({TEXT("a model key in other letter cases"), ReplaceFirst(Tiny, TEXT("\"ts_version\":"), TEXT("\"TS_Version\":")), TEXT("model has no member \"ts_version\"")});
	Cases.Add({TEXT("a document key in other letter cases"), ReplaceFirst(Tiny, TEXT("\"model\":"), TEXT("\"Model\":")), TEXT("the document has no member \"model\"")});
	Cases.Add({TEXT("a character key in other letter cases"), ReplaceFirst(Tiny, TEXT("\"chr_0002\":"), TEXT("\"CHR_0002\":")), TEXT("characters has no member \"chr_0002\"")});
	Cases.Add({TEXT("a missing character key"), ReplaceFirst(Tiny, TEXT("\"v_ui_chr_0\": 0.25, "), TEXT("")), Chr + TEXT(" has no member \"v_ui_chr_0\"")});
	Cases.Add({TEXT("a missing LF range"), ReplaceFirst(Tiny, TEXT("\"LF\":"), TEXT("\"LFX\":")), Chr + TEXT(".colour_ranges has no member \"LF\"")});
	Cases.Add({TEXT("resolution_LF as a string"), ReplaceFirst(Tiny, TEXT("\"resolution_LF\": 2"), TEXT("\"resolution_LF\": \"2\"")), TEXT("model.resolution_LF is not a number")});
	Cases.Add({TEXT("ts_version as a number"), ReplaceFirst(Tiny, TEXT("\"ts_version\": \"1.3-F\""), TEXT("\"ts_version\": 13")), TEXT("model.ts_version is not a string")});
	Cases.Add({TEXT("v0_range as numbers"), ReplaceFirst(Tiny, TEXT("[\"-0.1\", \"0.2\"]"), TEXT("[-0.1, 0.2]")), TEXT("model.v0_range[0] is not a string")});
	Cases.Add({TEXT("v0_range with one string"), ReplaceFirst(Tiny, TEXT("[\"-0.1\", \"0.2\"]"), TEXT("[\"-0.1\"]")), TEXT("model.v0_range holds 1 values, at least 2 are needed")});
	for (const TCHAR* Value : {TEXT("0.2x"), TEXT(""), TEXT(" "), TEXT("1e60"), TEXT("-1e39"), TEXT("1e-45"), TEXT("nan"), TEXT("NAN"), TEXT("inf"), TEXT("-infinity"), TEXT("+-1"), TEXT("0x"), TEXT("0,2")})
	{
		Cases.Add({FString::Printf(TEXT("the v0_range string \"%s\""), Value), ReplaceFirst(Tiny, TEXT("\"0.2\""), *FString::Printf(TEXT("\"%s\""), Value)), V0Error(Value)});
	}
	Cases.Add({TEXT("gain_LF with one value"), ReplaceFirst(Tiny, TEXT("\"gain_LF\": [1.1, 0.1]"), TEXT("\"gain_LF\": [1.1]")), Chr + TEXT(".gain_LF holds 1 values, at least 2 are needed")});
	Cases.Add({TEXT("gain_LF as a number"), ReplaceFirst(Tiny, TEXT("\"gain_LF\": [1.1, 0.1]"), TEXT("\"gain_LF\": 1.1")), Chr + TEXT(".gain_LF is not an array")});
	Cases.Add({TEXT("v_ui_chr_0 as a string"), ReplaceFirst(Tiny, TEXT("\"v_ui_chr_0\": 0.25"), TEXT("\"v_ui_chr_0\": \"0.25\"")), Chr + TEXT(".v_ui_chr_0 is not a number")});
	Cases.Add({TEXT("a range value as null"), ReplaceFirst(Tiny, TEXT("[-0.1, -0.2,"), TEXT("[null, -0.2,")), Chr + TEXT(".colour_ranges.LF[0][0] is not a number")});
	Cases.Add({TEXT("LF ranges of three maps"), ReplaceFirst(Tiny, *(TEXT("\"LF\": [") + Range6 + TEXT(", ")), TEXT("\"LF\": [")), Chr + TEXT(".colour_ranges.LF holds 3 values instead of 4")});
	Cases.Add({TEXT("an LF range of five values"), ReplaceFirst(Tiny, TEXT("\"LF\": [[-0.1, -0.2, -0.3,"), TEXT("\"LF\": [[-0.1, -0.2,")), Chr + TEXT(".colour_ranges.LF[0] holds 5 values instead of 6")});
	Cases.Add({TEXT("an HF range of seven values"), ReplaceFirst(Tiny, TEXT("\"4\": [[-0.1,"), TEXT("\"4\": [[0, -0.1,")), Chr + TEXT(".colour_ranges.HF[\"4\"][0] holds 7 values instead of 6")});
	Cases.Add({TEXT("HF as an array"), ReplaceFirst(Tiny, TEXT("\"HF\": {\"4\": "), TEXT("\"HF\": [], \"HFX\": {\"4\": ")), Chr + TEXT(".colour_ranges.HF is not an object")});
	Cases.Add({TEXT("an HF key that is not a resolution"), ReplaceFirst(Tiny, TEXT("\"4\":"), TEXT("\"x4\":")), Chr + TEXT(".colour_ranges.HF[\"x4\"]: the key is not a resolution")});
	Cases.Add({TEXT("a missing chr_0002"), ReplaceFirst(Tiny, TEXT("\"chr_0002\""), TEXT("\"chr_0003\"")), TEXT("characters has no member \"chr_0002\"")});
	Cases.Add({TEXT("chr_0001 as a number"), ReplaceFirst(Tiny, TEXT("\"chr_0001\": {"), TEXT("\"chr_0001\": 1, \"unused\": {")), Chr + TEXT(" is not an object")});
	Cases.Add({TEXT("a version without a dash"), ReplaceFirst(Tiny, TEXT("\"1.3-F\""), TEXT("\"1.3\"")), TEXT("model.ts_version \"1.3\" is not \"1.3-<suffix>\"")});
	Cases.Add({TEXT("version 1.2-F"), ReplaceFirst(Tiny, TEXT("\"1.3-F\""), TEXT("\"1.2-F\"")), TEXT("model.ts_version \"1.2-F\" is not \"1.3-<suffix>\"")});
	Cases.Add({TEXT("version 1.30-F"), ReplaceFirst(Tiny, TEXT("\"1.3-F\""), TEXT("\"1.30-F\"")), TEXT("model.ts_version \"1.30-F\" is not \"1.3-<suffix>\"")});
	Cases.Add({TEXT("v_ui_axis_transform 4"), ReplaceFirst(Tiny, TEXT("\"v_ui_axis_transform\": 0"), TEXT("\"v_ui_axis_transform\": 4")), TEXT("model.v_ui_axis_transform is 4; it must be 0, 1, 2 or 3")});
	Cases.Add({TEXT("v_ui_axis_transform -1"), ReplaceFirst(Tiny, TEXT("\"v_ui_axis_transform\": 0"), TEXT("\"v_ui_axis_transform\": -1")), TEXT("model.v_ui_axis_transform is -1; it must be 0, 1, 2 or 3")});
	Cases.Add({TEXT("no albedo map"), ReplaceFirst(Tiny, TEXT("\"albedo\": 1"), TEXT("\"albedo\": 0")), TEXT("model.n_textures_of_type_per_chr declares 0 albedo maps; the neutral albedo needs at least one")});
	Cases.Add({TEXT("no albedo key"), ReplaceFirst(Tiny, TEXT("\"albedo\": 1, "), TEXT("")), TEXT("model.n_textures_of_type_per_chr declares 0 albedo maps; the neutral albedo needs at least one")});
	Cases.Add({TEXT("a texture count as a string"), ReplaceFirst(Tiny, TEXT("\"normal\": 0"), TEXT("\"normal\": \"0\"")), TEXT("model.n_textures_of_type_per_chr.normal is not a number")});
	Cases.Add({TEXT("a negative character count"), ReplaceFirst(Tiny, TEXT("\"n_characters\": 2"), TEXT("\"n_characters\": -2")), TEXT("model.n_characters is -2")});
	Cases.Add({TEXT("an integer out of the int32 range"), ReplaceFirst(Tiny, TEXT("\"resolution_LF\": 2"), TEXT("\"resolution_LF\": 4294967298")), TEXT("model.resolution_LF is outside the range of a 32-bit integer")});
	Cases.Add({TEXT("an integer out of the int64 range"), ReplaceFirst(Tiny, TEXT("\"resolution_LF\": 2"), TEXT("\"resolution_LF\": 9223372036854775808")), TEXT("model.resolution_LF is an integer outside the range of a 64-bit integer")});
	Cases.Add({TEXT("a number out of the double range"), ReplaceFirst(Tiny, TEXT("\"v_ui_chr_0\": 0.25"), TEXT("\"v_ui_chr_0\": 1e999")), Chr + TEXT(".v_ui_chr_0 is outside the range of a double or below the smallest normal double")});
	Cases.Add({TEXT("a subnormal double"), ReplaceFirst(Tiny, TEXT("\"v_ui_chr_0\": 0.25"), TEXT("\"v_ui_chr_0\": 1e-320")), Chr + TEXT(".v_ui_chr_0 is outside the range of a double or below the smallest normal double")});
	Cases.Add({TEXT("a double that underflows to zero"), ReplaceFirst(Tiny, TEXT("\"v_ui_chr_0\": 0.25"), TEXT("\"v_ui_chr_0\": 1e-400")), Chr + TEXT(".v_ui_chr_0 is outside the range of a double or below the smallest normal double")});
	Cases.Add({TEXT("v_ui_chr_0 out of the float range"), ReplaceFirst(Tiny, TEXT("\"v_ui_chr_0\": 0.25"), TEXT("\"v_ui_chr_0\": 1e39")), Chr + TEXT(".v_ui_chr_0 is outside the range of a float")});
	Cases.Add({TEXT("a gain out of the float range"), ReplaceFirst(Tiny, TEXT("\"gain_HF\": [1.1, 0.9]"), TEXT("\"gain_HF\": [1.1, -3.5e38]")), Chr + TEXT(".gain_HF[1] is outside the range of a float")});
	Cases.Add({TEXT("v_ui_chr_0 above the float rounding boundary"), ReplaceFirst(Tiny, TEXT("\"v_ui_chr_0\": 0.25"), TEXT("\"v_ui_chr_0\": 3.4028236e38")), Chr + TEXT(".v_ui_chr_0 is outside the range of a float")});
	Cases.Add({TEXT("a range value out of the float range"), ReplaceFirst(Tiny, TEXT("[-0.1, -0.2,"), TEXT("[-1e300, -0.2,")), Chr + TEXT(".colour_ranges.LF[0][0] is outside the range of a float")});
	Cases.Add({TEXT("a JSON array"), TEXT("[1, 2]"), TEXT("the document is not an object")});

	int32 NumRejected = 0;
	for (const FCase& Case : Cases)
	{
		if (!TestFalse(FString::Printf(TEXT("The case '%s' applies to the tiny text"), *Case.Name), Case.Text.IsEmpty()))
		{
			continue;
		}
		FModelParams Params;
		FString Error;
		const bool bParsed = ParseModelParams(Case.Text, Params, Error);
		TestFalse(FString::Printf(TEXT("ParseModelParams rejects %s"), *Case.Name), bParsed);
		TestEqual(FString::Printf(TEXT("The error of %s"), *Case.Name), Error, Case.ExpectedError);

		FMemoryResourceSource Source;
		MakeTinyModel(Source, false);
		SetText(Source, ParamsFileName, Case.Text);
		FModelData Data;
		FString LoadError;
		const bool bLoaded = LoadModelData(Source, FString(), Data, LoadError);
		TestFalse(FString::Printf(TEXT("LoadModelData rejects %s"), *Case.Name), bLoaded);
		TestEqual(FString::Printf(TEXT("The load error of %s"), *Case.Name), LoadError, MakeParamsLoadError(Case.ExpectedError, Params.ModelVersion));
		NumRejected += !bParsed && !bLoaded;
	}

	// Texts that are not JSON: the message is the JSON reader's own, after a fixed prefix.
	for (const FString& Text : {Tiny.Left(Tiny.Len() / 2), FString()})
	{
		FModelParams Params;
		FString Error;
		const bool bParsed = ParseModelParams(Text, Params, Error);
		TSharedPtr<FJsonValue> Root;
		const TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(Text);
		const bool bReaderParsed = FJsonSerializer::Deserialize(JsonReader, Root, FJsonSerializer::EFlags::StoreNumbersAsStrings) && Root.IsValid();
		const FString ReaderMessage = JsonReader->GetErrorMessage();
		TestFalse(FString::Printf(TEXT("ParseModelParams rejects %d characters of malformed JSON"), Text.Len()), bParsed);
		TestFalse(FString::Printf(TEXT("The JSON reader rejects %d characters of malformed JSON with a message"), Text.Len()), bReaderParsed || ReaderMessage.IsEmpty());
		TestEqual(FString::Printf(TEXT("The error of %d characters of malformed JSON"), Text.Len()), Error, TEXT("invalid JSON: ") + ReaderMessage);
		NumRejected += !bParsed;
	}

	// The shortest text of the largest float, above FLT_MAX as a double, rounds to FLT_MAX and loads, as in a v0_range string.
	for (const TCHAR* Literal : {TEXT("3.4028235e38"), TEXT("-3.4028235e38")})
	{
		FModelParams Params;
		const FString Text = ReplaceFirst(Tiny, TEXT("\"v_ui_chr_0\": 0.25"), *FString::Printf(TEXT("\"v_ui_chr_0\": %s"), Literal));
		if (ParseExpectingSuccess(*this, FString::Printf(TEXT("v_ui_chr_0 %s"), Literal), Text, Params))
		{
			const float Expected = Literal[0] == TEXT('-') ? -TNumericLimits<float>::Max() : TNumericLimits<float>::Max();
			TestTrue(FString::Printf(TEXT("v_ui_chr_0 %s is the largest float"), Literal), Params.Characters.Num() == 2 && Params.Characters[0].VUiChr0 == Expected);
		}
	}

	// Checks that need the arrays.
	struct FLoadCase
	{
		const TCHAR* Name;
		FString Text;
		FString ExpectedError;
	};
	TArray<FLoadCase> LoadCases;
	LoadCases.Add({TEXT("resolution_LF 4 for LF arrays of 2 x 2"), ReplaceFirst(Tiny, TEXT("\"resolution_LF\": 2"), TEXT("\"resolution_LF\": 4")),
		MakeParamsLoadError(TEXT("model.resolution_LF 4 does not match the LF arrays of 2 x 2"), TEXT("1.3-F"))});
	LoadCases.Add({TEXT("no HF range for resolution 4 in chr_0001"), ReplaceFirst(Tiny, TEXT("\"4\":"), TEXT("\"8\":")),
		MakeParamsLoadError(TEXT("characters.chr_0001.colour_ranges.HF has no entry \"4\" for the model resolution"), TEXT("1.3-F"))});
	{
		FString Three = ReplaceFirst(Tiny, TEXT("\"n_characters\": 2"), TEXT("\"n_characters\": 3"));
		const int32 Start = Three.Find(TEXT("\"chr_0002\": "));
		Three = Three.Left(Three.Len() - 2) + TEXT(", \"chr_0003\": ") + Three.Mid(Start + 12, Three.Len() - 2 - (Start + 12)) + TEXT("}}");
		LoadCases.Add({TEXT("three characters in ts_params.json, two in the arrays"), Three, TEXT("ts_params.json lists 3 characters, the model arrays hold 2")});
	}
	LoadCases.Add({TEXT("one character in ts_params.json, two in the arrays"), ReplaceFirst(Tiny, TEXT("\"n_characters\": 2"), TEXT("\"n_characters\": 1")),
		TEXT("ts_params.json lists 1 characters, the model arrays hold 2")});
	for (const FLoadCase& Case : LoadCases)
	{
		FModelParams Params;
		ParseExpectingSuccess(*this, FString::Printf(TEXT("%s alone"), Case.Name), Case.Text, Params);
		FMemoryResourceSource Source;
		MakeTinyModel(Source, false);
		SetText(Source, ParamsFileName, Case.Text);
		FModelData Data;
		FString Error;
		const bool bLoaded = LoadModelData(Source, FString(), Data, Error);
		TestFalse(FString::Printf(TEXT("LoadModelData rejects %s"), Case.Name), bLoaded);
		TestEqual(FString::Printf(TEXT("The error of %s"), Case.Name), Error, Case.ExpectedError);
		NumRejected += !bLoaded;
	}
	AddInfo(FString::Printf(TEXT("ModelData params errors: %d of %d malformed texts rejected."), NumRejected, Cases.Num() + 2 + LoadCases.Num()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeModelDataParamsFormsTest, "TextureSynthesis.Native.ModelData.ParamsForms", ModelDataTestPrivate::TestFlags)

/** Layouts, number forms and byte encodings of ts_params.json that parse, and the values they give. */
bool FNativeModelDataParamsFormsTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;
	const FString Tiny = MakeTinyParams();
	FModelParams Expected;
	if (!ParseExpectingSuccess(*this, TEXT("the tiny text"), Tiny, Expected))
	{
		return true;
	}

	// Texts with the values of the tiny text.
	struct FCase
	{
		const TCHAR* Name;
		FString Text;
	};
	TArray<FCase> SameValues;
	SameValues.Add({TEXT("white space of every kind"), Tiny.Replace(TEXT(", "), TEXT(" ,\r\n\t")).Replace(TEXT(": "), TEXT("\t:\n ")) + TEXT(" \r\n")});
	SameValues.Add({TEXT("no white space"), Tiny.Replace(TEXT(" "), TEXT(""))});
	SameValues.Add({TEXT("an unknown texture type after albedo"), ReplaceFirst(Tiny, TEXT("\"albedo\": 1"), TEXT("\"albedo\": 1, \"zzz\": 3"))});
	SameValues.Add({TEXT("extra values of every type"), ReplaceFirst(Tiny, TEXT("\"model\": {"), TEXT("\"extra\": [true, false, null, {}, [], \"\", -12.5e-3, {\"a\": [[]]}], \"model\": {"))});
	SameValues.Add({TEXT("escapes in an extra string"), ReplaceFirst(Tiny, TEXT("\"model\": {"), TEXT("\"extra\": \"\\\"\\\\\\/\\b\\f\\n\\r\\t\\ud83d\\ude00\", \"model\": {"))});
	SameValues.Add({TEXT("an escaped version"), ReplaceFirst(Tiny, TEXT("\"1.3-F\""), TEXT("\"1.3-\\u0046\""))});
	SameValues.Add({TEXT("v0_range strings with white space and a sign"), ReplaceFirst(Tiny, TEXT("[\"-0.1\", \"0.2\"]"), TEXT("[\" \\t-0.1\", \"+0.2\"]"))});
	SameValues.Add({TEXT("v0_range strings in hexadecimal"), ReplaceFirst(Tiny, TEXT("[\"-0.1\", \"0.2\"]"), TEXT("[\"-0x1.99999ap-4\", \"0X1.99999Ap-3\"]"))});
	SameValues.Add({TEXT("v0_range strings with long mantissas"), ReplaceFirst(Tiny, TEXT("[\"-0.1\", \"0.2\"]"), TEXT("[\"-0.10000000000000000000000001\", \"0.2000000000000000000000000001\"]"))});
	SameValues.Add({TEXT("HF keys 04 and 4"), ReplaceFirst(Tiny, TEXT("\"HF\": {"), TEXT("\"HF\": {\"04\": [[0, 0, 0, 1, 1, 1], [0, 0, 0, 2, 2, 2], [0, 0, 0, 3, 3, 3], [0, 0, 0, 4, 4, 4]], "))});
	SameValues.Add({TEXT("HF key + 4"), ReplaceFirst(Tiny, TEXT("\"4\":"), TEXT("\" +4\":"))});
	const FTCHARToUTF8 TinyUtf8(*Tiny);
	const TArray<uint8> TinyBytes(reinterpret_cast<const uint8*>(TinyUtf8.Get()), TinyUtf8.Length());
	TArray<TPair<const TCHAR*, TArray<uint8>>> SameBytesCases;
	{
		TArray<uint8> Bytes = {0xef, 0xbb, 0xbf};
		Bytes.Append(TinyBytes);
		SameBytesCases.Add({TEXT("UTF-8 with a byte order mark"), Bytes});
	}
	for (const bool bLittleEndian : {true, false})
	{
		TArray<uint8> Bytes = bLittleEndian ? TArray<uint8>({0xff, 0xfe}) : TArray<uint8>({0xfe, 0xff});
		for (const uint8 Byte : TinyBytes)
		{
			Bytes.Add(bLittleEndian ? Byte : 0);
			Bytes.Add(bLittleEndian ? 0 : Byte);
		}
		SameBytesCases.Add({bLittleEndian ? TEXT("UTF-16 little endian") : TEXT("UTF-16 big endian"), Bytes});
	}
	SameBytesCases.Add({TEXT("plain UTF-8"), TinyBytes});

	int32 NumSame = 0;
	auto ExpectSameValues = [this, &Expected, &NumSame](const FString& Name, bool bParsed, const FString& Error, const FModelParams& Params)
	{
		if (!TestTrue(FString::Printf(TEXT("%s parses: %s"), *Name, *Error), bParsed))
		{
			return;
		}
		FBitCompare Compare(*this);
		Compare.Params(Params, Expected);
		NumSame += TestEqual(FString::Printf(TEXT("%s: values that differ from the tiny text"), *Name), Compare.NumMismatches, static_cast<int64>(0)) ? 1 : 0;
	};
	for (const FCase& Case : SameValues)
	{
		if (!TestFalse(FString::Printf(TEXT("The case '%s' applies"), Case.Name), Case.Text.IsEmpty()))
		{
			continue;
		}
		FModelParams Params;
		FString Error;
		const bool bParsed = ParseModelParams(Case.Text, Params, Error);
		ExpectSameValues(Case.Name, bParsed, Error, Params);
	}
	for (const TPair<const TCHAR*, TArray<uint8>>& Case : SameBytesCases)
	{
		FModelParams Params;
		FString Error;
		const bool bParsed = ParseModelParamsFile(Case.Value, Params, Error);
		ExpectSameValues(Case.Key, bParsed, Error, Params);
	}
	TestEqual(TEXT("Forms with the values of the tiny text"), NumSame, SameValues.Num() + SameBytesCases.Num());

	// Number forms with known values: integer and exponent literals, negative zero (only a literal with a fraction keeps
	// its sign), a subnormal float, a truncated count.
	const FString Numbers = ReplaceFirst(ReplaceFirst(ReplaceFirst(ReplaceFirst(ReplaceFirst(Tiny, TEXT("[1.1, 0.1]"), TEXT("[1E+0, -0]")), TEXT("[1.1, 0.9]"), TEXT("[0e0, 1.5E-3]")),
		TEXT("[1.2, 0.4]"), TEXT("[-0.0, 0.4]")), TEXT("\"v_ui_chr_0\": 0.25"), TEXT("\"v_ui_chr_0\": 1e-40")), TEXT("\"n_characters\": 2"), TEXT("\"n_characters\": 2.75"));
	FModelParams Params;
	if (ParseExpectingSuccess(*this, TEXT("the number forms"), Numbers, Params) && TestEqual(TEXT("The number forms give two characters"), Params.Characters.Num(), 2))
	{
		FBitCompare Compare(*this);
		Compare.Float(TEXT("gain_LF[0] 1E+0"), Params.Characters[0].GainLF.AtZero, 1.0f);
		Compare.Float(TEXT("gain_LF[1] -0 (an integer literal)"), Params.Characters[0].GainLF.AtOne, 0.0f);
		Compare.Float(TEXT("saturation_HF[0] -0.0"), Params.Characters[0].SaturationHF.AtZero, -0.0f);
		Compare.Float(TEXT("gain_HF[0] 0e0"), Params.Characters[0].GainHF.AtZero, 0.0f);
		Compare.Float(TEXT("gain_HF[1] 1.5E-3"), Params.Characters[0].GainHF.AtOne, static_cast<float>(1.5e-3));
		Compare.Float(TEXT("v_ui_chr_0 1e-40 (a subnormal float)"), Params.Characters[0].VUiChr0, static_cast<float>(1e-40));
		Compare.Value(TEXT("n_characters 2.75"), Params.NumCharacters, 2);
		TestEqual(TEXT("Number forms that differ from their values"), Compare.NumMismatches, static_cast<int64>(0));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeModelDataNonFiniteTest, "TextureSynthesis.Native.ModelData.NonFiniteArrays", ModelDataTestPrivate::TestFlags)

/** A NaN or an infinity in any float array of the model fails the load with a message that names the file. */
bool FNativeModelDataNonFiniteTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;
	struct FFloatFile
	{
		const TCHAR* File;
		const TCHAR* Shape;
		int32 NumValues;
	};
	const FFloatFile Files[] = {
		{TEXT("albedo_LF_model.npy"), TEXT("(3, 12)"), 36},
		{TEXT("skin_tones_pca_mu.npy"), TEXT("(3, 1)"), 3},
		{TEXT("skin_tones_pca_S.npy"), TEXT("(2,)"), 2},
		{TEXT("skin_tones_pca_T.npy"), TEXT("(3, 2)"), 6},
		{TEXT("v1_ranges.npy"), TEXT("(5, 2)"), 10},
		{TEXT("yellow_mask.npy"), TEXT("(12,)"), 12},
	};
	const float NonFinite[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
	int32 NumRejected = 0;
	for (const FFloatFile& File : Files)
	{
		for (const float Value : NonFinite)
		{
			TArray<float> Values;
			Values.Init(0.5f, File.NumValues);
			Values.Last() = Value;
			FMemoryResourceSource Source;
			MakeTinyModel(Source);
			Source.Files.Add(File.File, MakeNpyFromData(TEXT("<f4"), File.Shape, FloatBytes(Values)));
			FModelData Data;
			FString Error;
			const bool bLoaded = LoadModelData(Source, FString(), Data, Error);
			const FString Name = FString::Printf(TEXT("%s holding %f"), File.File, Value);
			TestFalse(FString::Printf(TEXT("LoadModelData rejects %s"), *Name), bLoaded);
			TestEqual(FString::Printf(TEXT("The error of %s"), *Name), Error, FString::Printf(TEXT("Invalid linear model: %s holds a value that is not finite"), File.File));
			FLinearModel Model;
			FString InitError;
			const bool bInit = Model.Init(Source, FString(), InitError);
			TestFalse(FString::Printf(TEXT("FLinearModel::Init rejects %s"), *Name), bInit);
			TestFalse(FString::Printf(TEXT("The model stays invalid after %s"), *Name), Model.IsValid());
			TestEqual(FString::Printf(TEXT("The Init error of %s"), *Name), InitError, Error);
			NumRejected += !bLoaded && !bInit;
		}
	}
	TestEqual(TEXT("Models with a non-finite value that are rejected"), NumRejected, static_cast<int32>(UE_ARRAY_COUNT(Files) * UE_ARRAY_COUNT(NonFinite)));
	return true;
}

namespace ModelDataTestPrivate
{
/**
 * Sets the numeric locale of the calling thread only, and gives the thread its locale back in Restore or when it goes:
 * uselocale on POSIX, a per-thread locale (_configthreadlocale) on Windows.
 */
class FScopedThreadNumericLocale
{
public:
	FScopedThreadNumericLocale() = default;
	UE_NONCOPYABLE(FScopedThreadNumericLocale);

	~FScopedThreadNumericLocale()
	{
		Restore();
	}

	/** False when the locale Name is not installed; the thread's locale is then unchanged. */
	bool Apply(const char* Name)
	{
#if PLATFORM_WINDOWS
		if (PreviousMode == -1)
		{
			PreviousMode = _configthreadlocale(_ENABLE_PER_THREAD_LOCALE);
			const char* const Current = setlocale(LC_NUMERIC, nullptr);
			PreviousName = Current ? Current : "C";
		}
		return setlocale(LC_NUMERIC, Name) != nullptr;
#else
		const locale_t Created = newlocale(LC_NUMERIC_MASK, Name, static_cast<locale_t>(0));
		if (!Created)
		{
			return false;
		}
		const locale_t Replaced = uselocale(Created);
		if (Applied)
		{
			freelocale(Applied);
		}
		else
		{
			Previous = Replaced;
		}
		Applied = Created;
		return true;
#endif
	}

	void Restore()
	{
#if PLATFORM_WINDOWS
		if (PreviousMode != -1)
		{
			setlocale(LC_NUMERIC, PreviousName.c_str());
			_configthreadlocale(PreviousMode);
			PreviousMode = -1;
		}
#else
		if (Applied)
		{
			uselocale(Previous);
			freelocale(Applied);
			Applied = static_cast<locale_t>(0);
		}
#endif
	}

private:
#if PLATFORM_WINDOWS
	int PreviousMode = -1;
	std::string PreviousName;
#else
	locale_t Previous = static_cast<locale_t>(0);
	locale_t Applied = static_cast<locale_t>(0);
#endif
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeModelDataLocaleTest, "TextureSynthesis.Native.ModelData.LocaleIndependence", ModelDataTestPrivate::TestFlags)

/**
 * ParseModelParams under a C locale whose decimal point is a comma gives the bits of the "C" locale. Skips when no such
 * locale is installed.
 */
bool FNativeModelDataLocaleTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;
	const FString Text = ReplaceFirst(MakeTinyParams(), TEXT("[\"-0.1\", \"0.2\"]"), TEXT("[\"-0.1\", \"0x1.8p-1\"]"));
	FModelParams Expected;
	if (!ParseExpectingSuccess(*this, TEXT("the tiny text in the current locale"), Text, Expected))
	{
		return true;
	}

	// The locale is changed for this thread only: setlocale would change it for every thread of the editor meanwhile.
	FScopedThreadNumericLocale Locale;
	const char* const CommaLocales[] = {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "fr_FR.utf8", "German_Germany.1252", "de-DE"};
	const char* Applied = nullptr;
	for (const char* Name : CommaLocales)
	{
		if (Locale.Apply(Name) && std::localeconv()->decimal_point[0] == ',')
		{
			Applied = Name;
			break;
		}
	}
	if (!Applied)
	{
		AddInfo(TEXT("No locale with a comma as the decimal point is installed; skipping."));
		return true;
	}
	FModelParams Params;
	FString Error;
	const bool bParsed = ParseModelParams(Text, Params, Error);
	Locale.Restore();

	const FString LocaleName(StringCast<TCHAR>(Applied).Get());
	TestTrue(FString::Printf(TEXT("ParseModelParams parses under the locale %s: %s"), *LocaleName, *Error), bParsed);
	FBitCompare Compare(*this);
	Compare.Params(Params, Expected);
	TestEqual(FString::Printf(TEXT("Values under the locale %s that differ from the current locale's"), *LocaleName), Compare.NumMismatches, static_cast<int64>(0));
	return true;
}

/**
 * Times FLinearModel::Init and LoadModelData on the two ways the model reaches them: the default TS config asset and the
 * plugin's loose Resources folder, the median of NumWarmInits after a first load, with the split of LoadModelData
 * (FModelLoadTimings) in the TSPERF_INIT line. Fails when a load fails or when the median Init time exceeds InitBudgetMs
 * (or -TSPerfInitBudgetMs=<n>). Runs only when IsPerfRequested.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisPerfModelInitTest, "TextureSynthesis.Perf.ModelInit", ModelDataTestPrivate::PerfTestFlags)

bool FTextureSynthesisPerfModelInitTest::RunTest(const FString& Parameters)
{
	using namespace ModelDataTestPrivate;
	if (!IsPerfRequested())
	{
		AddInfo(PerfSkippedMessage);
		return true;
	}
	const FString ModelFolder = UE::TextureSynthesis::Tests::BundledLinearModelFolder;
	double BudgetMs = InitBudgetMs;
	FParse::Value(FCommandLine::Get(), TEXT("TSPerfInitBudgetMs="), BudgetMs);

	struct FPath
	{
		FString Name;
		TSharedPtr<const IResourceSource> Source;
	};
	TArray<FPath> Paths;
	const TSharedPtr<const IResourceSource> AssetSource = UE::TextureSynthesis::Tests::GetDefaultModelSourceOrSkip(*this);
	if (!AssetSource.IsValid())
	{
		return true;
	}
	const FString Exported = UE::TextureSynthesis::Tests::ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	Paths.Add({TEXT("config asset"), AssetSource});
	Paths.Add({TEXT("exported folder"), MakeFolderResourceSource(Exported)});

	for (const FPath& Path : Paths)
	{
		const IResourceSource& Source = *Path.Source;
		auto TimeInit = [this, &Source, &ModelFolder, &Path]()
		{
			const uint64 UsedBefore = FPlatformMemory::GetStats().UsedPhysical;
			const double Start = FPlatformTime::Seconds();
			FLinearModel Model;
			FString InitError;
			const bool bInit = Model.Init(Source, ModelFolder, InitError);
			const double Seconds = FPlatformTime::Seconds() - Start;
			TestTrue(FString::Printf(TEXT("FLinearModel::Init loads the model of the %s: %s"), *Path.Name, *InitError), bInit);
			const double RetainedMiB = (static_cast<double>(FPlatformMemory::GetStats().UsedPhysical) - static_cast<double>(UsedBefore)) / (1024.0 * 1024.0);
			return TPair<double, double>(Seconds * 1000.0, RetainedMiB);
		};
		// The split of each LoadModelData call (FModelLoadTimings), so that a change of the Init time names its phase.
		TArray<FModelLoadTimings> Splits;
		auto TimeLoad = [this, &Source, &ModelFolder, &Path, &Splits]()
		{
			const double Start = FPlatformTime::Seconds();
			FModelData Data;
			FString LoadError;
			FModelLoadTimings Timings;
			const bool bLoaded = LoadModelData(Source, ModelFolder, Data, LoadError, &Timings);
			const double Seconds = FPlatformTime::Seconds() - Start;
			TestTrue(FString::Printf(TEXT("LoadModelData loads the model of the %s: %s"), *Path.Name, *LoadError), bLoaded);
			Splits.Add(Timings);
			return Seconds * 1000.0;
		};

		const TPair<double, double> First = TimeInit();
		TArray<double> InitMs;
		TArray<double> LoadMs;
		for (int32 Run = 0; Run < NumWarmInits; ++Run)
		{
			InitMs.Add(TimeInit().Key);
			LoadMs.Add(TimeLoad());
		}
		const auto MedianOf = [&Splits](double FModelLoadTimings::* Member)
		{
			TArray<double> Values;
			for (const FModelLoadTimings& Split : Splits)
			{
				Values.Add(Split.*Member);
			}
			return Median(Values);
		};
		const double MedianInitMs = Median(InitMs);
		AddInfo(FString::Printf(TEXT("TSPERF_INIT,%s,first %.2f ms (%.1f MiB retained while loaded),Init median %.2f ms,LoadModelData median %.2f ms,")
			TEXT("params read %.2f ms,params parse %.2f ms (task),start reads %.2f ms,HF read %.2f ms,other reads %.2f ms (async),npy parse %.3f ms,wait %.2f ms,checks %.2f ms"),
			*Path.Name, First.Key, First.Value, MedianInitMs, Median(LoadMs),
			MedianOf(&FModelLoadTimings::ParamsReadMs), MedianOf(&FModelLoadTimings::ParamsParseMs), MedianOf(&FModelLoadTimings::StartReadsMs),
			MedianOf(&FModelLoadTimings::HFReadMs), MedianOf(&FModelLoadTimings::OtherReadsMs), MedianOf(&FModelLoadTimings::NpyParseMs),
			MedianOf(&FModelLoadTimings::WaitMs), MedianOf(&FModelLoadTimings::CheckMs)));
		TestTrue(FString::Printf(TEXT("The median Init time of the %s, %.2f ms, is within the budget of %.0f ms"), *Path.Name, MedianInitMs, BudgetMs), MedianInitMs <= BudgetMs);
	}
	return true;
}
}

#endif
