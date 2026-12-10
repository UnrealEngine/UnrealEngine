// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"

/**
 * Head UV layout detection: FNv1, FNv2 or unknown, from the UVs of the head section alone.
 *
 * The FNv1 head is a 2:1 atlas whose main island spans u 0.12 to 0.88; the FNv2 head uses the square MetaHuman (DHI)
 * face layout and touches all four texture edges. The detection looks at where the UV islands are, not at vertex
 * counts or buffer order:
 * 1. Rasterize the UV triangles into an occupancy mask (RasterizeUVOccupancy, 64 x 64 cells).
 * 2. Compare the mask with the stored mask of each known layout by intersection over union.
 * 3. Accept the best layout only when its overlap is high, the best other layout is clearly lower, the mesh has enough
 *    triangles for its overlap to mean something, and the UV winding has the reference orientation. Otherwise the
 *    result is EDetectedHeadLayout::Unknown with a status that names the reason.
 *
 * Limits. The occupancy mask cannot see a mirror image of a nearly symmetric layout: an FNv1 head with U mirrored
 * overlaps the FNv1 mask by 0.986. The UV winding share catches a mirror in U or a flip in V, because each reverses the
 * sign of every UV triangle area. A rotation by 180 degrees keeps the winding and is not detected. The FNv2 mask covers
 * 98 % of the cells, so any UV set that fills the unit square overlaps it strongly; the triangle count guard rejects a
 * few large triangles, but a dense mesh with packed UVs (a lightmap channel, for example) would be taken for FNv2. The
 * caller must therefore pass UV channel 0 of the head section.
 *
 * UV convention: Unreal UV channel 0, image row y increases with V. The input is a triangle soup with three UVs per
 * triangle, in the corner order of the mesh's index buffer.
 *
 * Signature file (Resources/HeadLayouts/<name>.txt), ASCII text, LF or CRLF line ends:
 *     ts-head-layout-signature 1
 *     name FNv1                      FNv1 or FNv2
 *     mask_size 64                   cells per side
 *     num_triangles 4522             triangles of the reference mesh
 *     winding_share 0.000000         UVWindingShare of the reference mesh
 *     occupied_cells 3160            number of X cells below, an integrity check
 *     source <text>                  information only
 *     source_sha256 <hex>            information only
 *     rows
 *     <mask_size lines of mask_size characters: X = occupied, . = empty; first line = row 0 = V near 0>
 *     end
 *
 * This file is a transliteration to UE types of a plain C++ version that was tested on its own against the signature
 * tool. The arithmetic and its order are the same, so both give the same masks. Build condition: the module uses
 * precise floating point (FPSemantics = Precise), so that the compiler does not fuse or reorder the double arithmetic.
 *
 * This header is private to the module and not part of the API.
 */
