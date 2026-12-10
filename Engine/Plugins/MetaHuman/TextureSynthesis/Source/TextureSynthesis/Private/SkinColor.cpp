// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Ports of skin_colour.py (DistinctColourPalette, SkinToneMeasurement), assets.py (load_skin_tone_mask) and the
// scikit-image functions rgb2lab and deltaE_ciede2000 that the app calls. See SkinColor.h.
//
// Equality with the app depends on the C runtime math functions: numpy calls pow, cbrt, hypot, atan2, sin, cos and
// exp of the C runtime element by element on this platform. This file therefore calls the <cmath> functions of the
// standard library and not FMath; each such call is marked "C runtime". FMath is not used for arithmetic.

#include "SkinColor.h"

#include <cfloat>
#include <cmath>

// A vectorized math library call can round differently from the scalar C runtime call, so the loops that call the
// math functions stay scalar.
#if defined(_MSC_VER) && !defined(__clang__)
#define TEXTURESYNTHESIS_SKIN_COLOR_SCALAR_LOOP __pragma(loop(no_vector))
#else
#define TEXTURESYNTHESIS_SKIN_COLOR_SCALAR_LOOP
#endif

namespace UE::TextureSynthesis
{
namespace SkinColorPrivate
{
constexpr double Pi = 3.141592653589793;            // numpy.pi
constexpr double TwoPi = 2.0 * Pi;                   // 2 * np.pi
constexpr double DegToRad = Pi / 180.0;              // npy_deg2rad: x * (NPY_PI / 180.0)
constexpr double RadToDeg = 180.0 / Pi;              // npy_rad2deg: x * (180.0 / NPY_PI)
constexpr double ByteMax = 255.0;
constexpr double QuantizationTolerance = 1.0 / 255.0;   // skin_colour._QUANTIZATION_TOLERANCE
constexpr double TwentyFiveToSeven = 6103515625.0;      // 25**7, a Python integer, exact in float64

// skimage.color.colorconv.xyz_from_rgb, rows X, Y, Z.
constexpr double XyzFromRgb[3][3] = {
	{0.412453, 0.357580, 0.180423},
	{0.212671, 0.715160, 0.072169},
	{0.019334, 0.119193, 0.950227},
};
// skimage.color.colorconv._illuminants["D65"]["2"]
constexpr double D65White[3] = {0.95047, 1.0, 1.08883};

/** rgb2xyz: inverse sRGB transfer of one encoded value in 0..1. */
static double SrgbToLinear(double Value)
{
	if (Value > 0.04045)
	{
		return std::pow((Value + 0.055) / 1.055, 2.4);   // C runtime pow
	}
	return Value / 12.92;
}

/** xyz2lab: nonlinear compression of one white-scaled tristimulus value. */
static double LabCompress(double Value)
{
	if (Value > 0.008856)
	{
		return std::cbrt(Value);   // C runtime cbrt
	}
	return 7.787 * Value + 16.0 / 116.0;
}

/** _cart2polar_2pi: radius and angle, angle moved from (-pi, pi] to [0, 2 pi). */
static void CartesianToPolar2Pi(double X, double Y, double& OutRadius, double& OutAngle)
{
	OutRadius = std::hypot(X, Y);   // C runtime hypot
	OutAngle = std::atan2(Y, X);    // C runtime atan2
	OutAngle += (OutAngle < 0.0) ? TwoPi : 0.0;
}

/** Clip to 0..1 as np.clip(value, 0, 1) for finite values. */
static double Clip01(double Value)
{
	return Value < 0.0 ? 0.0 : (Value > 1.0 ? 1.0 : Value);
}

/** np.rint on a float32 value: round to nearest, ties to even, under the default rounding mode. */
static float RoundHalfEven(float Value)
{
	return std::nearbyint(Value);   // C runtime nearbyint, not FMath::RoundToFloat (which rounds ties up)
}

/** float32 coverage of one 16-bit mask value: encoded.astype(float32) / 65535 in float32. */
static float MaskCoverage(const uint16* Mask, int32 Width, int32 X, int32 Y)
{
	return float(Mask[int64(Y) * Width + X]) / 65535.0f;
}

/**
 * SkinToneMeasurement._mean: (samples * weights[:, None]).sum(axis=0) / weight_sum. numpy reduces axis 0 of a
 * C-contiguous N x 3 array row by row, so each channel is a sequential sum starting at 0.
 */
static void SequentialMaskedMean(const FSkinToneMask& Mask, const double* Samples, double OutMean[3])
{
	double Sums[3] = {0.0, 0.0, 0.0};
	const int32 Count = Mask.Indices.Num();
	const double* Weights = Mask.Weights.GetData();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double Weight = Weights[Index];
		Sums[0] += Samples[3 * int64(Index) + 0] * Weight;
		Sums[1] += Samples[3 * int64(Index) + 1] * Weight;
		Sums[2] += Samples[3 * int64(Index) + 2] * Weight;
	}
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		OutMean[Channel] = Sums[Channel] / Mask.WeightSum;
	}
}
}

