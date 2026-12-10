// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Templates/UnrealTemplate.h"

#define UE_API TEXTURESYNTHESISCORE_API

namespace UE::TextureSynthesis::LinearModel
{
/** The part of ts_version before the dash that this code reads. */
inline const TCHAR* const RequiredModelVersion = TEXT("1.3");

inline const TCHAR* const ParamsFileName = TEXT("ts_params.json");

/** The NumPy files of a model folder, in the order of the model's file list (GetModelFileName). */
enum class EModelFile : int32
{
	AlbedoHF,
	AlbedoLF,
	AlbedoLFModel,
	PcaMu,
	PcaS,
	PcaT,
	V1Ranges,
	YellowMask,
	Count
};

inline constexpr int32 NumModelFiles = static_cast<int32>(EModelFile::Count);
inline constexpr int32 NumColorRanges = 4;

/** A value that is AtZero at v_ui[0] = 0, AtOne at 1 and a fixed baseline at the character's v_ui_chr_0. */
struct FPiecewiseParam
{
	float AtZero = 0.0f;
	float AtOne = 0.0f;
};

/** Per-channel range of a quantized image: Min + Scale * (float(Code) * (Max - Min)), Scale = 1 / 255 or 1 / 65535. */
struct FColorRange
{
	FVector3f Min = FVector3f::ZeroVector;
	FVector3f Max = FVector3f::ZeroVector;
};

/** The ranges of the four maps of one frequency; index 0 is the neutral map. */
struct FColorRanges
{
	FColorRange Maps[NumColorRanges];
};

struct FCharacterParams
{
	FPiecewiseParam GainLF;
	FPiecewiseParam GainHF;
	FPiecewiseParam RednessHF;
	FPiecewiseParam SaturationHF;
	FPiecewiseParam YellownessLF;
	float VUiChr0 = 0.0f;
	FColorRanges LFRanges;
	/** colour_ranges.HF by its resolution key. */
	TMap<int32, FColorRanges> HFRanges;
};

/**
 * ts_params.json as declared. Floats are float(double) of JSON numbers and strtof of the v0_range strings, the values of
 * the reference results. LoadModelData checks ResolutionLF and NumCharacters against the arrays; the synthesis reads the
 * array sizes of FModelArrays.
 */
struct FModelParams
{
	FString ModelVersion;
	int32 ResolutionLF = 0;
	int32 NumCharacters = 0;
	int32 NumAlbedoMaps = 0;
	int32 VUiAxisTransform = 0;
	float V0RangeMin = 0.0f;
	float V0RangeMax = 0.0f;
	/** Index = HF index; chr_0001 is 0. */
	TArray<FCharacterParams> Characters;
};

/** Views into the model file buffers; nothing is copied. Every array is row-major with interleaved RGB. */
struct FModelArrays
{
	int32 NumCharacters = 0;
	int32 Resolution = 0;
	int32 ResolutionLF = 0;
	int32 NumV1Ranges = 0;
	/** NumCharacters rows of 3 * Resolution^2 codes. */
	TArrayView64<const uint8> AlbedoHF;
	/** NumCharacters rows of 3 * ResolutionLF^2 codes. */
	TArrayView64<const uint16> AlbedoLF;
	/** Three rows of 3 * ResolutionLF^2: the mean image and the images of coefficients v0 and v1. */
	TArrayView64<const float> AlbedoLFModel;
	/** 3 * ResolutionLF^2 weights of the yellow grading. */
	TArrayView64<const float> YellowMask;
	/** NumV1Ranges rows of (min, max). */
	TArrayView64<const float> V1Ranges;
	FVector3f PcaMu = FVector3f::ZeroVector;
	/** skin_tones_pca_T, 3 x 2 row-major: PcaT[Row * 2 + Column]. */
	float PcaT[6] = {};
	float PcaS[2] = {};
};

/** A loaded model: the file buffers and the views into them. Not copyable or movable: the views point into Files. */
struct FModelData
{
	FModelData() = default;
	UE_NONCOPYABLE(FModelData)

	TArray<uint8> Files[NumModelFiles];
	FModelParams Params;
	FModelArrays Arrays;

	/** Bytes held by Files, as FLinearModel::GetAllocatedSize reports them. */
	UE_API int64 GetAllocatedSize() const;
};
}

#undef UE_API
