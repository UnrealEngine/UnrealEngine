// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * Picker slices of the skin tone picker and the lip color picker.
 *
 * Port of the Stylization App's slice generator: generate_wide_picker.py (pca_basis, slice_levels,
 * _clip_polygon, _without_duplicates, _Boundary, _corners, slice_coordinates, render_slice) and
 * generate_lip_picker.py (slice_level, render_lip_slice), plus the position rules of slice_picker.py
 * (u3_level, slice_for_level, picker_pixel, pixel_position).
 *
 * A picker space is a color box in 8-bit levels of encoded sRGB around a mean color, with three orthonormal axes
 * u1, u2, u3. Each slice holds one u3 value. The in-gamut region of the u1/u2 rectangle of a slice is mapped onto the
 * square with a Coons patch whose four sides follow the region's border by arc length. Columns follow u1 and rows
 * follow u2. The spaces come from Resources/Config/picker_spaces.json (blocks "skin" and "lips").
 *
 * Slice size: the app ships 512 x 512 slices. Another size N means the generator run with resolution N (N border
 * samples per side, s and t = linspace(0, 1, N)). It is not a resampled 512 slice. At 512 the result equals the app's
 * shipped slices byte for byte. The color that is applied to a texture should come from GetPickerColor at
 * PickerAppSliceSize, whatever size a UI shows.
 *
 * The functions have no shared state and can run in parallel. The arithmetic follows the order of the numpy
 * expressions of the generator; the .cpp file explains which rounding rules the byte equality depends on.
 *
 * This header is private to the module and not part of the API.
 */
