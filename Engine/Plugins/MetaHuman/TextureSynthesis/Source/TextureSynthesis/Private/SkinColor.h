// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Skin color path of the texture synthesis: projection of a requested sRGB color onto the model picker palette
// (nearest color by CIEDE2000) and the per-channel offset that moves the masked upper-face mean of a synthesized
// albedo to the requested color.
//
// Ports of the Stylization App reference code:
//   skin_colour.py   DistinctColourPalette (constructor and match), SkinToneMeasurement (constructor, _mean, correct)
//   assets.py        load_skin_tone_mask (16-bit mask / 65535, cv2.INTER_AREA reduction)
//   scikit-image     skimage.color.rgb2lab (D65, 2 degree observer) and skimage.color.deltaE_ciede2000
//
// Build conditions for byte equality with the app: the module must use precise floating point (FPSemantics = Precise),
// so that the compiler adds no fused multiply-add beyond the explicit std::fma calls and does not reorder sums. The
// module must link the dynamic C runtime (ucrtbase.dll), because the static runtime's pow differs in the last bit for
// some inputs. The app's reference values depend on the OpenBLAS kernel that numpy selects for the CPU; the two
// product orders below are the ones of an AVX2 CPU with FMA, and a CPU with AVX-512 can make the app round differently.
//
// This header is private to the module and not part of the API.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"

namespace UE::TextureSynthesis
{
/** Size of the bundled skin tone mask, dhi_skin_tone_1k.png. */
constexpr int32 SkinToneMaskSourceSize = 1024;
/** Size of the measurement mask, the model resolution. */
constexpr int32 SkinToneMaskSize = 512;
/** skin_colour.MAX_BISECTION_ITERATIONS */
constexpr int32 SkinOffsetMaxIterations = 24;
/** skin_colour.MEAN_TOLERANCE */
constexpr double SkinOffsetMeanTolerance = 1e-6;

struct FSkinLabColor
{
	double L = 0.0;
	double A = 0.0;
	double B = 0.0;
};

/**
 * skimage.color.rgb2lab evaluates the 3 x 3 sRGB-to-XYZ product with numpy matmul, which calls OpenBLAS. The OpenBLAS
 * kernels round differently for a batch of colors (dgemm) and for one color (dgemv). The palette is converted as a
 * batch and a requested color as one color, so both orders are reproduced.
 */
enum class ESkinLabProductOrder : uint8
{
	/** fma(b, m2, fma(g, m1, r * m0)), as DistinctColourPalette converts the palette. */
	Batch,
	/** fma(b, m2, fma(r, m0, g * m1)), as DistinctColourPalette.match converts a requested color. */
	Single
};

/** Summation order of the masked mean inside the bisection. The app uses numpy's pairwise sum there. */
enum class ESkinOffsetSummation : uint8
{
	NumpyPairwise,
	Sequential
};

/** Distinct colors of the model picker image, each at its first pixel in row-major order, in that order. */
struct FSkinPalette
{
	int32 Width = 0;
	int32 Height = 0;
	/** Row * Width + Column of the first pixel of each color, increasing. */
	TArray<int32> PixelIndex;
	/** 3 bytes per color, R G B. */
	TArray<uint8> RGB;
	/** CIELAB of each color, ESkinLabProductOrder::Batch. */
	TArray<FSkinLabColor> Lab;