double NumpyPairwiseSum(const double* Values, int64 Count)
{
	// numpy DOUBLE_pairwise_sum (loops_utils.h): blocks of at most 128 values with 8 accumulators, larger arrays
	// split in two at a multiple of 8. The caller adds the result to the reduction identity 0.
	if (Count < 8)
	{
		double Result = -0.0;
		for (int64 Index = 0; Index < Count; ++Index)
		{
			Result += Values[Index];
		}
		return Result;
	}
	if (Count <= 128)
	{
		double R[8];
		for (int32 J = 0; J < 8; ++J)
		{
			R[J] = Values[J];
		}
		int64 Index = 8;
		for (; Index < Count - (Count % 8); Index += 8)
		{
			for (int32 J = 0; J < 8; ++J)
			{
				R[J] += Values[Index + J];
			}
		}
		double Result = ((R[0] + R[1]) + (R[2] + R[3])) + ((R[4] + R[5]) + (R[6] + R[7]));
		for (; Index < Count; ++Index)
		{
			Result += Values[Index];
		}
		return Result;
	}
	int64 Half = Count / 2;
	Half -= Half % 8;
	return NumpyPairwiseSum(Values, Half) + NumpyPairwiseSum(Values + Half, Count - Half);
}

FSkinLabColor SrgbBytesToLab(uint8 Red, uint8 Green, uint8 Blue, ESkinLabProductOrder Order)
{
	using namespace SkinColorPrivate;
	// rgb2xyz: bytes / 255 in float64, inverse transfer, then arr @ xyz_from_rgb.T through OpenBLAS.
	const double R = SrgbToLinear(Red / ByteMax);
	const double G = SrgbToLinear(Green / ByteMax);
	const double B = SrgbToLinear(Blue / ByteMax);
	double Xyz[3];
	for (int32 Row = 0; Row < 3; ++Row)
	{
		const double* M = XyzFromRgb[Row];
		// C runtime fma: the explicit fused multiply-adds of the OpenBLAS kernels.
		Xyz[Row] = (Order == ESkinLabProductOrder::Batch)
			? std::fma(B, M[2], std::fma(G, M[1], R * M[0]))
			: std::fma(B, M[2], std::fma(R, M[0], G * M[1]));
	}
	// xyz2lab: scale by the reference white, compress, then L, a, b.
	const double Fx = LabCompress(Xyz[0] / D65White[0]);
	const double Fy = LabCompress(Xyz[1] / D65White[1]);
	const double Fz = LabCompress(Xyz[2] / D65White[2]);
	FSkinLabColor Lab;
	Lab.L = 116.0 * Fy - 16.0;
	Lab.A = 500.0 * (Fx - Fy);
	Lab.B = 200.0 * (Fy - Fz);
	return Lab;
}

