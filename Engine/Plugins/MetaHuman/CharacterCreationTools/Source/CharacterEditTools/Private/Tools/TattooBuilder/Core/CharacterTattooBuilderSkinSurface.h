// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderTriangleTree.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"

class UCharacterTattooBuilderSurfaceData;

/** One surface ready for projection: reference or live positions over the surface data topology. Immutable, shareable across threads. */
struct FCharacterTattooBuilderSkinSurface
{
	FName Surface;
	/** Game thread creates; kept alive by the snapshot. */
	TStrongObjectPtr<const UCharacterTattooBuilderSurfaceData> Data;
	/** Per compacted vertex (live or reference). */
	TArray<FVector3d> Positions;
	/** Normalized corner normals (prototype unit_normals); seam vertices reconciled by the snapshot. */
	TArray<FVector3d> UnitNormals;
	/** Triangle bounds over Positions. */
	FCharacterTattooBuilderTriangleTree TriangleIndex;
	/** UV0 triangle bounds (prototype uv_candidates). */
	FCharacterTattooBuilderTriangleTree UVIndex;
	bool bLive = false;
	/** Data->GeometryRevision, a live-geometry hash, or a seam-normal-adjusted hash. */
	FString GeometryKey;

	/**
	 * Builds the view of InData (which must have geometry). Empty InLivePositions = reference positions/normals; otherwise both live
	 * arrays must match the data's vertex count. Null with OutError on failure. Game thread (holds a strong reference to InData).
	 */
	static TSharedPtr<FCharacterTattooBuilderSkinSurface> Create(FName InSurface, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData,
		TConstArrayView<FVector3f> InLivePositions, TConstArrayView<FVector3f> InLiveNormals, FText& OutError);

	/** Position of InBarycentric on InTriangle (Positions). */
	FVector3d PointAt(int32 InTriangle, const FVector3d& InBarycentric) const;
};

/** multi_surface.Seam: matching boundary edges of two surfaces (weld round(p*1e4), endpoints within tolerance). */
struct FCharacterTattooBuilderSeam
{
	/** Indices into the snapshot's Surfaces. */
	int32 SurfaceA = 0;
	int32 SurfaceB = 0;
	/** One matched boundary edge: triangle and edge corners on each side. */
	struct FEdge
	{
		int32 TriangleA;
		uint8 A0;
		uint8 A1;
		int32 TriangleB;
		uint8 B0;
		uint8 B1;
	};
	TArray<FEdge> Edges;
};

/** SurfaceSet: surfaces of the current body + the seams between them; seam normals reconciled (mean of per-surface unit means). */
struct FCharacterTattooBuilderSkinSnapshot
{
	TArray<TSharedPtr<const FCharacterTattooBuilderSkinSurface>> Surfaces;
	TArray<FCharacterTattooBuilderSeam> Seams;
	/** Hash of surface GeometryKeys + seam edges (prototype merged.revision). */
	FString Revision;

	/**
	 * Builds the snapshot of InSurfaces: any two surfaces whose open boundary edges match (no nearest-vertex fallback) are joined by a
	 * seam, and normals are reconciled at seam vertices in the snapshot copy. Matching edges whose endpoints are more than
	 * InSeamToleranceCm apart give a warning in OutWarnings and no seam. A negative tolerance turns seams off.
	 */
	static TSharedPtr<const FCharacterTattooBuilderSkinSnapshot> Create(TArray<TSharedPtr<const FCharacterTattooBuilderSkinSurface>> InSurfaces,
		double InSeamToleranceCm, TArray<FText>& OutWarnings);

	/** Index of InSurface in Surfaces, or INDEX_NONE. */
	int32 FindSurface(FName InSurface) const;
};
