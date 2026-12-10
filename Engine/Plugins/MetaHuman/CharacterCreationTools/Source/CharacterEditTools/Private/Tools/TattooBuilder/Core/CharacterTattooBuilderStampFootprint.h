// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class UCharacterTattooBuilderSurfaceData;
struct FCharacterTattooBuilderStampFootprint;
struct FCharacterTattooBuilderStampPatch;

/**
 * Inverse of a Transfer surface's mapping (prototype uv_projection): a triangle tree over the transfer target (UV0) triangles. A UV0 triangle
 * is clipped (Geometry::ClipConvex) against the overlapping target triangles and each piece is mapped barycentrically to the source
 * (authoring TattooUV). Immutable after construction; thread-safe.
 */
class FCharacterTattooBuilderTransferInverse
{
public:
	explicit FCharacterTattooBuilderTransferInverse(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData);
	~FCharacterTattooBuilderTransferInverse();

	/**
	 * Maps the UV0 triangle InTarget to the authoring UV. Appends 3 corners per output triangle: OutCanvasUVs (authoring UV) and
	 * OutTargetWeights (barycentric of the corner in InTarget, to interpolate per-corner attributes). OutCoveredArea = UV0 area of
	 * InTarget the transfer covers. bOutAmbiguous when pieces from two source triangles disagree by more than 1e-5 (target overlap). Returns false when
	 * overlap processing exceeds InOverlapWorkBudget.
	 */
	bool MapTriangle(const FVector2f (&InTarget)[3], int64 InOverlapWorkBudget, TArray<FVector2f>& OutCanvasUVs, TArray<FVector3f>& OutTargetWeights,
		double& OutCoveredArea, bool& bOutAmbiguous) const;

private:
	/** Target triangles, their tree and the source triangles. */
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};

/** Stamp footprints on the UV canvases (prototype uv_projection). */
namespace UE::CharacterEditTools::Tattoo::Footprint
{
	/** Facing feather split: 17 knots across [MinFacing, MinFacing + .2] (smoothstep). */
	inline constexpr int32 FacingKnots = 17;
	inline constexpr float FacingFeatherRange = 0.2f;

	/**
	 * Footprint of one stamp patch on one surface. Native surface (InInverse null): canvas = the patch's UV0. Transfer surface: UV0 ->
	 * authoring UV through InInverse; the covered area must be within max(1e-12, area * 1e-6) of the patch area, else false with
	 * OutError. Triangles are split at the facing knots; Feather = smoothstep(MinFacing, MinFacing + .2, facing). Fails when the result
	 * exceeds InMaxTriangles (Limits.MaxFootprintTriangles). LayerId/Surface of OutFootprint are left to the caller.
	 */
	bool Build(const FCharacterTattooBuilderStampPatch& InPatch, const FCharacterTattooBuilderTransferInverse* InInverse, float InMinFacing, int32 InMaxTriangles,
		FCharacterTattooBuilderStampFootprint& OutFootprint, FText& OutError);
}

/**
 * LRU of built footprints keyed by (snapshot revision, surface data MappingRevision, projection key, surface), 16 entries by default.
 * Presentation fields (opacity, visibility, name) are not part of the key (prototype). Thread-safe.
 */
class FCharacterTattooBuilderFootprintCache
{
public:
	explicit FCharacterTattooBuilderFootprintCache(int32 InMaxEntries = 16);
	~FCharacterTattooBuilderFootprintCache();

	static FString MakeKey(const FString& InSnapshotRevision, const FString& InMappingRevision, const FString& InProjectionKey, FName InSurface);

	TSharedPtr<const FCharacterTattooBuilderStampFootprint> Find(const FString& InKey);
	void Add(const FString& InKey, TSharedPtr<const FCharacterTattooBuilderStampFootprint> InFootprint);
	void Reset();
	int32 Num() const;

private:
	/** Entries in LRU order and their lock. */
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
