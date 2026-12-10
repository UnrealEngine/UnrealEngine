// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "ImageCore.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

#define UE_API TEXTURESYNTHESIS_API

/**
 * Types of the face texture synthesis API (TextureModel.h).
 *
 * The module synthesizes the stylized face albedo of a head: a linear skin model gives a
 * 512 x 512 albedo in the MetaHuman (DHI) face layout at a requested skin color; the GPU then simplifies it (base
 * stylization), enlarges it to 1024 x 1024, paints the lips in a requested color, reprojects it into the FNv1 atlas
 * when the head uses the FNv1 layout, and composes it with lighting baked from the head mesh (ambient occlusion,
 * normals, curvature and the masks of a Painter-style layer stack).
 */
namespace UE::TextureSynthesis
{
/**
 * UV layout of a head. FNv1 is a 2:1 face atlas; the output is 2048 x 1024 and the albedo is reprojected
 * into it. FNv2 uses the square MetaHuman (DHI) face layout; the output is 1024 x 1024 without reprojection. Auto is
 * only an expectation: it lets the module detect the layout from the UVs.
 */
enum class EHeadLayout : uint8
{
	Auto,
	FNv1,
	FNv2,
};

UE_API const TCHAR* LexToString(EHeadLayout Layout);

/** Material slot name of the head section of the FNv1 and FNv2 face meshes. */
inline constexpr const TCHAR* DefaultHeadMaterialSlotName = TEXT("head_mesh_shader");

/**
 * A head mesh as plain arrays: the head section of the face mesh as a triangle soup, three entries per triangle in the
 * corner order of the mesh's index buffer. The view does not own the data; the module copies it.
 *
 * Positions: mesh-local centimeters in the reference pose, as the bake values of the module are centimeters. The head
 *   must have the Unreal mesh axes of the FNv1 and FNv2 head meshes: Z up, the face along +Y, and X toward the side where U grows
 *   on the face. The lighting of the bake has a sun in front of and above the face in these axes. The module does not
 *   check or change the orientation: a head in other axes gets the lighting from a wrong direction. A mesh asset that
 *   the Unreal importer made has these axes. A head from a right-handed file needs a conversion first: (x, -y, z) for
 *   a file with Z up and the face along -Y, (x, z, y) for a file with Y up and the face along +Z.
 * UVs: UV channel 0 of the head section, the channel of the face albedo, in the Unreal convention (V grows downward
 *   in the image). The module detects the layout from them.
 *
 * The view has no normals. The module always computes the normals of the bake from the positions, so that one head shape
 * gives one texture, whatever normals the mesh asset holds at that moment. The rule is area-weighted vertex normals:
 * corners with bit-equal positions are one vertex, each triangle adds its cross product (twice its area times its unit
 * normal) to its three vertices, and each vertex normal is the normalized sum. Corners with equal positions then share a
 * normal, so hard edges of the mesh are smoothed. The normals point out of the head for either triangle order: the
 * module takes the sign from the signed volume that the triangles enclose about the center of their bounding box, and
 * fails when that volume is zero. FTextureModel::GetHeadNormals returns the result.
 */
struct FHeadMeshView
{
	TConstArrayView<FVector3f> Positions;
	TConstArrayView<FVector2f> UVs;

	int32 NumTriangles() const
	{
		return Positions.Num() / 3;
	}
};

/** A head mesh that owns its arrays, with the same contract as FHeadMeshView. */
struct FHeadMesh
{
	TArray<FVector3f> Positions;
	TArray<FVector2f> UVs;

	int32 NumTriangles() const
	{
		return Positions.Num() / 3;
	}

	TConstArrayView<FVector3f> GetPositions() const
	{
		return Positions;
	}

	TConstArrayView<FVector2f> GetUVs() const
	{
		return UVs;
	}

	FHeadMeshView GetView() const
	{
		FHeadMeshView View;
		View.Positions = Positions;
		View.UVs = UVs;
		return View;
	}

