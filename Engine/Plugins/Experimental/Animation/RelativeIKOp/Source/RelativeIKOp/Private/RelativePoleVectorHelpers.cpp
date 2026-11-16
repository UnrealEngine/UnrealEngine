// Copyright Epic Games, Inc. All Rights Reserved.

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
	TArray<FTransform>& InOutTargetGlobalPose,
	TArray<TTuple<float,FTransform>>* OutDebugPoleTfms) const
{
	const FVector TargetChainAxisNorm = GetChainAxisNormalized(InOutTargetGlobalPose);
	const FVector ChainOriginLoc = InOutTargetGlobalPose[ChainStartIdx].GetLocation();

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

		// Fade out as the required angle grows: large angles are both a visually jarring whole-chain
		// twist and sit close to atan2's branch cut, where per-frame noise in the intersection direction
		// can flip the computed angle's sign -- exactly where the rotation is already largest.
		// FadeStart/FadeEnd are independently user-editable (no cross-property min/max), so a reversed
		// pair (End <= Start) must degrade to a safe hard cutoff at Start rather than flip the ratio's
		// sign -- otherwise End<Start can leave the fade fully inactive for every angle (e.g. Start=180
		// makes (AbsAngleDeg-Start) <= 0 always, so the fade would never engage at all).
		const double AbsAngleDeg = FMath::Abs(FMath::RadiansToDegrees(Angle));
		const double EffectiveFadeEndAngleDeg = FMath::Max(FadeEndAngleDeg, FadeStartAngleDeg);
		const double FadeRange = FMath::Max(EffectiveFadeEndAngleDeg - FadeStartAngleDeg, UE_DOUBLE_SMALL_NUMBER);
		const double AngleFadeAlpha = 1.0 - FMath::Clamp((AbsAngleDeg - FadeStartAngleDeg) / FadeRange, 0.0, 1.0);
		if (FMath::IsNearlyZero(AngleFadeAlpha))
		{
			continue;
		}

		// TotalWeight must stay unfaded: it only governs each body's relative influence when averaging
		// directions across multiple contributing bodies. If fade scaled both numerator and denominator,
		// a single contributing body's fade would cancel out of TotalAngle/TotalWeight entirely.
		TotalAngle += Angle * AngleFadeAlpha;
		TotalWeight += 1.0;
	}

	if (!FMath::IsNearlyZero(TotalWeight))
	{
		// Get all child local bone transforms
		const TArray<FTransform> AllChildrenInputLocalTransforms = TargetSkeleton.GetLocalTransformsOfMultipleBones(AllChildrenWithinChain, InOutTargetGlobalPose);

		const double BlendAngle = TotalAngle * BlendAlpha;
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

FVector FPoleVectorChainCache::GetChainAxisNormalized(const TArray<FTransform>& GlobalPose) const
{
	const FVector ChainOrigin = GlobalPose[ChainStartIdx].GetLocation();
	const FVector ChainAxis = GlobalPose[ChainEndIdx].GetLocation() - ChainOrigin;
	return ChainAxis.GetSafeNormal();
}

}