	int32 Num() const
	{
		return PixelIndex.Num();
	}
};

struct FSkinProjection
{
	/** The nearest palette color, alpha 255. */
	FColor NearestColor = FColor(0, 0, 0, 255);
	/** 0.0 when the nearest color equals the request, as the app reports it. */
	double DeltaE00 = 0.0;
	/** Distance of the winner before the exact-match rule. */
	double RawDeltaE00 = 0.0;
	int32 Column = 0;
	int32 Row = 0;
	/** Column / Width, the app's double value. */
	double XExact = 0.0;
	/** 1 - Row / (Height - 1), the app's double value. The caller converts both to its own picker coordinates. */
	double YExact = 0.0;
	float X = 0.0f;
	float Y = 0.0f;
	/** Index into the palette; INDEX_NONE for an empty palette. */
	int32 PaletteIndex = INDEX_NONE;
};

/** Measurement weights at 512 x 512, as SkinToneMeasurement(load_skin_tone_mask(512, 512)). */
struct FSkinToneMask
{
	int32 Width = 0;
	int32 Height = 0;
	/** Width * Height float32 coverage in 0..1. */
	TArray<float> Coverage;
	/** Flat indices of the non-zero coverage values, increasing. */
	TArray<int32> Indices;
	/** Coverage at those indices, float64. */
	TArray<double> Weights;
	/** numpy pairwise sum of the weights. */
	double WeightSum = 0.0;
};

struct FSkinOffsetReport
{
	double Offset[3] = {0.0, 0.0, 0.0};
	/** Quantized masked mean minus target. */
	double Residual[3] = {0.0, 0.0, 0.0};
	/** False: invalid input, or the residual check failed. */
	bool bOk = false;
	double MeanBefore[3] = {0.0, 0.0, 0.0};
	double FloatMeanAfter[3] = {0.0, 0.0, 0.0};
	double QuantizedMeanAfter[3] = {0.0, 0.0, 0.0};
	double ClippedFraction[3] = {0.0, 0.0, 0.0};
	/** Bisection steps per channel, 0 for identity and endpoints. */
	int32 Iterations[3] = {0, 0, 0};
	/** False: size, range or mask mismatch; no output written. */
	bool bInputValid = false;
};

/** sRGB bytes to CIELAB, D65, 2 degree observer, float64, as skimage.color.rgb2lab(bytes / 255). */
FSkinLabColor SrgbBytesToLab(uint8 Red, uint8 Green, uint8 Blue, ESkinLabProductOrder Order);

/**
 * CIEDE2000 with kL = kC = kH = 1, as skimage.color.deltaE_ciede2000(Lab1, Lab2), including its hue angle rules
 * (hue in 0 to 2 pi, mean hue and hue difference set by the product of the two chromas).
 */
double DeltaE2000(const FSkinLabColor& Lab1, const FSkinLabColor& Lab2);

/** numpy's pairwise summation of float64 values (numpy add.reduce on a contiguous float64 array). */
double NumpyPairwiseSum(const double* Values, int64 Count);

/** PickerRGB8 is Width x Height x 3 bytes, row-major, the model picker image (colormap_ui.png). */
bool BuildSkinPalette(TConstArrayView<uint8> PickerRGB8, int32 Width, int32 Height, FSkinPalette& OutPalette, FString& OutError);

/** Nearest palette color by CIEDE2000, first minimum in palette order. The alpha of the request is ignored. */
FSkinProjection ProjectSkinColor(const FSkinPalette& Palette, const FColor& Requested);

/**
 * Mask is Width x Height 16-bit coverage with 65535 = 1. A 1024 x 1024 mask is reduced to 512 x 512 by the mean of
 * each 2 x 2 block in float32, which equals cv2.INTER_AREA at this ratio. A 512 x 512 mask is used as it is.
 */
bool BuildSkinToneMask(TConstArrayView<uint16> Mask, int32 Width, int32 Height, FSkinToneMask& OutMask, FString& OutError);

/**
 * The app's correction, SkinToneMeasurement.correct: one additive offset per channel found by bisection on the masked
 * mean (at most 24 steps), applied to every pixel, clip to 0..1, round to nearest even. UnitRGB is
 * Mask.Width x Mask.Height x 3 float32 in 0..1, encoded sRGB; OutRGB8 receives the same size in bytes. The alpha of
 * the target is ignored. Returns OutReport.bOk. When the input is valid and the residual check fails, the output and
 * the report are still written, OutError is set and the function returns false (the app raises an error there).
 */
bool ApplySkinColorOffset(const FSkinToneMask& Mask, TConstArrayView<float> UnitRGB, const FColor& Target, TArray<uint8>& OutRGB8,
	FSkinOffsetReport& OutReport, FString& OutError,
	ESkinOffsetSummation Summation = ESkinOffsetSummation::NumpyPairwise);
}