double DeltaE2000(const FSkinLabColor& Lab1, const FSkinLabColor& Lab2)
{
	using namespace SkinColorPrivate;
	// skimage.color.deltaE_ciede2000, statement by statement, kL = kC = kH = 1 (multiplying by the integer 1 is exact).
	const double L1 = Lab1.L, A1 = Lab1.A, B1 = Lab1.B;
	const double L2 = Lab2.L, A2 = Lab2.A, B2 = Lab2.B;

	// Distort a by the mean chroma, then work in the primed lightness, chroma and hue.
	double CBar = 0.5 * (std::hypot(A1, B1) + std::hypot(A2, B2));   // C runtime hypot
	double C7 = std::pow(CBar, 7.0);                                  // C runtime pow, as numpy's Cbar**7
	const double G = 0.5 * (1.0 - std::sqrt(C7 / (C7 + TwentyFiveToSeven)));
	const double Scale = 1.0 + G;
	double C1, H1, C2, H2;
	CartesianToPolar2Pi(A1 * Scale, B1, C1, H1);
	CartesianToPolar2Pi(A2 * Scale, B2, C2, H2);

	// Lightness term.
	const double LBar = 0.5 * (L1 + L2);
	const double LBarOffset = LBar - 50.0;
	const double Tmp = LBarOffset * LBarOffset;
	const double SL = 1.0 + 0.015 * Tmp / std::sqrt(20.0 + Tmp);
	const double LTerm = (L2 - L1) / SL;

	// Chroma term.
	CBar = 0.5 * (C1 + C2);
	const double SC = 1.0 + 0.045 * CBar;
	const double CTerm = (C2 - C1) / SC;

	// Hue term. A zero chroma product sets the hue difference to 0 and the mean hue to the hue sum.
	const double HDiff = H2 - H1;
	const double HSum = H1 + H2;
	const double CC = C1 * C2;
	double DH = HDiff;
	if (HDiff > Pi)
	{
		DH -= TwoPi;
	}
	if (HDiff < -Pi)
	{
		DH += TwoPi;
	}
	if (CC == 0.0)
	{
		DH = 0.0;
	}
	const double DHTerm = 2.0 * std::sqrt(CC) * std::sin(DH / 2.0);   // C runtime sin

	double HBar = HSum;
	const bool bWrap = (CC != 0.0) && (std::fabs(HDiff) > Pi);
	if (bWrap && HSum < TwoPi)
	{
		HBar += TwoPi;
	}
	if (bWrap && HSum >= TwoPi)
	{
		HBar -= TwoPi;
	}
	if (CC == 0.0)
	{
		HBar *= 2.0;
	}
	HBar *= 0.5;

	// C runtime cos
	const double T = 1.0
		- 0.17 * std::cos(HBar - 30.0 * DegToRad)
		+ 0.24 * std::cos(2.0 * HBar)
		+ 0.32 * std::cos(3.0 * HBar + 6.0 * DegToRad)
		- 0.20 * std::cos(4.0 * HBar - 63.0 * DegToRad);
	const double SH = 1.0 + 0.015 * CBar * T;
	const double HTerm = DHTerm / SH;

	// Hue rotation term.
	C7 = std::pow(CBar, 7.0);   // C runtime pow
	const double Rc = 2.0 * std::sqrt(C7 / (C7 + TwentyFiveToSeven));
	const double HueOffset = (HBar * RadToDeg - 275.0) / 25.0;
	const double DTheta = 30.0 * DegToRad * std::exp(-(HueOffset * HueOffset));   // C runtime exp
	const double RTerm = -std::sin(2.0 * DTheta) * Rc * CTerm * HTerm;          // C runtime sin

	double DE2 = LTerm * LTerm;
	DE2 += CTerm * CTerm;
	DE2 += HTerm * HTerm;
	DE2 += RTerm;
	return std::sqrt(DE2 > 0.0 ? DE2 : 0.0);
}

bool BuildSkinPalette(TConstArrayView<uint8> PickerRGB8, int32 Width, int32 Height, FSkinPalette& OutPalette, FString& OutError)
{
	OutPalette = FSkinPalette();
	if (Width < 2 || Height < 2 || int64(PickerRGB8.Num()) != int64(Width) * Height * 3)
	{
		OutError = FString::Printf(TEXT("The skin tone picker image must be at least 2 x 2 RGB bytes, got %d x %d with %d bytes."),
		                           Width, Height, PickerRGB8.Num());
		return false;
	}
	// One bit per 24-bit color: the first pixel of each color in row-major order is kept, as
	// np.sort(np.unique(packed, return_index=True)[1]).
	TArray<uint8> Seen;
	Seen.SetNumZeroed(1 << 21);
	const uint8* Pixels = PickerRGB8.GetData();
	const int32 NumPixels = Width * Height;
	for (int32 Pixel = 0; Pixel < NumPixels; ++Pixel)
	{
		const uint8* Color = Pixels + 3 * int64(Pixel);
		const uint32 Packed = (uint32(Color[0]) << 16) | (uint32(Color[1]) << 8) | uint32(Color[2]);
		const int32 Byte = int32(Packed >> 3);
		const uint8 Bit = uint8(1u << (Packed & 7u));
		if ((Seen[Byte] & Bit) == 0)
		{
			Seen[Byte] = uint8(Seen[Byte] | Bit);
			OutPalette.PixelIndex.Add(Pixel);
			OutPalette.RGB.Add(Color[0]);
			OutPalette.RGB.Add(Color[1]);
			OutPalette.RGB.Add(Color[2]);
		}
	}
	const int32 NumColors = OutPalette.Num();
	OutPalette.Lab.SetNum(NumColors);
	const uint8* Colors = OutPalette.RGB.GetData();
	FSkinLabColor* Lab = OutPalette.Lab.GetData();
	TEXTURESYNTHESIS_SKIN_COLOR_SCALAR_LOOP
	for (int32 Index = 0; Index < NumColors; ++Index)
	{
		const uint8* Color = Colors + 3 * int64(Index);
		Lab[Index] = SrgbBytesToLab(Color[0], Color[1], Color[2], ESkinLabProductOrder::Batch);
	}
	OutPalette.Width = Width;
	OutPalette.Height = Height;
	return true;
}

