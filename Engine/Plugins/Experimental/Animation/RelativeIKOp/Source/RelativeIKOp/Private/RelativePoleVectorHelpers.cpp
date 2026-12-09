// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativePoleVectorHelpers.h"

#include "RelativeBodyVolumeHelpers.h"
#include "RelativeBodyVolumeShape.h"
#include "RelativeConstraintTypes.h"
#include "Retargeter/IKRetargetProcessor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativePoleVectorHelpers)

namespace UE::PoleVectorIntersect
{

void FPoleVectorChainCache::BuildChainCaches(
	TArray<FPoleVectorChainCache>& OutChainCaches,
	const TArray<FIKRelativePoleVectorSettings>& PoleSettings,
	const UPhysicsAsset* PhysicsAsset,
	const TArray<const FResolvedBoneChain*>& TargetChains,
	const FRetargetSkeleton& TargetSkeleton)
{
	OutChainCaches.Reset();
	if (PoleSettings.IsEmpty() || !PhysicsAsset)
	{
		return;
	}
	
	// Resolve pole bodies once (bone index + base radius from the body volume)
	TArray<FPoleBodyCache> ResolvedPoleBodies;
	for (int32 SettingsIdx = 0; SettingsIdx < PoleSettings.Num(); ++SettingsIdx)
	{
		const FName BodyName = PoleSettings[SettingsIdx].BodyName;
		const int32 BoneIdx = TargetSkeleton.FindBoneIndexByName(BodyName);
		if (BoneIdx == INDEX_NONE)
		{
			continue;
		}

		FRelativeBodyVolumeShape BodyVolume;
		if (!FRelativeBodyVolumeHelpers::BuildVolumeFromPhysBody(BodyVolume, PhysicsAsset, BodyName, 0))
		{
			continue;
		}

		const double BaseRadius = BodyVolume.ScaleSize.GetMin();
		if (FMath::IsNearlyZero(BaseRadius))
		{
			continue;
		}

		ResolvedPoleBodies.Add({SettingsIdx, BoneIdx, BaseRadius});
	}

	for (const FResolvedBoneChain* Chain : TargetChains)
	{
		if (!Chain || Chain->BoneIndices.IsEmpty())
		{
			continue;
		}

		TArray<FPoleBodyCache> ChainPoleBodies;
		for (const FPoleBodyCache& PoleBody : ResolvedPoleBodies)
		{
			if (Chain->BoneIndices.Contains(PoleBody.BoneIdx))
			{
				ChainPoleBodies.Add(PoleBody);
			}
		}

		if (ChainPoleBodies.IsEmpty())
		{
			continue;
		}

		FPoleVectorChainCache& ChainCache = OutChainCaches.AddDefaulted_GetRef();
		ChainCache.ChainStartIdx = Chain->BoneIndices[0];
		ChainCache.ChainEndIdx = Chain->BoneIndices.Last();
		ChainCache.PoleBodies = MoveTemp(ChainPoleBodies);

		// Rest-pose sum of segment lengths: bones are rigid, so this is the chain's maximum possible
		// end-to-end distance regardless of pose, letting runtime measure how close to fully extended
		// the chain currently is (CurrentChainLength / MaxChainLength).
		const TArray<FTransform>& RefGlobalPose = TargetSkeleton.RetargetPoses.GetGlobalRetargetPose();
		for (int32 ChainIdx = 1; ChainIdx < Chain->BoneIndices.Num(); ++ChainIdx)
		{
			const FVector PosA = RefGlobalPose[Chain->BoneIndices[ChainIdx-1]].GetLocation();
			const FVector PosB = RefGlobalPose[Chain->BoneIndices[ChainIdx]].GetLocation();
			ChainCache.MaxChainLength += FVector::Distance(PosB, PosA);
		}

		// cache indices of bones in chain (and their children recursively) excluding the end bone and its children
		TArray<int32> AllChildrenIndices;
		TargetSkeleton.GetChildrenIndicesRecursive(ChainCache.ChainStartIdx, AllChildrenIndices);
		TArray<int32> ChildrenOfEndIndices = {ChainCache.ChainEndIdx};
		TargetSkeleton.GetChildrenIndicesRecursive(ChainCache.ChainEndIdx, ChildrenOfEndIndices);

		for (int32 ChildIndex : AllChildrenIndices)
		{
			if (ChildrenOfEndIndices.Contains(ChildIndex))
			{
				continue;
			}
			ChainCache.AllChildrenWithinChain.Add(ChildIndex);
		}
	}
}

void FPoleVectorChainCache::ApplyIntersectRotation(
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
	TArray<TTuple<float,FTransform>>* OutDebugPoleTfms) const
{
	const FVector ChainOriginLoc = InOutTargetGlobalPose[ChainStartIdx].GetLocation();
	const FVector ChainAxis = InOutTargetGlobalPose[ChainEndIdx].GetLocation() - ChainOriginLoc;
	const FVector TargetChainAxisNorm = ChainAxis.GetSafeNormal();

	// How close to fully extended the chain currently is: straight-line start->end distance divided by
	// the rest-pose rigid-bone reach. Triangle inequality only guarantees this stays <= 1.0 if the chain's
	// bones are still at rest length -- an earlier-running retarget op (e.g. StretchChainOp) can lengthen
	// them to compensate for source/target proportion differences, in which case a ratio > 1.0 is a real,
	// expected result (the chain is stretched past natural length, with even less rotational leverage than
	// "fully extended"), not a numerical edge case. Only floor at 0, no upper clamp.
	const double CurrentChainLength = ChainAxis.Size();
	const double StretchRatio = (MaxChainLength > UE_DOUBLE_SMALL_NUMBER) ? FMath::Max(CurrentChainLength / MaxChainLength, 0.0) : 0.0;

	// Fade the whole chain's rotation toward zero as it approaches full extension: unlike the per-body
	// angle compression above, there's no useful bounded correction to preserve here -- a fully-stretched
	// limb has ~zero leverage to move its elbow/knee via axis rotation, so fading to zero is correct.
	// Same reversed-threshold safety as the angle fade: a degenerate pair degrades to a hard cutoff.
	const double EffectiveStretchFadeEndRatio = FMath::Max(StretchFadeEndRatio, StretchFadeStartRatio);
	const double StretchFadeRange = FMath::Max(EffectiveStretchFadeEndRatio - StretchFadeStartRatio, UE_DOUBLE_SMALL_NUMBER);
	const double StretchFadeAlpha = 1.0 - FMath::Clamp((StretchRatio - StretchFadeStartRatio) / StretchFadeRange, 0.0, 1.0);

	double TotalWeight = 0.0;
	double TotalAngle = 0.0;
	for (const FPoleBodyCache& PoleBody : PoleBodies)
	{
		if (!PoleSettings.IsValidIndex(PoleBody.SettingsIdx))
		{
			continue;
		}

		const FIKRelativePoleVectorSettings& BodySettings = PoleSettings[PoleBody.SettingsIdx];
		const double BodyRadius = PoleBody.BaseRadius * BodySettings.SphereScale;
		if (FMath::IsNearlyZero(BodyRadius))
		{
			continue;
		}

		const FTransform& PoleBoneTfm = InOutTargetGlobalPose[PoleBody.BoneIdx];
		const FVector SphereLoc = PoleBoneTfm.TransformPosition(BodySettings.SphereOffset);
		const FVector SphereOriginVec = SphereLoc - ChainOriginLoc;
		const FVector SpherePoleVec = FVector::VectorPlaneProject(SphereOriginVec, TargetChainAxisNorm);

		// TODO: Potentially blend/early-out when pole vec is much smaller than sphere radius

		FRelativeBodyVolumeShape PoleShape;
		PoleShape.ShapeType = ERelativeBodyVolumeShapeType::Sphere;
		PoleShape.Offset = BodySettings.SphereOffset;
		PoleShape.ScaleSize = FVector(BodyRadius);

		const FVector IsectDelta = GetIntersectDelta(PoleBoneTfm, PoleShape, IntersectBodySkelIdx, IntersectVolumes, InOutTargetGlobalPose);
		const FVector PoleDelta = FVector::VectorPlaneProject(IsectDelta, TargetChainAxisNorm);
		if (PoleDelta.IsNearlyZero())
		{
			continue;
		}

		const FVector DesiredLoc = SpherePoleVec + PoleDelta;

		const FVector PoleNorm = SpherePoleVec.GetSafeNormal();
		const FVector RotDir = FVector::CrossProduct(TargetChainAxisNorm, PoleNorm);

		const FVector DesiredNorm = DesiredLoc.GetSafeNormal();
		const double Angle = FMath::Atan2(FVector::DotProduct(DesiredNorm, RotDir), FVector::DotProduct(DesiredNorm, PoleNorm));

		// Compress the required angle above FadeStartAngleDeg so it saturates at EffectiveFadeEndAngleDeg
		// instead of growing toward the unstable atan2 branch-cut at 180: maps [FadeStartAngleDeg, 180]
		// onto [FadeStartAngleDeg, EffectiveFadeEndAngleDeg]. Large angles still get a bounded, safe
		// correction this way, rather than being faded out to no correction at all.
		// FadeStart/FadeEnd are independently user-editable (no cross-property min/max), so a reversed
		// pair (End <= Start) must degrade to a safe hard clamp at Start rather than flip the ratio's
		// sign -- otherwise End<Start can leave this fully inactive for every angle (e.g. Start=180
		// makes (AbsAngleDeg-Start) <= 0 always).
		const double AbsAngleDeg = FMath::Abs(FMath::RadiansToDegrees(Angle));
		const double EffectiveFadeEndAngleDeg = FMath::Max(FadeEndAngleDeg, FadeStartAngleDeg);
		double MappedAbsAngleDeg = AbsAngleDeg;
		if (AbsAngleDeg > FadeStartAngleDeg)
		{
			const double InputRange = FMath::Max(180.0 - FadeStartAngleDeg, UE_DOUBLE_SMALL_NUMBER);
			const double OutputRange = EffectiveFadeEndAngleDeg - FadeStartAngleDeg;
			const double CompressAlpha = FMath::Clamp((AbsAngleDeg - FadeStartAngleDeg) / InputRange, 0.0, 1.0);
			MappedAbsAngleDeg = FadeStartAngleDeg + CompressAlpha * OutputRange;
		}
		const double MappedAngle = FMath::DegreesToRadians(MappedAbsAngleDeg) * FMath::Sign(Angle);

		TotalAngle += MappedAngle;
		TotalWeight += 1.0;
	}

	if (!FMath::IsNearlyZero(TotalWeight) && !FMath::IsNearlyZero(StretchFadeAlpha))
	{
		// Get all child local bone transforms
		const TArray<FTransform> AllChildrenInputLocalTransforms = TargetSkeleton.GetLocalTransformsOfMultipleBones(AllChildrenWithinChain, InOutTargetGlobalPose);

		const double BlendAngle = TotalAngle * BlendAlpha * StretchFadeAlpha;
		const FQuat Rotation(TargetChainAxisNorm, BlendAngle / TotalWeight);

		// rotate the base of the chain to match the pole vectors
		FTransform& BaseOfChain = InOutTargetGlobalPose[ChainStartIdx];
		BaseOfChain.SetRotation(Rotation * BaseOfChain.GetRotation());

		// Update changes to children of the chain
		TargetSkeleton.UpdateGlobalTransformsOfMultipleBones(AllChildrenWithinChain, AllChildrenInputLocalTransforms, InOutTargetGlobalPose);
	}

	if (OutDebugPoleTfms)
	{
		for (const FPoleBodyCache& PoleBody : PoleBodies)
		{
			if (!PoleSettings.IsValidIndex(PoleBody.SettingsIdx))
			{
				continue;
			}

			const FIKRelativePoleVectorSettings& BodySettings = PoleSettings[PoleBody.SettingsIdx];
			const double BodyRadius = PoleBody.BaseRadius * BodySettings.SphereScale;
			const FTransform& PoleBoneTfm = InOutTargetGlobalPose[PoleBody.BoneIdx];
			OutDebugPoleTfms->Emplace(static_cast<float>(BodyRadius), FTransform(PoleBoneTfm.GetRotation(), PoleBoneTfm.TransformPosition(BodySettings.SphereOffset)));
		}
	}
}

FVector FPoleVectorChainCache::GetIntersectDelta(
	const FTransform& PoleBoneTfm,
	const FRelativeBodyVolumeShape& PoleShape,
	const TArray<int32>& IntersectBodySkelIdx,
	const FRelativeNodeVolumesContainer& IntersectVolumes,
	const TArray<FTransform>& TargetGlobalPose) const
{
	FVector TotalDelta = FVector::ZeroVector;
	for (int32 BodyIdx = 0; BodyIdx < IntersectBodySkelIdx.Num(); ++BodyIdx)
	{
		const int32 BodyPoseIdx = IntersectBodySkelIdx[BodyIdx];
		if (BodyPoseIdx == INDEX_NONE)
		{
			continue;
		}

		const FTransform& BodyTfm = TargetGlobalPose[BodyPoseIdx];
		for (const FRelativeBodyVolumeShape& BodyVol : IntersectVolumes.GetNodeVolumes(BodyIdx))
		{
			FVector DeltaDir = FVector::ZeroVector;
			FVector PoleClosestPoint, BodyClosestPoint;
			const double Dist = FRelativeBodyVolumeHelpers::GetClosestPointsWithDelta(PoleClosestPoint, BodyClosestPoint, DeltaDir, PoleBoneTfm, PoleShape, BodyTfm, BodyVol);
			if (Dist > 0.0)
			{
				TotalDelta += DeltaDir * Dist;
			}
		}
	}

	return TotalDelta;
}

}