namespace UE::TextureSynthesis
{
/** A detected layout. The facade's EHeadLayout (Auto, FNv1, FNv2) is the caller's expectation; this is the result. */
enum class EDetectedHeadLayout : uint8
{
	Unknown,
	FNv1,
	FNv2,
};

/** Mask size of the shipped signatures. */
inline constexpr int32 HeadLayoutMaskSize = 64;
/** Largest mask size that the parser and the rasterizer accept. */
inline constexpr int32 HeadLayoutMaxMaskSize = 1024;

/** One stored layout. The layout itself is held beside it, or returned by the parser. */
struct FHeadLayoutSignature
{
	int32 MaskSize = 0;
	/** MaskSize * MaskSize values of 0 or 1, row-major, row index = floor(V * MaskSize). */
	TArray<uint8> Occupancy;
	/** Triangles of the reference mesh. */
	int32 NumTriangles = 0;
	/** UVWindingShare of the reference mesh. */
	double WindingShare = 0.0;
};

/** Why a detection returned its layout. Ok is the only status with a known layout. */
enum class EHeadLayoutStatus : uint8
{
	Ok,
	/** No triangles. */
	NoTriangles,
	/** A UV value is not finite, or the UV count is not a multiple of three. */
	InvalidUV,
	/** Empty or inconsistent signature list. */
	InvalidSignatures,
	/** Best overlap below MinOverlap. */
	BelowThreshold,
	/** Best overlap minus the best overlap of another layout below MinMargin. */
	Ambiguous,
	/** Fewer triangles than MinTriangleRatio times the reference count. */
	TooFewTriangles,
	/** The UV winding share differs from the reference by more than MaxWindingDifference. */
	MirroredUV,
};

struct FHeadLayoutMatch
{
	/** The detected layout; Unknown unless Status is Ok. */
	EDetectedHeadLayout Layout = EDetectedHeadLayout::Unknown;
	/** Intersection over union with the best signature, 0 to 1. */
	double OverlapBest = 0.0;
	/** Best intersection over union among the signatures of other layouts. */
	double OverlapSecond = 0.0;
	/** Layout of the best signature, also when it was rejected. */
	EDetectedHeadLayout BestCandidate = EDetectedHeadLayout::Unknown;
	EHeadLayoutStatus Status = EHeadLayoutStatus::NoTriangles;
	/** UVWindingShare of the input. */
	double WindingShare = 0.0;
	/** Triangles of the input. */
	int32 NumTriangles = 0;
	/** Occupied cells of the input mask at the best signature's size. */
	int32 OccupiedCells = 0;
};

/**
 * Acceptance thresholds, chosen from the overlaps measured on FNv1 and FNv2 test meshes: every head of a known layout
 * reached at least 0.949 with its own layout, and no head reached more than 0.767 with the other.
 */
struct FHeadLayoutThresholds
{
	double MinOverlap = 0.90;
	double MinMargin = 0.10;
	double MinTriangleRatio = 0.25;
	double MaxWindingDifference = 0.25;
};

/**
 * Detects the layout of a head triangle soup. UVs holds three entries per triangle. Known and KnownLayouts are parallel
 * lists; a layout may have more than one signature.
 */
FHeadLayoutMatch DetectHeadLayout(TConstArrayView<FVector2f> UVs, TConstArrayView<FHeadLayoutSignature> Known,
								  TConstArrayView<EDetectedHeadLayout> KnownLayouts,
								  const FHeadLayoutThresholds& Thresholds = FHeadLayoutThresholds());

/**
 * Occupancy mask of UV triangles, MaskSize x MaskSize, row-major, row = V, column = U, values 0 or 1.
 * Coverage rule (conservative): a cell is occupied when the closed UV triangle meets the open interior of the cell, so any
 * overlap of positive area counts and touching along a cell border does not. A degenerate triangle (a segment or a point)
 * marks the cells whose interior it crosses. Parts outside the unit square are ignored. Test: separating axes, which are
 * the two cell axes and the three edge normals, in double precision. Returns false for an invalid size, a UV count that
 * is not a multiple of three, or a value that is not finite.
 */
bool RasterizeUVOccupancy(TConstArrayView<FVector2f> UVs, int32 MaskSize, TArray<uint8>& OutMask);

/**
 * Share of the UV area with a positive signed triangle area, (B - A) x (C - A) in (U, V) with V downward: sum of
 * positive areas / sum of absolute areas. 0.5 when the total area is zero. A mirror in U or a flip in V turns S into
 * 1 - S. The FNv1 and FNv2 heads in UE have 0.
 */
double UVWindingShare(TConstArrayView<FVector2f> UVs);

/** Intersection over union of two masks of equal size; 0 when the sizes differ or the union is empty. */
double OccupancyOverlap(TConstArrayView<uint8> A, TConstArrayView<uint8> B);

int32 CountOccupiedCells(TConstArrayView<uint8> Mask);

/** A signature from a mesh: mask, triangle count and winding share. */
bool MakeHeadLayoutSignature(TConstArrayView<FVector2f> UVs, int32 MaskSize, FHeadLayoutSignature& Out);

/**
 * Parses a signature file from its bytes. Strict: every required key once, no unknown key, exact row lengths,
 * occupied_cells equal to the number of X cells. Returns false with a message on error.
 */
bool ParseHeadLayoutSignature(TConstArrayView<uint8> FileBytes, FHeadLayoutSignature& Out, EDetectedHeadLayout& OutLayout,
							  FString& OutError);

/** The text of a signature file, in the format that ParseHeadLayoutSignature reads. */
FString FormatHeadLayoutSignature(EDetectedHeadLayout Layout, const FHeadLayoutSignature& Signature, const FString& Source,
								  const FString& SourceSha256);

/** "Unknown", "FNv1" or "FNv2". */
const TCHAR* LexToString(EDetectedHeadLayout Layout);
const TCHAR* LexToString(EHeadLayoutStatus Status);
}