FSkinProjection ProjectSkinColor(const FSkinPalette& Palette, const FColor& Requested)
{
	FSkinProjection Result;
	const int32 NumColors = Palette.Num();
	if (NumColors == 0 || Palette.Width < 2 || Palette.Height < 2 || Palette.Lab.Num() != NumColors
		|| Palette.RGB.Num() != 3 * NumColors)
	{
		return Result;
	}
	// DistinctColourPalette.match: deltaE_ciede2000(palette_lab, target_lab); np.argmin keeps the first minimum.
	const FSkinLabColor Target = SrgbBytesToLab(Requested.R, Requested.G, Requested.B, ESkinLabProductOrder::Single);
	const FSkinLabColor* Lab = Palette.Lab.GetData();
	int32 Best = 0;
	double BestDistance = DeltaE2000(Lab[0], Target);
	TEXTURESYNTHESIS_SKIN_COLOR_SCALAR_LOOP
	for (int32 Index = 1; Index < NumColors; ++Index)
	{
		const double Distance = DeltaE2000(Lab[Index], Target);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = Index;
		}
	}
	const uint8* Nearest = Palette.RGB.GetData() + 3 * int64(Best);
	Result.NearestColor = FColor(Nearest[0], Nearest[1], Nearest[2], 255);
	const int32 Pixel = Palette.PixelIndex[Best];
	Result.Row = Pixel / Palette.Width;
	Result.Column = Pixel % Palette.Width;
	Result.XExact = double(Result.Column) / double(Palette.Width);
	Result.YExact = 1.0 - double(Result.Row) / double(Palette.Height - 1);
	Result.X = float(Result.XExact);
	Result.Y = float(Result.YExact);
	Result.RawDeltaE00 = BestDistance;
	// The palette is converted as a batch and the request as one color, which can differ in the last bits.
	const bool bExact = Nearest[0] == Requested.R && Nearest[1] == Requested.G && Nearest[2] == Requested.B;
	Result.DeltaE00 = bExact ? 0.0 : BestDistance;
	Result.PaletteIndex = Best;
	return Result;
}

bool BuildSkinToneMask(TConstArrayView<uint16> Mask, int32 Width, int32 Height, FSkinToneMask& OutMask, FString& OutError)
{
	using namespace SkinColorPrivate;
	OutMask = FSkinToneMask();
	const bool bReduce = (Width == SkinToneMaskSourceSize && Height == SkinToneMaskSourceSize);
	const bool bDirect = (Width == SkinToneMaskSize && Height == SkinToneMaskSize);
	if (!(bReduce || bDirect) || int64(Mask.Num()) != int64(Width) * Height)
	{
		OutError = FString::Printf(TEXT("The skin tone mask must be 1024 x 1024 or 512 x 512 16-bit values, got %d x %d with %d values."),
		                           Width, Height, Mask.Num());
		return false;
	}
	const int32 Size = SkinToneMaskSize;
	OutMask.Width = Size;
	OutMask.Height = Size;
	OutMask.Coverage.SetNumUninitialized(Size * Size);
	const uint16* Source = Mask.GetData();
	float* Coverage = OutMask.Coverage.GetData();
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			float Value;
			if (bReduce)
			{
				// cv2.resize(..., INTER_AREA) at a ratio of exactly 2: the float32 mean of each 2 x 2 block.
				const float C00 = MaskCoverage(Source, Width, 2 * X, 2 * Y);
				const float C01 = MaskCoverage(Source, Width, 2 * X + 1, 2 * Y);
				const float C10 = MaskCoverage(Source, Width, 2 * X, 2 * Y + 1);
				const float C11 = MaskCoverage(Source, Width, 2 * X + 1, 2 * Y + 1);
				Value = ((C00 + C01) + (C10 + C11)) * 0.25f;
			}
			else
			{
				Value = MaskCoverage(Source, Width, X, Y);
			}
			Coverage[Y * Size + X] = Value;
		}
	}
	// SkinToneMeasurement.__init__: non-zero indices, float64 weights, pairwise weight sum.
	for (int32 Index = 0; Index < Size * Size; ++Index)
	{
		const float Value = Coverage[Index];
		if (!(Value >= 0.0f && Value <= 1.0f))
		{
			OutMask = FSkinToneMask();
			OutError = TEXT("The skin tone mask contains a value outside 0..1.");
			return false;
		}
		if (Value != 0.0f)
		{
			OutMask.Indices.Add(Index);
			OutMask.Weights.Add(double(Value));
		}
	}
	if (OutMask.Indices.Num() == 0)
	{
		OutMask = FSkinToneMask();
		OutError = TEXT("The skin tone mask is empty.");
		return false;
	}
	OutMask.WeightSum = 0.0 + NumpyPairwiseSum(OutMask.Weights.GetData(), OutMask.Weights.Num());
	return true;
}

