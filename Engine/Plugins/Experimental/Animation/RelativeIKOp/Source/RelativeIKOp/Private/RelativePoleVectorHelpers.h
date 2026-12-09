// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

#include "RelativePoleVectorHelpers.generated.h"

struct FRelativeBodyVolumeShape;
struct FResolvedBoneChain;
struct FRetargetSkeleton;
class FRelativeNodeVolumesContainer;
class UPhysicsAsset;

USTRUCT(BlueprintType, meta = (DisplayName = "Pole Vector Settings"))
struct FIKRelativePoleVectorSettings
{
	GENERATED_BODY()

	// The body along ik chain to check intersections and apply pole vector rotation
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pole Vector Intersect Settings", meta=(ReinitializeOnEdit,NotOverrideable))
	FName BodyName = NAME_None;

	// Sphere size scale (base radius is body min radius or 1.0) for intersection checks
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pole Vector Intersect Settings", meta = (ClampMin="0.0"))
	double SphereScale = 1.0;

	// Local sphere offset from body bone
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pole Vector Intersect Settings")
	FVector SphereOffset = FVector::ZeroVector;
};

namespace UE::PoleVectorIntersect
{

// Init-time data for one pole body (SphereScale/SphereOffset are read from settings per-frame)
struct FPoleBodyCache
{
	int32 SettingsIdx = INDEX_NONE;
	int32 BoneIdx = INDEX_NONE;
	// Min half-extent of the body's volume (before SphereScale)
	double BaseRadius = 0.0;
};
	
// TODO: This can be simplified (similar to bodyintersect) if we have detail panel override that handle chain settings directly
// Per-chain pole vector intersection cache. Only depends on pole body names, target chains and skeleton,
// so it's built on (re)init and holds no pointers into settings or the processor.
struct FPoleVectorChainCache
{
	// Build one cache per target chain that contains at least one pole vector body
	static void BuildChainCaches(
		TArray<FPoleVectorChainCache>& OutChainCaches,
		const TArray<FIKRelativePoleVectorSettings>& PoleSettings,
		const UPhysicsAsset* PhysicsAsset,
		const TArray<const FResolvedBoneChain*>& TargetChains,
		const FRetargetSkeleton& TargetSkeleton);

	// Rotate the chain about its root->end axis to push pole bodies out of the intersect volumes.
	// IntersectBodySkelIdx and IntersectVolumes are indexed by intersect body.
	// FadeStartAngleDeg/FadeEndAngleDeg compress a pole body's required rotation angle as it grows --
	// large angles both look visually jarring and sit close to the atan2 branch cut, where noise in
	// the intersection direction can make the angle jump.
	// StretchFadeStartRatio/StretchFadeEndRatio fade the whole chain's rotation toward zero as it
	// approaches full extension (CurrentChainLength/MaxChainLength -> 1.0): a nearly-straight limb has
	// ~zero leverage to move its elbow/knee via axis rotation, and the pole direction itself becomes
	// numerically ill-defined right as the chain straightens -- a second, independent noise source.
	// OutDebugPoleTfms: (radius, sphere transform) per pole body; pass nullptr to skip debug collection
	void ApplyIntersectRotation(
		double BlendAlpha,
		const TArray<FIKRelativePoleVectorSettings>& PoleSettings,
		const FRetargetSkeleton& TargetSkeleton,
		const TArray<int32>& IntersectBodySkelIdx,
		const FRelativeNodeVolumesContainer& IntersectVolumes,
		double FadeStartAngleDeg,
		double FadeEndAngleDeg,
		double StretchFadeStartRatio,
		double StretchFadeEndRatio,
		TArray<FTransform>& InOutTargetGlobalPose,
		TArray<TTuple<float,FTransform>>* OutDebugPoleTfms) const;

private:
	FVector GetIntersectDelta(
		const FTransform& PoleBoneTfm,
		const FRelativeBodyVolumeShape& PoleShape,
		const TArray<int32>& IntersectBodySkelIdx,
		const FRelativeNodeVolumesContainer& IntersectVolumes,
		const TArray<FTransform>& TargetGlobalPose) const;

	int32 ChainStartIdx = INDEX_NONE;
	int32 ChainEndIdx = INDEX_NONE;

	// Rest-pose (unstretched) sum of segment lengths along the chain; used at runtime to measure how
	// close to fully extended the chain currently is. Pose-invariant (rigid bones), so computed once here.
	double MaxChainLength = 0.0;

	TArray<FPoleBodyCache> PoleBodies;

	// Chain bones and their children (recursively) excluding the end bone and its children
	TArray<int32> AllChildrenWithinChain;
};

}
