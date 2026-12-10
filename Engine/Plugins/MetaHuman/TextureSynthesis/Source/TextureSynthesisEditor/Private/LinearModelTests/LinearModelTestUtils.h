// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "LinearModel/LinearModelTypes.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "ResourceSource.h"
#include "Templates/SharedPointer.h"

namespace UE::TextureSynthesis::LinearModel
{
struct FAlbedoRequest;
}

namespace UE::TextureSynthesis::LinearModel::Tests
{
class FResultDigest;

/** Files in memory, keyed by their relative path. */
class FMemoryResourceSource final : public IResourceSource
{
public:
	TMap<FString, TArray<uint8>> Files;

	virtual bool Exists(const FString& RelativePath) const override;
	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override;
	virtual FString GetDescription() const override;
	virtual FString DescribeFile(const FString& RelativePath) const override;
};

/** A source whose ts_params.json reads as ParamsJson, when it is set; every other file comes from Inner. */
TSharedRef<const IResourceSource> MakeParamsOverrideSource(TSharedRef<const IResourceSource> Inner, const FString* ParamsJson);

/** A version 1.0 NumPy file whose header is HeaderText as given, followed by Data. */
TArray<uint8> MakeNpyWithHeader(const FString& HeaderText, TConstArrayView<uint8> Data);

/** The header dictionary padded to a multiple of 64 bytes, as numpy writes it, then Data. */
TArray<uint8> MakeNpyFromData(const FString& Descr, const FString& Shape, TConstArrayView<uint8> Data, bool bFortranOrder = false);

/** As MakeNpyFromData with NumDataBytes zero bytes. */
TArray<uint8> MakeNpy(const FString& Descr, const FString& Shape, int32 NumDataBytes, bool bFortranOrder = false);

TArray<uint8> FloatBytes(TConstArrayView<float> Values);

/** Text with its first occurrence of From replaced; an empty result when From does not occur, so that a stale case fails. */
FString ReplaceFirst(const FString& Text, const TCHAR* From, const TCHAR* To);

/** Sets the file Path of Source to the UTF-8 bytes of Text. */
void SetText(FMemoryResourceSource& Source, const FString& Path, const FString& Text);

/** ts_params.json of the tiny model: two characters, resolution_LF 2, HF ranges for resolution 4, v0_range ["-0.1", "0.2"]. */
FString MakeTinyParams();

/** The tiny model: 2 characters, HF 4 x 4, LF 2 x 2, five v1 ranges, all array values zero; ts_params.json when bWithParams. */
void MakeTinyModel(FMemoryResourceSource& Source, bool bWithParams = true);

/** Compares a digest with the reference result Key and logs how many bytes it covers. */
void ReportDigest(FAutomationTestBase& Test, const FString& Key, const FString& What, const FResultDigest& Digest);

/** The median; 0 for no values. */
double Median(TArray<double> Values);

/**
 * True when the command line names the perf tests (TextureSynthesis.Perf or TextureSynthesis.LinearModel.Perf in the
 * -ExecCmds filter), holds -TSPerf, or TextureSynthesis.LinearModelPerf is 1. The perf tests skip otherwise, so that a
 * broader filter such as TextureSynthesis does not time them.
 */
bool IsPerfRequested();

/** The message of a perf test that skips because IsPerfRequested is false. */
inline constexpr const TCHAR* PerfSkippedMessage = TEXT("The perf tests run only when the filter names TextureSynthesis.Perf or TextureSynthesis.LinearModel.Perf, ")
	TEXT("with -TSPerf or with TextureSynthesis.LinearModelPerf 1; skipping.");

/** The bundled model's character count, texture size and the v_ui cases per character of the synthesis tests. */
inline constexpr int32 BundledNumCharacters = 153;
inline constexpr int32 BundledTextureSize = 512;
inline constexpr int32 VUiCasesPerCharacter = 8;

/** The variations of the synthetic model that the tests need. The defaults give a model that Init accepts. */
struct FSyntheticOptions
{
	FString Version = TEXT("1.3-T");
	int32 NumCharactersInParams = 2;
	int32 NumCharacterEntries = 2;
	int32 ResolutionLF = 2;
	int32 NumAlbedoMaps = 1;
	int32 AxisTransform = 0;
	FString HFRangeKey = TEXT("4");
	/** When set, the whole text of ts_params.json. */
	FString ParamsText;
};

/**
 * A complete model in memory: 2 characters, HF 4 x 4, LF 2 x 2, five v1 ranges, with patterned data and a
 * ts_params.json, so that Init succeeds and SynthesizeAlbedo runs the whole albedo path (the LF model, the yellow
 * grading, the cubic resize from 2 to 4, the HF grading). chr_0001 has v_ui_chr_0 0.25 and a non-zero yellowness,
 * chr_0002 v_ui_chr_0 0. The values keep most results inside 0 to 1 before the clip, so that the hashes see the arithmetic.
 */
void MakeSyntheticModel(FMemoryResourceSource& Source, const FSyntheticOptions& Options = FSyntheticOptions());

/**
 * A source that reads Inner into buffers allocated as the folder source and LoadFileToArray allocate them (two bytes of
 * slack). The allocated sizes of the reference results were recorded from loose files, while the TS config asset's
 * source allocates each file's exact size.
 */
TSharedRef<const IResourceSource> MakeLooseFileAllocationSource(TSharedRef<const IResourceSource> Inner);

/**
 * The default TS config asset's source for the bundled model, read as loose files are (MakeLooseFileAllocationSource).
 * Null when the asset gives no model, with an info: the test skips.
 */
TSharedPtr<const IResourceSource> GetBundledModelSource(FAutomationTestBase& Test);

/** The text of the bundled model's ts_params.json in Source, the default TS config asset's source. */
bool ReadBundledParams(const IResourceSource& Source, FString& OutJson, FString& OutError);

/**
 * LoadModelData of the bundled model of the default TS config asset, ts_params.json replaced by ParamsJsonOverride when
 * it is set. False when the asset gives no model (an info: the test skips) or the load fails (an error).
 */
bool LoadBundledModel(FAutomationTestBase& Test, FModelData& OutData, const FString* ParamsJsonOverride = nullptr);

/** The request that the linear model derives from a v_ui: VUiToV, GetCalibration at v_ui[0] and the skin tone of v. */
FAlbedoRequest MakeAlbedoRequest(const FModelParams& Params, const FModelArrays& Arrays, int32 HFIndex, const FVector2f& VUi);

/**
 * A SHA-256 digest of a byte stream that may be larger than one buffer: the stream is cut into 1 MiB chunks, and the
 * digest is the SHA-256 of the chunks' hex digests. It depends only on the bytes, not on how they were added.
 * Values are added as their little-endian bytes; floats by their bit patterns, so -0 and NaN payloads count.
 */
class FResultDigest
{
public:
	void AddBytes(const void* Data, int64 Size);
	void AddInt(int32 Value);
	void AddFloat(float Value);
	void AddFloats(TConstArrayView<float> Values);
	void AddVector2(const FVector2f& Value);
	void AddVector3(const FVector3f& Value);
	void AddColor(const FLinearColor& Value);
	void AddPixels(TConstArrayView<FColor> Pixels);
	/** UTF-8 bytes, preceded by their count. */
	void AddString(const FString& Value);

