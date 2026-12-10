// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StaticArray.h"
#include "Math/Ray.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "ICharacterTattooBuilderPicker.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UCharacterTattooBuilderSurfaceData;
class USkinnedMeshComponent;
struct FCharacterTattooBuilderSkinSurface;

/** Result of a viewport/script trace against the posed skin (picker). */
USTRUCT(meta = (PythonType))
struct FCharacterTattooBuilderSurfaceHit
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	bool bHit = false;

	UPROPERTY(meta = (PythonReadOnly))
	FName Surface;

	/** Index into the surface data's Indices / 3 (not the render triangle). */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Triangle = INDEX_NONE;

	UPROPERTY(meta = (PythonReadOnly))
	FVector Barycentric = FVector::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	FVector WorldPosition = FVector::ZeroVector;

	UPROPERTY(meta = (PythonReadOnly))
	FVector WorldNormal = FVector::ZeroVector;

	/** Authoring UV of the hit on its surface. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector2D UV = FVector2D::ZeroVector;

	/** Layer under the hit, if any (topmost). */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid LayerId;

	/** True when WorldPosition/WorldNormal are on the posed host component; false = reference pose (no host, no CPU skin data). */
	UPROPERTY(meta = (PythonReadOnly))
	bool bPosed = false;

	/** Distance from the ray origin along the (unit) ray direction, cm. */
	UPROPERTY(meta = (PythonReadOnly))
	double Distance = 0.0;
};

/** One pickable surface: surface data topology + the host component that shows it (null = reference pose, identity transform). */
struct FCharacterTattooBuilderPickSurface
{
	FName Surface;
	TStrongObjectPtr<const UCharacterTattooBuilderSurfaceData> Data;
	TWeakObjectPtr<USkinnedMeshComponent> Component;
	/** Snapshot positions (reference or live bind pose) used when Component is null or cannot be skinned. */
	TSharedPtr<const FCharacterTattooBuilderSkinSurface> BindPose;
};

/**
 * Nearest skin hit for a world ray over the posed surfaces. CPU = CPU-skinned
 * surface-data positions + BVH; GPU = compute ray cast over the renderer's skinned vertices. Game thread API.
 *
 * Hit contract: Möller–Trumbore without back-face culling, |det| < 1e-10 and t <= 1e-6 rejected; nearest over all
 * surfaces, a tie goes to the earlier surface (SetSurfaces order = config order). Triangle = surface-data triangle (Indices / 3),
 * UV = the surface's UV0 at the hit (the tool maps it to the authoring UV), LayerId unset (the tool fills it).
 */
class ICharacterTattooBuilderPicker
{
public:
	virtual ~ICharacterTattooBuilderPicker() = default;

	virtual ECharacterTattooBuilderBackend GetBackend() const = 0;

	/** Replaces the surfaces (SetBody / SetSurfaceMesh / SetSkinComponents). Drops cached poses. */
	virtual void SetSurfaces(TConstArrayView<FCharacterTattooBuilderPickSurface> InSurfaces) = 0;

	/** Called once per game-thread tick: refreshes the pose key, launches posed-position work when it changed. */
	virtual void Tick() = 0;

	/**
	 * Latest-result query for interactive use: submits InRay under InRequestId and returns the newest finished result
	 * (possibly of an older request, OutResultRequestId tells which). False when nothing has finished yet.
	 */
	virtual bool Pick(uint64 InRequestId, const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit, uint64& OutResultRequestId) = 0;

	/** Blocking query on the current pose (scripts, tests). Flushes GPU work when needed: never call it per mouse move or per frame. */
	virtual FCharacterTattooBuilderSurfaceHit PickNow(const FRay& InRay) = 0;

	/**
	 * Non-blocking synchronous query for interactive use that needs an answer for this very ray (hover start, drop hover, press,
	 * UV drag): the nearest hit on the newest published CPU posed positions (one rebuild behind while the pose changes), no GPU
	 * work and no wait. Only the first call after SetSurfaces may wait for the first CPU positions. False when there are none.
	 */
	virtual bool PickLatestPose(const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit) = 0;

	/** A point on a surface triangle, by barycentric coordinates (GetPosedPoint). */
	struct FPosedPointQuery
	{
		FName Surface;
		int32 Triangle = INDEX_NONE;
		FVector Barycentric = FVector::ZeroVector;
	};

	/** Posed world position and normal of a point on a surface triangle. */
	struct FPosedPoint
	{
		FVector Position = FVector::ZeroVector;
		FVector Normal = FVector::ZeroVector;
	};

	/**
	 * Posed world position + normal of InBarycentric on InTriangle of InSurface (gizmo, ghost, footprint frames). Non-blocking: reads
	 * the newest published posed positions (Tick refreshes them); only the first call after SetSurfaces may wait for them.
	 */
	virtual bool GetPosedPoint(const FPosedPointQuery& InQuery, FPosedPoint& OutPoint) const = 0;

	/** Posed corner positions of InTriangle (reference→posed transport of anchor frames). */
	virtual bool GetPosedTriangle(FName InSurface, int32 InTriangle, TStaticArray<FVector, 3>& OutCorners) const = 0;

	/** Pose key of the positions the last results used (changes with animation, morphs, transform). */
	virtual uint64 GetPoseKey() const = 0;
};

/** GPU unavailable (no RHI) falls back to the CPU picker with a warning; check GetBackend() for what was made. */
UE_API TSharedRef<ICharacterTattooBuilderPicker> MakeTattooBuilderPicker(ECharacterTattooBuilderBackend InBackend);

#undef UE_API