	void Reset()
	{
		Positions.Reset();
		UVs.Reset();
	}
};

/** What the layout detection found for the last head mesh. The overlaps are intersections over union of 64 x 64 UV occupancy masks, 0 to 1. */
struct FHeadLayoutReport
{
	/** FNv1 or FNv2 after a successful detection; Auto when no mesh was accepted. */
	EHeadLayout Layout = EHeadLayout::Auto;
	/** Overlap with the best stored layout; at least 0.90 is required. */
	double OverlapBest = 0.0;
	/** Best overlap with a stored layout other than the best one; the best must exceed it by at least 0.10. */
	double OverlapSecond = 0.0;
	/** Share of the UV area with a positive signed triangle area; a mirrored UV set gives 1 instead of 0. */
	double WindingShare = 0.0;
	int32 NumTriangles = 0;
	/** "Ok" or the reason for a refusal, for example "BelowThreshold" or "MirroredUV". */
	FString Status;
};

/** The two color pickers of the UI. */
enum class EColorPicker : uint8
{
	/** The Wide skin tone picker: slices of a color box around the mean skin color of the 153 model characters. */
	SkinTone,
	/** The lip color picker: slices of a color box around the mean lip color of the same characters. */
	LipColor,
};

/**
 * All slices of one picker at one size. Each slice is a square BGRA8 sRGB image; columns follow the first color axis
 * and rows the second. The Tint slider of the UI selects the slice; Tints holds the value the slider shows for each
 * slice (8-bit levels along the third color axis).
 */
struct FColorPickerSet
{
	EColorPicker Picker = EColorPicker::SkinTone;
	int32 Size = 0;
	TArray<FImage> Slices;
	TArray<double> Tints;
};

/**
 * A position on a picker that holds a color, as FTextureModel::GetPickerPosition returns it: the slice for the Tint
 * slider and X, Y for the marker, in the convention of FTextureModel::GetPickerColor.
 */
struct FPickerPosition
{
	/** The slice, 0 to FTextureModel::GetNumPickerSlices() - 1. */
	int32 SliceIndex = 0;
	/** 0 to 1, to the right: (column + 0.5) / 512 of the chosen pixel of the 512 slice. */
	double X = 0.0;
	/** 0 to 1, upward, 1 is the top row: 1 - row / 511 of the chosen pixel of the 512 slice. */
	double Y = 0.0;
	/** The picker color at the position, alpha 255: GetPickerColor(Picker, SliceIndex, X, Y) returns exactly this color. */
	FColor Color = FColor(0, 0, 0, 255);
	/** True when Color equals the requested color in R, G and B. */
	bool bExact = false;
	/** Euclidean distance between Color and the requested color, in 8-bit levels of encoded sRGB; 0 when bExact. */
	double Distance = 0.0;
};

/**
 * One timed step of a bake or a texture request. CPUSeconds is game-thread work. GPUSeconds is the wall-clock time of a
 * render command from the enqueue to the end of the wait until the GPU is idle, readback included; it is not a GPU
 * timestamp. bCached marks a step whose result came from a cache; its times are zero.
 */
struct FSynthesisStep
{
	FString Name;
	double CPUSeconds = 0.0;
	double GPUSeconds = 0.0;
	bool bCached = false;
};

/** The steps of the last bake or the last texture request, in order, and the wall-clock time of the whole call. */
struct FSynthesisTimings
{
	TArray<FSynthesisStep> Steps;
	double TotalSeconds = 0.0;
	/** True when the config asked for one render graph per step group (timing.per_step_diagnostics). */
	bool bPerStepDiagnostics = false;
};

/** How a texture request reached its skin color, for logs and tests. */
struct FTextureRequestReport
{
	int32 HFIndex = INDEX_NONE;
	FColor SkinColor = FColor(0, 0, 0, 255);
	FColor LipColor = FColor(0, 0, 0, 255);
	/** The nearest color of the model picker palette (CIEDE2000) and its distance in CIEDE2000 units. */
	FColor NearestModelColor = FColor(0, 0, 0, 255);
	double DeltaE00 = 0.0;
	/** Position of the nearest color in the model picker: x to the right, y upward, 0 to 1. */
	double PickerX = 0.0;
	double PickerY = 0.0;
	/** Skin tone coordinates of the linear model (v_ui). */
	FVector2f VUi = FVector2f::ZeroVector;
	/** The per-channel offset in unit encoded sRGB that moves the upper-face mean to the requested color. */
	FVector3d Offset = FVector3d::ZeroVector;
	/** Upper-face mean after the offset and the 8-bit rounding, minus the requested color, in unit encoded sRGB. */
	FVector3d Residual = FVector3d::ZeroVector;
	/** Share of pixels clipped at 0 or 1 by the offset, per channel. */
	FVector3d ClippedFraction = FVector3d::ZeroVector;
	EHeadLayout Layout = EHeadLayout::Auto;
	/** True when this request baked the head maps first. */
	bool bBakedHeadMaps = false;
};
}

#undef UE_API