bool ApplySkinColorOffset(const FSkinToneMask& Mask, TConstArrayView<float> UnitRGB, const FColor& TargetColor, TArray<uint8>& OutRGB8,
	FSkinOffsetReport& OutReport, FString& OutError, ESkinOffsetSummation Summation)
{
	using namespace SkinColorPrivate;
	OutReport = FSkinOffsetReport();
	const int32 NumPixels = Mask.Width * Mask.Height;
	const int32 NumSamples = Mask.Indices.Num();
	if (NumPixels == 0 || NumSamples == 0 || Mask.Weights.Num() != NumSamples || UnitRGB.Num() != NumPixels * 3)
	{
		OutError = FString::Printf(TEXT("The skin color offset needs a %d x %d x 3 image and a non-empty mask, got %d values."),
		                           Mask.Width, Mask.Height, UnitRGB.Num());
		return false;
	}
	// SkinToneMeasurement._samples: the image must be finite and inside 0..1.
	const float* Unit = UnitRGB.GetData();
	for (int32 Index = 0; Index < NumPixels * 3; ++Index)
	{
		const float Value = Unit[Index];
		if (!(Value >= 0.0f && Value <= 1.0f))
		{
			OutError = TEXT("The skin color offset needs a finite image with values in 0..1.");
			return false;
		}
	}
	OutReport.bInputValid = true;

	const uint8 TargetBytes[3] = {TargetColor.R, TargetColor.G, TargetColor.B};
	double Target[3];
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		Target[Channel] = TargetBytes[Channel] / ByteMax;
	}

	// Samples at the non-zero mask pixels in float64, N x 3.
	const int32* MaskIndices = Mask.Indices.GetData();
	const double* Weights = Mask.Weights.GetData();
	TArray<double> Samples;
	Samples.SetNumUninitialized(NumSamples * 3);
	double* SampleData = Samples.GetData();
	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		const float* Pixel = Unit + 3 * int64(MaskIndices[Index]);
		SampleData[3 * Index + 0] = double(Pixel[0]);
		SampleData[3 * Index + 1] = double(Pixel[1]);
		SampleData[3 * Index + 2] = double(Pixel[2]);
	}
	double Before[3];
	SequentialMaskedMean(Mask, SampleData, Before);

	// Mean of the samples rounded to bytes without an offset: rint(float32(samples) * 255) / 255.
	TArray<double> Scratch;
	Scratch.SetNumUninitialized(NumSamples * 3);
	double* ScratchData = Scratch.GetData();
	for (int32 Index = 0; Index < NumSamples * 3; ++Index)
	{
		ScratchData[Index] = double(RoundHalfEven(float(SampleData[Index]) * 255.0f)) / ByteMax;
	}
	double IdentityMean[3];
	SequentialMaskedMean(Mask, ScratchData, IdentityMean);

	TArray<double> Products;
	Products.SetNumUninitialized(NumSamples);
	double* ProductData = Products.GetData();
	double Offsets[3] = {0.0, 0.0, 0.0};
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		const bool bEndpoint = (Target[Channel] == 0.0 || Target[Channel] == 1.0);
		bool bIdentity;
		if (bEndpoint)
		{
			bIdentity = true;
			for (int32 Index = 0; Index < NumSamples; ++Index)
			{
				if (SampleData[3 * Index + Channel] != Target[Channel])
				{
					bIdentity = false;
					break;
				}
			}
		}
		else
		{
			bIdentity = std::fabs(Before[Channel] - Target[Channel]) <= SkinOffsetMeanTolerance
				&& std::fabs(IdentityMean[Channel] - Target[Channel]) <= QuantizationTolerance;
		}
		if (bIdentity)
		{
			continue;
		}
		if (Target[Channel] == 0.0)
		{
			Offsets[Channel] = -1.0;
			continue;
		}
		if (Target[Channel] == 1.0)
		{
			Offsets[Channel] = 1.0;
			continue;
		}
		// Bisection on [-1, 1]: the masked mean of float32(clip(samples + offset, 0, 1)).
		double Low = -1.0;
		double High = 1.0;
		for (int32 Iteration = 0; Iteration < SkinOffsetMaxIterations; ++Iteration)
		{
			const double Offset = (Low + High) / 2.0;
			for (int32 Index = 0; Index < NumSamples; ++Index)
			{
				const float Corrected = float(Clip01(SampleData[3 * Index + Channel] + Offset));
				ProductData[Index] = double(Corrected) * Weights[Index];
			}
			double Sum;
			if (Summation == ESkinOffsetSummation::NumpyPairwise)
			{
				Sum = 0.0 + NumpyPairwiseSum(ProductData, NumSamples);
			}
			else
			{
				Sum = 0.0;
				for (int32 Index = 0; Index < NumSamples; ++Index)
				{
					Sum += ProductData[Index];
				}
			}
			const double Mean = Sum / Mask.WeightSum;
			OutReport.Iterations[Channel] = Iteration + 1;
			if (Mean < Target[Channel])
			{
				Low = Offset;
			}
			else
			{
				High = Offset;
				if (Mean - Target[Channel] <= SkinOffsetMeanTolerance)
				{
					break;
				}
			}
		}
		// The bracket end whose mean reaches the target.
		Offsets[Channel] = High;
	}

	// Offset on every pixel in float64, clip, float32, then rint(x * 255) with ties to even.
	OutRGB8.SetNumUninitialized(NumPixels * 3);
	uint8* Output = OutRGB8.GetData();
	TArray<float> Shifted;
	Shifted.SetNumUninitialized(NumPixels * 3);
	float* ShiftedData = Shifted.GetData();
	int64 ClippedCount[3] = {0, 0, 0};
	for (int32 Pixel = 0; Pixel < NumPixels; ++Pixel)
	{
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			const int32 Index = 3 * Pixel + Channel;
			const double Value = double(Unit[Index]) + Offsets[Channel];
			ClippedCount[Channel] += (Value < 0.0 || Value > 1.0) ? 1 : 0;
			const float Clipped = float(Clip01(Value));
			ShiftedData[Index] = Clipped;
			Output[Index] = uint8(RoundHalfEven(Clipped * 255.0f));
		}
	}
	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		const int32 Base = 3 * MaskIndices[Index];
		for (int32 Channel = 0; Channel < 3; ++Channel)
		{
			SampleData[3 * Index + Channel] = double(ShiftedData[Base + Channel]);
			ScratchData[3 * Index + Channel] = double(Output[Base + Channel]) / ByteMax;
		}
	}
	SequentialMaskedMean(Mask, SampleData, OutReport.FloatMeanAfter);
	SequentialMaskedMean(Mask, ScratchData, OutReport.QuantizedMeanAfter);

	bool bOk = true;
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		OutReport.Offset[Channel] = Offsets[Channel];
		OutReport.MeanBefore[Channel] = Before[Channel];
		OutReport.ClippedFraction[Channel] = double(ClippedCount[Channel]) / double(NumPixels);
		OutReport.Residual[Channel] = OutReport.QuantizedMeanAfter[Channel] - Target[Channel];
		// The app's guarantee: the masked mean of the output bytes lies within one byte step of the target.
		if (std::fabs(OutReport.Residual[Channel]) > QuantizationTolerance + DBL_EPSILON)
		{
			bOk = false;
		}
	}
	OutReport.bOk = bOk;
	if (!bOk)
	{
		OutError = TEXT("The corrected skin tone mean exceeds one byte of quantization error.");
	}
	return bOk;
}
}

#undef TEXTURESYNTHESIS_SKIN_COLOR_SCALAR_LOOP