	int64 GetNumBytes() const
	{
		return NumBytes;
	}

	FString Finish() const;

private:
	TArray<uint8> Pending;
	FString ChunkDigests;
	int64 NumBytes = 0;
};

/** Every value of FModelParams in a fixed order; the HF ranges by ascending resolution key. */
void AddModelParams(FResultDigest& Digest, const FModelParams& Params);

/** SHA-256 of the BGRA bytes of an albedo. */
FString HashPixels(TConstArrayView<FColor> Pixels);

/**
 * The reference results: results of titan's ts::TextureModel for the same inputs (Tests/LinearModel/ReferenceResults.txt,
 * "<key> <value>" lines, '#' lines are comments). Values are digests (FResultDigest, HashPixels) or plain values such as
 * a count. The linear model's results must equal them.
 */
const TMap<FString, FString>& GetReferenceResults(FString& OutError);

/** True when Actual is the recorded value of Key; adds an error naming the key otherwise. */
bool TestReferenceResult(FAutomationTestBase& Test, const FString& Key, const FString& Actual);

// The inputs of the reference comparisons; the recorded values were made from exactly these.

/** The 8 v_ui of a character in the synthesis tests: (0, 0), (1, 1), (v_ui_chr_0, seeded) and 5 seeded points. */
TArray<FVector2f> MakeCharacterVUiCases(const FCharacterParams& Character, int32 HFIndex);

/** The (Steps + 1)^2 v_ui of a grid from 0 to 1, row-major. */
TArray<FVector2f> MakeVUiGrid(int32 Steps);

/** VUi values within 0 to 1 around every v1 row boundary k / (NumV1Ranges - 1), in the double row position of VUiToV. */
TArray<float> MakeRowBoundaryValues(int32 NumV1Ranges);

/** Every row boundary value crossed with seven values of the other coordinate, in both orders. */
TArray<FVector2f> MakeRowBoundaryVUis(int32 NumV1Ranges);

/** The v_ui of the axis transform tests: a 101 x 101 grid and points on the row boundaries. */
TArray<FVector2f> MakeAxisTransformVUis(int32 NumV1Ranges);

/** x values of the calibration tests: the grid, the ends and the epsilon edges of the three equality tests. */
TArray<float> MakeCalibrationValues(float VUiChr0);

/** The v_ui_chr_0 and the parameter of the synthetic InterpolatePiecewise cases. */
TConstArrayView<float> GetSyntheticVUiChr0Values();
inline constexpr FPiecewiseParam SyntheticPiecewiseParam{0.37f, -1.9f};

/** The yellowness values of the neutral LF test: -0 must take the ungraded path as +0 does. */
TConstArrayView<float> GetNeutralLFYellownessValues();

/** Bicubic resize cases of random images: sizes where InSize / OutSize is not exact, downscales and equal sizes. */
struct FResizeCase
{
	int32 InSize = 0;
	int32 OutSize = 0;
	bool bOffset = false;
};
TConstArrayView<FResizeCase> GetResizeCases();

/** The random inputs of GetResizeCases, in order, from one seeded stream. */
struct FResizeInput
{
	FResizeCase Case;
	TArray<float> RGB;
	FVector3f Offset = FVector3f::ZeroVector;
};
TArray<FResizeInput> MakeResizeInputs();

/** The model LF textures of the resize test come from every ResizeCharacterStep-th character. */
inline constexpr int32 ResizeCharacterStep = 8;

/** The bundled ts_params.json with every character's yellowness_LF replaced by non-zero values that vary per character. */
bool MakeYellownessJson(FString& OutJson, FString& OutError);

/** The 40 requests of the yellowness test on the model of MakeYellownessJson. */
struct FYellownessCase
{
	int32 HFIndex = 0;
	FVector2f VUi = FVector2f::ZeroVector;
	int32 NumThreads = 0;
};
TArray<FYellownessCase> MakeYellownessCases(const FModelParams& Params);

/** One request of the reference parity sets (TextureSynthesis.Native.Reference). */
struct FParityRequest
{
	int32 HFIndex = 0;
	FVector2f VUi = FVector2f::ZeroVector;
};

/** 8 v_ui per character of the bundled model: (0, 0), (1, 1), (v_ui_chr_0, seeded) and 5 seeded points. */
TArray<FParityRequest> MakeBundledParityRequests(const FModelParams& Params);

/** An 11 x 11 v_ui grid per character of the synthetic model. */
TArray<FParityRequest> MakeSyntheticParityRequests(int32 NumCharacters);

/** The skin tone grid of the parity sets: GridSize x GridSize v_ui, x / (GridSize - 1). */
inline constexpr int32 ParitySkinToneGridSize = 101;

/** The requests timed by TextureSynthesis.Perf.NativeSynthesis. */
TConstArrayView<int32> GetPerfCharacters();
TConstArrayView<FVector2f> GetPerfVUis();

/** Variants of the bundled ts_params.json that load, with number forms and layouts that a JSON reader may treat in its own way. */
struct FParamsVariant
{
	const TCHAR* Name = nullptr;
	FString Text;
};
TArray<FParamsVariant> MakeParamsVariants(const FString& BundledText);

/** NumPy files that the loader rejects, each placed into the tiny model as File; ExpectedError is the whole LoadModelData message. */
struct FNpyErrorCase
{
	const TCHAR* Name = nullptr;
	const TCHAR* File = nullptr;
	TArray<uint8> Bytes;
	const TCHAR* ExpectedError = nullptr;
};
TArray<FNpyErrorCase> MakeNpyErrorCases();

/** The NumPy headers of the header grammar test, each followed by ten float32 values. */
TConstArrayView<const TCHAR*> GetNpyGrammarHeaders();
TArray<uint8> GetNpyGrammarData();

/** The outcome of ParseNpy as text: "ok <rows> <columns> <word size> <kind> <data offset>" or "error <message>". */
FString DescribeParseNpy(TConstArrayView<uint8> Bytes, bool bFlatten);

// A scalar implementation of the synthesis steps, checked against the reference results; the tests compare the
// synthesis of SynthesizeNeutralAlbedo with it at sizes the bundled model does not have.

/** The LF image (3 * ResolutionLF^2 floats): the LF model at (1, v0, v1), with the yellow grading when YellownessLF != 0. */
void ReferenceNeutralLF(const FModelArrays& Arrays, const FVector2f& V, float YellownessLF, TArrayView<float> OutRGB);

/** A character's neutral LF complement or HF image (3 * Size^2 floats), decoded with Range. */
void ReferenceDecodeLFComplement(const FModelArrays& Arrays, int32 HFIndex, const FColorRange& Range, TArrayView<float> OutRGB);
void ReferenceDecodeHF(const FModelArrays& Arrays, int32 HFIndex, const FColorRange& Range, TArrayView<float> OutRGB);

/** The bicubic resize of a square RGB image, Offset added in the horizontal pass; equal sizes and a zero offset copy it. */
void ReferenceResizeCubic(TConstArrayView<float> InRGB, int32 InSize, int32 OutSize, const FVector3f& Offset, TArrayView<float> OutRGB);

/** The neutral albedo of a request from the steps above: Resolution^2 BGRA pixels. */
void ReferenceSynthesizeAlbedo(const FModelParams& Params, const FModelArrays& Arrays, const FAlbedoRequest& Request, TArrayView<FColor> OutBGRA);
}

#endif