namespace UE::TextureSynthesis
{
/** Size of the app's shipped slices. */
inline constexpr int32 PickerAppSliceSize = 512;
/** The row rule divides by (Size - 1). */
inline constexpr int32 PickerMinSliceSize = 2;
inline constexpr int32 PickerMaxSliceSize = 8192;

/** One color space with a box. All values in 8-bit levels of encoded sRGB. */
struct FPickerSpace
{
	/** Mean color; the generator uses MeanLevels / 255. */
	double MeanLevels[3] = {0.0, 0.0, 0.0};
	/** 3 x 3, rows R, G, B, columns u1, u2, u3, row-major storage. */
	double Basis[9] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
	/** u1 range, columns from left to right. */
	double U1Min = 0.0;
	double U1Max = 0.0;
	/** u2 range, rows from top to bottom. */
	double U2Min = 0.0;
	double U2Max = 0.0;
	/** u3 range, slices. */
	double U3Min = 0.0;
	double U3Max = 0.0;
	/** Slice count, 37 for both app pickers. */
	int32 NumSlices = 0;
};

/** Intermediate values of one slice, for tests and diagnosis. Points are (p, q) in the unit square of the box, with u1 = U1Min + p (U1Max - U1Min) and u2 = U2Min + q (U2Max - U2Min). */
struct FPickerSliceGeometry
{
	double U3Levels = 0.0;
	/** In-gamut polygon after the duplicate removal, x, y pairs, generator order. */
	TArray<double> Polygon;
	/** True when the orientation rule reversed the polygon. */
	bool bReversed = false;
	/** Perimeter of the border that the sides use. */
	double Perimeter = 0.0;
	/** Arc-length positions nearest to the square corners 00, 10, 11, 01. */
	double Corners[4] = {0.0, 0.0, 0.0, 0.0};
	int32 Size = 0;
	/** Size points each, x, y pairs. Top and Bottom are indexed by column, Left and Right by row. */
	TArray<double> Top;
	TArray<double> Bottom;
	TArray<double> Left;
	TArray<double> Right;
};

/** True when the values are finite, the ranges increase and NumSlices is at least 2. */
bool IsValidPickerSpace(const FPickerSpace& Space);

/** u3 of a slice as the generator computes it: numpy linspace(U3Min, U3Max, NumSlices)[SliceIndex]. 0 for an invalid index. */
double GetPickerSliceLevel(const FPickerSpace& Space, int32 SliceIndex);

/**
 * The Tint value of a slice as the app's slider shows it: round(U3Min + Step * SliceIndex, 6) with
 * Step = (U3Max - U3Min) / (NumSlices - 1). Port of slice_picker.u3_level. It can differ from GetPickerSliceLevel in
 * the last bits; GetPickerSliceLevel is the value the slice is rendered at.
 */
double GetPickerSliceTint(const FPickerSpace& Space, int32 SliceIndex);

/** The slice of a Tint value: round((Tint - U3Min) / Step), halves to even, limited to 0 .. NumSlices - 1. Port of slice_picker.slice_for_level. -1 for a value that is not finite. */
int32 GetPickerSliceForTint(const FPickerSpace& Space, double TintLevels);

/**
 * Picker position to pixel, the rule of slice_picker.picker_pixel and of the app's picker widget. X and Y are in 0..1,
 * X to the right, Y upward (Y = 1 is the top row). Column = min(Size - 1, int(X * Size)),
 * Row = round((1 - Y) * (Size - 1)) with halves to even. False for a position outside 0..1, a value that is not
 * finite, or an invalid size.
 */
bool GetPickerPixel(int32 Size, double X, double Y, int32& OutColumn, int32& OutRow);

/** Pixel to picker position, the rule of slice_picker.pixel_position: X = (Column + 0.5) / Size, Y = 1 - Row / (Size - 1). GetPickerPixel of the result gives the pixel back. A UI places its marker at (X * Width, (1 - Y) * Height). */
bool GetPickerPixelPosition(int32 Size, int32 Column, int32 Row, double& OutX, double& OutY);

/** Steps 1 to 5 of the generator for one slice. Fails for an invalid space, index or size, or when the slice has no in-gamut region. */
bool ComputePickerSliceGeometry(const FPickerSpace& Space, int32 SliceIndex, int32 Size, FPickerSliceGeometry& Out, FString& OutError);

/** One slice as RGB8, Size x Size, row-major, row 0 at the top, encoded sRGB. Byte = floor(255 * clip(color, 0, 1)). OutRGB8 gets Size * Size * 3 bytes. */
bool RenderPickerSlice(const FPickerSpace& Space, int32 SliceIndex, int32 Size, TArray<uint8>& OutRGB8, FString& OutError);

/** Same as RenderPickerSlice into a caller buffer of at least Size * Size * 3 bytes. */
bool RenderPickerSliceInto(const FPickerSpace& Space, int32 SliceIndex, int32 Size, TArrayView<uint8> OutRGB8, FString& OutError);

/** The color at a picker position of a slice, with the app's pixel rule (GetPickerPixel). Equal to the pixel of RenderPickerSlice at that column and row. */
bool GetPickerColor(const FPickerSpace& Space, int32 SliceIndex, int32 Size, double X, double Y, uint8 (&OutRGB)[3], FString& OutError);

/** The color of one pixel of a slice. Equal to the pixel of RenderPickerSlice. */
bool GetPickerPixelColor(const FPickerSpace& Space, int32 SliceIndex, int32 Size, int32 Column, int32 Row, uint8 (&OutRGB)[3], FString& OutError);

/** Diagnosis: the u1 and u2 levels of a pixel and its color in 0..1 before the clip and the byte rule. */
bool GetPickerPixelValues(const FPickerSpace& Space, int32 SliceIndex, int32 Size, int32 Column, int32 Row, double& OutU1Levels,
						  double& OutU2Levels, double (&OutColor)[3], FString& OutError);

/** The pixel that FindPickerPosition chose, with the two distances of its order key. */
struct FPickerPositionMatch
{
	int32 SliceIndex = 0;
	int32 Column = 0;
	int32 Row = 0;
	/** GetPickerPixelPosition of Column and Row. */
	double X = 0.0;
	double Y = 0.0;
	/** The byte color of the pixel, as GetPickerPixelColor returns it. */
	uint8 RGB[3] = {0, 0, 0};
	/** Sum over the channels of (pixel byte - requested byte)^2. */
	int32 SquaredByteDistance = 0;
	/** Sum over the channels of (255 * color - (requested byte + 0.5))^2, with the color before the clip and the byte rule. */
	double SquaredLevelDistance = 0.0;
};

/**
 * The inverse of GetPickerColor: the pixel of the slices at Size whose color is nearest to RGB. The rule:
 * 1. The target in levels is t = RGB + 0.5, the center of the byte bin: the byte rule floor(255 * clip(color)) puts every
 *    color of a bin below its center by 0 to 1 level.
 * 2. The Tint of the target is u3 = sum over k of Basis[3k + 2] * (t_k - MeanLevels[k]); s = (u3 - U3Min) / Step with
 *    Step = (U3Max - U3Min) / (NumSlices - 1).
 * 3. The center slice is S0 = round(s), halves to even, limited to 0 .. NumSlices - 1.
 * 4. The window is W = floor(0.5 (|Basis[2]| + |Basis[5]| + |Basis[8]|) / Step + 0.5) + 1 slices on each side of S0,
 *    limited to the slice range; every slice when Step is not greater than 0. A slice without an in-gamut region is
 *    skipped.
 * 5. Every pixel of the window's slices is a candidate. The candidate with the smallest key wins, compared in this order:
 *    SquaredByteDistance (an integer), SquaredLevelDistance, slice index, row, column.
 *
 * A pixel color inside the RGB cube lies inside its byte bin, so its u3 differs from the u3 of the bin center by at most
 * 0.5 (|Basis[2]| + |Basis[5]| + |Basis[8]|) levels, and its slice is less than W slices from S0. The window therefore
 * holds the slice of every color that the slices show, and such a color is found with SquaredByteDistance 0. For another
 * color the result is the nearest color of the slices near its Tint, which is not always the nearest color of all slices.
 *
 * The candidate colors are the bytes of GetPickerPixelColor. The search runs the rows in parallel with ParallelFor; the
 * key is a total order, so the result does not depend on the threads. Fails for an invalid space or size, and when no
 * slice of the window has an in-gamut region.
 */
bool FindPickerPosition(const FPickerSpace& Space, int32 Size, const uint8 (&RGB)[3], FPickerPositionMatch& Out, FString& OutError);
}  // namespace UE::TextureSynthesis
