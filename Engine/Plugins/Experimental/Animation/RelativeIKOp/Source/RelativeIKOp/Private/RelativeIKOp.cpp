// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeIKOp.h"

#include "IKRigObjectVersion.h"
#include "IKRigDebugRendering.h"
#include "RelativeBodyAnimNotifies.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/SkeletalMeshComponent.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "Rig/Solvers/PointsToRotation.h"

#if WITH_EDITOR
#include "PrimitiveDrawingUtils.h"
#include "Engine/EngineTypes.h"
#endif

#define LOCTEXT_NAMESPACE "RelativeIKOp"


const UClass* FIKRetargetRelativeIKOpSettings::GetControllerType() const
{
	return UIKRetargetRelativeIKController::StaticClass();
}

void FIKRetargetRelativeIKOpSettings::CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom)
{
	static TArray<FName> PropertiesToIgnore = {"SourcePhysicsAsset", "TargetPhysicsAsset", "DomainBodies", "ContactBodies", "IntersectBodies"};
	FIKRetargetOpBase::CopyStructProperties(
		FIKRetargetRelativeIKOpSettings::StaticStruct(),
		InSettingsToCopyFrom,
		this,
		PropertiesToIgnore);
}

bool FIKRetargetRelativeIKOp::Initialize(
	const FIKRetargetProcessor& InProcessor,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	const FIKRetargetOpBase* InParentOp,
	FIKRigLogger& InLog)
{
	bIsInitialized = false;

	// this op requires a parent to supply an IK Rig
	if (!ensure(InParentOp))
	{
		return false;
	}

	// validate that an IK rig has been assigned
	const FIKRetargetRunIKRigOp* ParentRigOp = reinterpret_cast<const FIKRetargetRunIKRigOp*>(InParentOp);
	if (!ParentRigOp || ParentRigOp->Settings.IKRigAsset == nullptr)
	{
		InLog.LogWarning( FText::Format(
		LOCTEXT("MissingIKRig", "{0}, is missing an IK rig. No chains can be retargeted. "), FText::FromName(GetName())));
		return false;
	}

	SourcePhysicsAsset = Settings.SourcePhysicsAssetOverride;
	TargetPhysicsAsset = Settings.TargetPhysicsAssetOverride;

	if (!SourcePhysicsAsset || !TargetPhysicsAsset)
	{
		InLog.LogWarning( FText::Format(
		LOCTEXT("MissingPhysicsAssets", "{0}: Both Source and Target Physics Assets must be specified. "), FText::FromName(GetName())));
		return false;
	}

	UpdateCacheBoneChains(InProcessor, ParentRigOp);
	UpdateCacheSkelInfo(InSourceSkeleton, InTargetSkeleton);

	// Force update cache info if new anim montage found
	MontageInstance = nullptr;
	
	bIsInitialized = true;
	return bIsInitialized;
}

void FIKRetargetRelativeIKOp::Run(
	FIKRetargetProcessor& InProcessor,
	const double InDeltaTime,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
#if WITH_EDITOR
	ResetDebugInfo();
#endif //WITH_EDITOR
	
	if (InProcessor.IsIKForcedOff())
	{
		return;
	}

	if (!bIsInitialized || !MontageInstance || !CachedNotifyInfo)
	{
		return;
	}

	// TODO: Is this the correct way to get playtime (how to generalize to animseq-only notifies)
	float MontageTime = MontageInstance->GetPosition();
	float NotifyTime = MontageTime - NotifyAnimStart;
	if (NotifyTime < 0.0f || MontageTime > NotifyAnimEnd)
	{
		return;
	}

	int32 NumBodies = CachedNotifyInfo->BodyPairs.Num();
	int32 SampleIdx = FMath::Min(static_cast<int32>(NotifyTime * SampleRate), CachedNotifyInfo->NumSamples-1);
	int32 FramePairIdx = NumBodies * SampleIdx;

	FDebugRelativeIKDrawInfo LocalDebugInfo;
	
#if WITH_EDITOR
	LocalDebugInfo.SourcePairVerts.Reserve(CachedNotifyInfo->bBodyPairsIsParentDominates.Num());
	LocalDebugInfo.TargetPairVerts.Reserve(CachedNotifyInfo->bBodyPairsIsParentDominates.Num());

	TArray<FDebugRelativeTargetPairSpace> LocalTargetPairSpaces;
	LocalTargetPairSpaces.SetNum(CachedNotifyInfo->BodyPairs.Num());
#endif //WITH_EDITOR

	const double SourceScale = InProcessor.GetSourceScaleFactor();
	const double InvSourceScale = (Settings.bIgnoreSourceScale) ? 1.0 / InProcessor.GetSourceScaleFactor() : 1.0;

	const FTransform SourceScaleTfm(FQuat::Identity, FVector::Zero(), FVector(SourceScale));
	const FTransform InvScaleTfm(FQuat::Identity, FVector::Zero(), FVector(InvSourceScale));
	
	FIKRigGoalContainer& GoalContainer = InProcessor.GetIKRigGoalContainer();
	TArray<FIKRigGoal>& IKGoals = GoalContainer.GetGoalArray();

	CacheChainLengthMap.Reset();
	CacheChainStartMap.Reset();
	
	const double RetargetContactAlpha = FMath::Clamp(Settings.RetargetContactAlpha, 0.0, 1.0);
	const double RetargetSpringAlpha = FMath::Clamp(Settings.RetargetSpringAlpha, 0.0, 1.0);
	// Get pair target body verts and weights
	for (int PairIdx = 0; PairIdx < CachedNotifyInfo->bBodyPairsIsParentDominates.Num(); ++PairIdx)
	{
		// TODO: Allow selecting a subset of body pairs in retargeter
		FrameBoneWeights[2*PairIdx] = 0;
		FrameBoneWeights[2*PairIdx + 1] = 0;
		
		FName SourcePrimaryBone = CachedNotifyInfo->BodyPairs[2*PairIdx];
		FName SourceOtherBone = CachedNotifyInfo->BodyPairs[2*PairIdx + 1];

		FName TargetPrimaryBone = ApplyBodyMap(SourcePrimaryBone);
		FName TargetOtherBone = ApplyBodyMap(SourceOtherBone);

		// TODO: Early-out if missing body in current source/target PhysAsset
		// Check this in update?
		if (TargetPrimaryBone == NAME_None || TargetOtherBone == NAME_None)
		{
			continue;
		}

		if (!CacheSourceSkelIndices.Contains(SourcePrimaryBone) || !CacheSourceSkelIndices.Contains(SourceOtherBone))
		{
			continue;
		}

		int32 SourcePrimaryPoseIdx = CacheSourceSkelIndices[SourcePrimaryBone];
		int32 SourceOtherPoseIdx = CacheSourceSkelIndices[SourceOtherBone];

		// ---- TESTING ONLY - Flip these once notify baking is rotation invariant
		FTransform SourcePrimaryBodyRot = GetBodyRotation(SourcePhysicsAsset, SourcePrimaryBone);
		FTransform SourceOtherBodyRot = GetBodyRotation(SourcePhysicsAsset, SourceOtherBone);
		FTransform TargetPrimaryBodyRot = (Settings.bTestBodyRotInvariance) ? FTransform::Identity : SourcePrimaryBodyRot.Inverse() * GetBodyRotation(TargetPhysicsAsset, TargetPrimaryBone);
		FTransform TargetOtherBodyRot = (Settings.bTestBodyRotInvariance) ? FTransform::Identity : SourceOtherBodyRot.Inverse() * GetBodyRotation(TargetPhysicsAsset, TargetOtherBone);
		
		// Compute source transforms and source-space vertex distance
		const FVector3f& LocalPrimaryVert = CachedNotifyInfo->BodyPairsLocalReference[FramePairIdx + 2*PairIdx];
		// TODO: Swap and clean these up if we bake in rot invaraint space
		// FTransform SourcePrimaryBodyTfm = GetBodyTransformInvariant(SourcePhysicsAsset, SourcePrimaryBone) * SourceScaleTfm;
		FTransform SourcePrimaryBodyTfm = SourcePrimaryBodyRot * GetBodyTransformInvariant(SourcePhysicsAsset, SourcePrimaryBone) * SourceScaleTfm;
		FTransform SourcePrimaryCompTfm = SourcePrimaryBodyTfm * InSourceGlobalPose[SourcePrimaryPoseIdx] * InvScaleTfm;
		FVector SourcePrimaryCompV = SourcePrimaryCompTfm.TransformPosition(FVector(LocalPrimaryVert));

		const FVector3f& LocalOtherVert = CachedNotifyInfo->BodyPairsLocalReference[FramePairIdx + 2*PairIdx + 1];
		FTransform SourceOtherBodyTfm = SourceOtherBodyRot * GetBodyTransformInvariant(SourcePhysicsAsset, SourceOtherBone) * SourceScaleTfm;
		FTransform SourceOtherCompTfm = SourceOtherBodyTfm * InSourceGlobalPose[SourceOtherPoseIdx] * InvScaleTfm;
		FVector SourceOtherCompV = SourceOtherCompTfm.TransformPosition(FVector(LocalOtherVert));

		double SourceVDist = FVector::Distance(SourcePrimaryCompV, SourceOtherCompV);
		double LinearWeight = FMath::Clamp(1.0 - (SourceVDist / Settings.DistanceThreshold), 0.0, 1.0);
		double Weight = GetDistanceWeight(SourceVDist, Settings.DistanceThreshold, Settings.DistanceFade);

		// Compute Source pair verts as represented in alternate pair body local space
		FVector SourcePrimaryOtherV = SourceOtherCompTfm.InverseTransformPosition(SourcePrimaryCompV);
		FVector SourceOtherPrimaryV = SourcePrimaryCompTfm.InverseTransformPosition(SourceOtherCompV);

		// Get average of retarget verts
		int32 TargetPrimaryPoseIdx = CacheTargetSkelIndices[TargetPrimaryBone];
		int32 TargetOtherPoseIdx = CacheTargetSkelIndices[TargetOtherBone];
		// TODO: Swap and clean these up if we bake in rot invaraint space
		// FTransform TargetPrimaryBodyTfm = GetBodyTransformInvariant(TargetPhysicsAsset, TargetPrimaryBone);
		FTransform TargetPrimaryBodyTfm = SourcePrimaryBodyRot * TargetPrimaryBodyRot * GetBodyTransformInvariant(TargetPhysicsAsset, TargetPrimaryBone);
		FTransform TargetOtherBodyTfm = SourceOtherBodyRot * TargetOtherBodyRot * GetBodyTransformInvariant(TargetPhysicsAsset, TargetOtherBone);

		FTransform TargetPrimaryCompTfm = TargetPrimaryBodyTfm * OutTargetGlobalPose[TargetPrimaryPoseIdx];
		FTransform TargetOtherCompTfm = TargetOtherBodyTfm * OutTargetGlobalPose[TargetOtherPoseIdx];

		//TODO: Play with/think about offset strategy for these points
		FVector TargetPrimaryCompV_P = TargetPrimaryCompTfm.TransformPosition(FVector(LocalPrimaryVert));
		FVector TargetPrimaryCompV_O = TargetOtherCompTfm.TransformPosition(SourcePrimaryOtherV);
		FVector TargetPrimaryBoneOffset = OutTargetGlobalPose[TargetPrimaryPoseIdx].GetTranslation() - TargetPrimaryCompV_P;

		FVector TargetOtherCompV_O = TargetOtherCompTfm.TransformPosition(FVector(LocalOtherVert));
		FVector TargetOtherCompV_P = TargetPrimaryCompTfm.TransformPosition(SourceOtherPrimaryV);
		FVector TargetOtherBoneOffset = OutTargetGlobalPose[TargetOtherPoseIdx].GetTranslation() - TargetOtherCompV_O;

		// double SpringAlpha = (Settings.bTestDistContactAlpha) ? Weight : RetargetSpringAlpha;
		FVector TargetRelativeToPrimaryV = FMath::Lerp(TargetPrimaryCompV_P,TargetOtherCompV_P, RetargetSpringAlpha);
		FVector TargetRelativeToOtherV = FMath::Lerp(TargetPrimaryCompV_O,TargetOtherCompV_O, RetargetSpringAlpha);

		// double TargetVDist = FVector::Distance(TargetRelativeToPrimaryV, TargetRelativeToOtherV);
		// double TargetDRat = FMath::Min(1.0, 2.0 * FMath::Min(SourceVDist/TargetVDist, TargetVDist/SourceVDist));
		
		FVector RelativePrimaryOffset = TargetPrimaryCompV_P - TargetRelativeToPrimaryV;
		FVector RelativeOtherOffset = TargetOtherCompV_O - TargetRelativeToOtherV;

		// TODO: Should Eventually remove testing setup (keep dist weighting or drop it)
		bool bDistanceWeighting = CachedNotifyInfo->bBodyPairsIsParentDominates[PairIdx] && Settings.bTestDistContactAlpha;
		
		FDoubleInterval FeasibleRange(0.0, 1.0);
		UpdateCacheChainInfo(OutTargetGlobalPose, TargetOtherBone);
		if (bDistanceWeighting)
		{
			// TODO: Experiment with bi-directional distance weighting when Primary/Other can both move
			ComputeFeasibilityRange(FeasibleRange, TargetOtherBone, RelativeOtherOffset + TargetOtherBoneOffset, TargetRelativeToOtherV, TargetRelativeToPrimaryV);
		}

		double FeasibilityWeight = FMath::Lerp(FeasibleRange.Min, FeasibleRange.Max, LinearWeight);
		double ContactAlpha = (bDistanceWeighting) ? FeasibilityWeight : RetargetContactAlpha;
		FVector WeightedTarget = FMath::Lerp(TargetRelativeToOtherV, TargetRelativeToPrimaryV, ContactAlpha);

		FVector WeightedTargetPrimary = WeightedTarget + RelativePrimaryOffset;
		FVector WeightedTargetOther = WeightedTarget + RelativeOtherOffset;
		
		FrameBoneTargets[2*PairIdx] = WeightedTargetPrimary + TargetPrimaryBoneOffset;
		FrameBoneTargets[2*PairIdx + 1] = WeightedTargetOther + TargetOtherBoneOffset;

		FrameBoneWeights[2*PairIdx] = Weight;
		FrameBoneWeights[2*PairIdx + 1] = Weight;

#if WITH_EDITOR
		// Debug draw verts
		if (Settings.bEnableDebugDraw)
		{
			LocalDebugInfo.SourcePairVerts.Add(TTuple<FVector,FVector>(SourcePrimaryCompV, SourceOtherCompV));
			if (Settings.DrawTargetPairBones.Contains(TargetPrimaryBone))
			{
				LocalDebugInfo.TargetPairVerts.Add(TTuple<FVector,FVector>(TargetPrimaryCompV_P, TargetOtherCompV_O));
				LocalDebugInfo.TargetPairVerts.Add(TTuple<FVector,FVector>(TargetPrimaryCompV_O, TargetOtherCompV_P));
			}
			
			LocalTargetPairSpaces[2*PairIdx] = FDebugRelativeTargetPairSpace{WeightedTargetPrimary, TargetRelativeToOtherV+RelativePrimaryOffset, TargetRelativeToPrimaryV+RelativePrimaryOffset, FeasibleRange};
			LocalTargetPairSpaces[2*PairIdx+1] = FDebugRelativeTargetPairSpace{WeightedTargetOther, TargetRelativeToOtherV+RelativeOtherOffset, TargetRelativeToPrimaryV+RelativeOtherOffset, FeasibleRange};
		}
#endif //WITH_EDITOR
	}
	
	LocalDebugInfo.TargetGoals.Reserve(CacheSourceBodyEffectVertIdx.Num());
	// Update bone goals to relative IK positions
	for (int EffectIdx = 0; EffectIdx < CacheSourceBodyEffectVertIdx.Num(); ++ EffectIdx)
	{
		TArray<int32>& EffectIndices = CacheSourceBodyEffectVertIdx[EffectIdx];
		if (EffectIndices.IsEmpty())
		{
			continue;
		}

		FName SourceBoneName = CacheSourceEffectBones[EffectIdx];
		FName TargetBoneName = ApplyBodyMap(SourceBoneName);
		// HACK: Quick and dirty goal-by-bone find
		FIKRigGoal* IKGoal = IKGoals.FindByPredicate([TargetBoneName](const FIKRigGoal& Other){return Other.BoneName == TargetBoneName;});
		if (!IKGoal)
		{
			continue;
		}

		double TotalWeight = 0;
		FVector GoalPoint = FVector::ZeroVector;

#if WITH_EDITOR
		if (Settings.bEnableDebugDraw)
		{
			LocalDebugInfo.TargetGoals.AddDefaulted();
			LocalDebugInfo.TargetGoals.Last().Goal = FVector::ZeroVector;
		}
#endif //WITH_EDITOR

		double MaxWeight = 0;
		for (int Index : EffectIndices)
		{
			// if (MaxWeight < FrameBoneWeights[Index])
			// {
			// 	MaxWeight = FrameBoneWeights[Index];
			// 	GoalPoint = FrameBoneTargets[Index];
			// }
			GoalPoint += FrameBoneWeights[Index] * FrameBoneTargets[Index];
			TotalWeight += FrameBoneWeights[Index];

#if WITH_EDITOR
			if (Settings.bEnableDebugDraw)
			{
				LocalDebugInfo.TargetGoals.Last().PairTargets.Add(FrameBoneTargets[Index]);
				LocalDebugInfo.PairContrib.Emplace(LocalTargetPairSpaces[Index]);
			}
#endif //WITH_EDITOR
		}

		
		if (!FMath::IsNearlyZero(TotalWeight))
		{
			GoalPoint /= TotalWeight;
#if WITH_EDITOR
			if (Settings.bEnableDebugDraw)
			{
				LocalDebugInfo.TargetGoals.Last().Goal = GoalPoint;
			}
#endif // WITH_EDITOR
			
			// TODO: Play with total weight functions to alpha goal
			float GoalAlpha = FMath::Min(1.0f, static_cast<float>(TotalWeight*FMath::Clamp(Settings.ContributionSumWeight, 0.0f, 1.0f)));
			IKGoal->bEnabled = true;
			IKGoal->Position = GoalPoint;
			IKGoal->PositionAlpha = GoalAlpha;
			IKGoal->PositionSpace = EIKRigGoalSpace::Component;

			// Sphere-capsule intersection goal deltas
			if (Settings.bTestIntersectionFixup)
			{
				FKShapeElem* BoneShape = FindBodyShape(TargetPhysicsAsset, TargetBoneName);
				double BoneRadius = CalcShapeSmallRadius(BoneShape);
				if (FMath::IsNearlyZero(BoneRadius))
				{
					continue;
				}
				
				for (FName BodyName : Settings.IntersectBodies)
				{
					if (TargetBoneName == BodyName)
					{
						continue;
					}
					
					if (!CacheTargetSkelIndices.Contains(BodyName))
					{
						continue;
					}
					
					int32 BodyPoseIdx = CacheTargetSkelIndices[BodyName];
					FTransform BodyTfm = OutTargetGlobalPose[BodyPoseIdx];
					FKShapeElem* ShapeElem = FindBodyShape(TargetPhysicsAsset, BodyName);
					if (!ShapeElem)
					{
						continue;
					}

					FVector DeltaDir = FVector::ZeroVector;
					double Dist = CalcIntersectionDelta(GoalPoint, BoneRadius, BodyTfm, ShapeElem, DeltaDir);
					if (Dist > 0.0)
					{
						IKGoal->Position += Dist * DeltaDir;
					}
				}

#if WITH_EDITOR
				if (Settings.bEnableDebugDraw)
				{
					LocalDebugInfo.TestSpheres.Emplace(IKGoal->Position, BoneRadius);
				}
#endif //WITH_EDITOR
			}
		}
	}

#if WITH_EDITOR
	if (Settings.bEnableDebugDraw)
	{
		FScopeLock ScopeLock(&DebugDataMutex);

		DebugDrawInfo.TargetGoals = LocalDebugInfo.TargetGoals;
		DebugDrawInfo.PairContrib = LocalDebugInfo.PairContrib;
		DebugDrawInfo.SourcePairVerts = LocalDebugInfo.SourcePairVerts;
		DebugDrawInfo.TargetPairVerts = LocalDebugInfo.TargetPairVerts;
		DebugDrawInfo.TestSpheres = LocalDebugInfo.TestSpheres;

		DebugDrawInfo.SourceBodyTfms.Reset(CacheSourceEffectBones.Num());
		DebugDrawInfo.TargetBodyTfms.Reset(CacheSourceEffectBones.Num());
		for (FName SourceBoneName : CacheSourceEffectBones)
		{
			FName TargetBoneName = ApplyBodyMap(SourceBoneName);
			if (!CacheSourceSkelIndices.Contains(SourceBoneName) || !CacheTargetSkelIndices.Contains(TargetBoneName))
			{
				continue;
			}
			
			int32 SourcePoseIdx = CacheSourceSkelIndices[SourceBoneName];
			FTransform SourceBodyRot = (Settings.bTestBodyRotInvariance) ? FTransform::Identity : GetBodyRotation(SourcePhysicsAsset, SourceBoneName);
			FTransform SourceBodyTfm = SourceBodyRot * GetBodyTransformInvariant(SourcePhysicsAsset, SourceBoneName) * SourceScaleTfm;
			FTransform SourceBodyCompTfm = SourceBodyTfm * InSourceGlobalPose[SourcePoseIdx];
			DebugDrawInfo.SourceBodyTfms.Add(SourceBodyCompTfm);
			
			int32 TargetPoseIdx = CacheTargetSkelIndices[TargetBoneName];
			FTransform TargetBodyRot = (Settings.bTestBodyRotInvariance) ? FTransform::Identity :GetBodyRotation(TargetPhysicsAsset, TargetBoneName);
			FTransform TargetBodyTfm = TargetBodyRot * GetBodyTransformInvariant(TargetPhysicsAsset, TargetBoneName);
			FTransform TargetBodyCompTfm = TargetBodyTfm * OutTargetGlobalPose[TargetPoseIdx];
			DebugDrawInfo.TargetBodyTfms.Add(TargetBodyCompTfm);
		}

		DebugDrawInfo.TargetIntersectTfms.Reset(Settings.IntersectBodies.Num());
		for (FName BodyName : Settings.IntersectBodies)
		{
			if (!CacheTargetSkelIndices.Contains(BodyName))
			{
				continue;
			}
			
			int32 TargetPoseIdx = CacheTargetSkelIndices[BodyName];
			DebugDrawInfo.TargetIntersectTfms.Add(OutTargetGlobalPose[TargetPoseIdx]);
		}
	}
#endif
}

FName FIKRetargetRelativeIKOp::ApplyBodyMap(FName BodyName)
{
	if (Settings.BodyMapping.IsEmpty() || !Settings.BodyMapping.Contains(BodyName))
	{
		return BodyName;
	}

	return Settings.BodyMapping[BodyName];
}

void FIKRetargetRelativeIKOp::UpdateCacheChainInfo(const TArray<FTransform>& TargetPose, FName BoneName)
{
	if (!CacheBoneChains.Contains(BoneName))
	{
		return;
	}

	if (CacheChainLengthMap.Contains(BoneName))
	{
		return;
	}

	TArray<FTransform> ChainTransforms;
	ChainTransforms.Reserve(CacheBoneChains[BoneName]->BoneIndices.Num());
	for (int32 BoneIdx : CacheBoneChains[BoneName]->BoneIndices)
	{
		ChainTransforms.Add(TargetPose[BoneIdx]);
	}

	CacheChainLengthMap.Emplace(BoneName, CacheBoneChains[BoneName]->GetChainLength(ChainTransforms));
	CacheChainStartMap.Emplace(BoneName, TargetPose[CacheBoneChains[BoneName]->BoneIndices[0]].GetTranslation());
}

void FIKRetargetRelativeIKOp::ComputeFeasibilityRange(FDoubleInterval& OutFeasibleRange, FName BoneName, FVector BoneChainOffset, FVector TargetRelativeToBoneV, FVector TargetRelativeToOpposeBoneV)
{
	OutFeasibleRange = {0.0, 1.0};
	if (!Settings.bTestFeasibilityWeight)
	{
		return;
	}

	if (!CacheChainLengthMap.Contains(BoneName))
	{
		return;
	}
	
			
	// FVector OffsetChainStart = ChainStartMap[OtherBone] - RelativeOtherOffset - TargetOtherBoneOffset;
	FVector OffsetChainStart = CacheChainStartMap[BoneName] - BoneChainOffset;
	// TODO: Better bias range
	double CheckRadius = FMath::Max(CacheChainLengthMap[BoneName] + Settings.FeasibilityLengthBias, 0.0);
			
	double ChainDistStart = FVector::Distance(TargetRelativeToBoneV, OffsetChainStart);
	double ChainDistEnd = FVector::Distance(TargetRelativeToOpposeBoneV, OffsetChainStart);

	bool UpperRange = ChainDistStart > ChainDistEnd; 
	if (FMath::Max(ChainDistStart, ChainDistEnd) <= CheckRadius)
	{
		OutFeasibleRange = FDoubleInterval(0.0,1.0);
	}
	else if (FMath::Min(ChainDistStart, ChainDistEnd) >= CheckRadius)
	{
		double RangePt = (UpperRange) ? 1.0 : 0.0;
		OutFeasibleRange = FDoubleInterval(RangePt,RangePt);
	}
	else
	{
		// Figure out alpha range of feasible points along contribution target line
		double RangePt = CalcLineSphereIntersect(OffsetChainStart, CheckRadius, TargetRelativeToBoneV, TargetRelativeToOpposeBoneV);
		double MinVal = (UpperRange) ? RangePt : 0.0;
		double MaxVal = (UpperRange) ? 1.0 : RangePt;

		OutFeasibleRange = FDoubleInterval(MinVal, MaxVal);
	}
}

double FIKRetargetRelativeIKOp::CalcLineSphereIntersect(const FVector& Center, double Radius, const FVector& StartPoint, const FVector& EndPoint)
{
	// NOTE: This function assumes two intersection points and returns positive ratio along line from start point
	FVector LineVec = EndPoint - StartPoint;
	FVector LocPt = StartPoint - Center;

	double a = LineVec.SquaredLength();
	double b = FVector::DotProduct(LineVec, LocPt);
	double c = LocPt.SquaredLength() - Radius*Radius;

	return (-b + FMath::Sqrt(b*b - a*c)) / a;
}

double FIKRetargetRelativeIKOp::CalcIntersectionDelta(const FVector& TargetPoint, double TargetRadius, const FTransform& ShapeTfm, FKShapeElem* ShapeElem, FVector& OutDeltaDir)
{
	if (!ShapeElem)
	{
		return -1.0;
	}

	float Dist = 0.0f;
	FVector ClosestPoint;
	switch (ShapeElem->GetShapeType())
	{
	case EAggCollisionShape::Sphere:
		{
			FKSphereElem* SphereElem = static_cast<FKSphereElem*>(ShapeElem);
			Dist = SphereElem->GetClosestPointAndNormal(TargetPoint, ShapeTfm, ClosestPoint, OutDeltaDir);
			break;
		}

	case EAggCollisionShape::Sphyl:
		{
			FKSphylElem* CapsuleElem = static_cast<FKSphylElem*>(ShapeElem);
			Dist = CapsuleElem->GetClosestPointAndNormal(TargetPoint, ShapeTfm, ClosestPoint, OutDeltaDir);
			break;
		}

	default:
		{
			return -1.0;
		}
	}

	return TargetRadius - Dist;
}

double FIKRetargetRelativeIKOp::CalcShapeSmallRadius(FKShapeElem* ShapeElem)
{
	switch (ShapeElem->GetShapeType())
	{
	case EAggCollisionShape::Sphere:
		{
			FKSphereElem* SphereElem = static_cast<FKSphereElem*>(ShapeElem);
			return SphereElem->Radius;
		}

	case EAggCollisionShape::Sphyl:
		{
			FKSphylElem* CapsuleElem = static_cast<FKSphylElem*>(ShapeElem);
			return CapsuleElem->Radius;
		}

	default:
		{
			return 0.0;
		}
	}
}

double FIKRetargetRelativeIKOp::CalcShapeAvgRadius(FKShapeElem* ShapeElem)
{
	switch (ShapeElem->GetShapeType())
	{
	case EAggCollisionShape::Sphere:
		{
			FKSphereElem* SphereElem = static_cast<FKSphereElem*>(ShapeElem);
			return SphereElem->Radius;
		}

	case EAggCollisionShape::Sphyl:
		{
			FKSphylElem* CapsuleElem = static_cast<FKSphylElem*>(ShapeElem);
			return CapsuleElem->Radius + 0.25*CapsuleElem->Length;
		}

	default:
		{
			return 0.0;
		}
	}
}

FTransform FIKRetargetRelativeIKOp::CalcReferenceShapeScale3D(FKShapeElem* ShapeElem)
{
	FTransform ElementScale3D = FTransform::Identity;
	switch (ShapeElem->GetShapeType())
	{
	case EAggCollisionShape::Sphere:
		{
			FKSphereElem* SphereElem = static_cast<FKSphereElem*>(ShapeElem);
			ElementScale3D.SetScale3D(FVector(SphereElem->Radius));
			break;
		}

	case EAggCollisionShape::Box:
		{
			FKBoxElem* BoxElem = static_cast<FKBoxElem*>(ShapeElem);
			ElementScale3D.SetScale3D(FVector(BoxElem->X, BoxElem->Y, BoxElem->Z));
			break;
		}

	case EAggCollisionShape::Sphyl:
		{
			FKSphylElem* CapsuleElem = static_cast<FKSphylElem*>(ShapeElem);
			ElementScale3D.SetScale3D(FVector(CapsuleElem->Radius,CapsuleElem->Radius,CapsuleElem->Length * 0.5f + CapsuleElem->Radius));
			break;
		}

	case EAggCollisionShape::Convex:
		{
			UE_LOG(LogAnimation, Warning, TEXT("Unsupported: Shape is a Convex"));
			break;
		}
	default:
		{
			UE_LOG(LogAnimation, Warning, TEXT("Unknown or unsupported shape type"));
			break;
		}
	}
	
	ensure(!FMath::IsNearlyZero(ElementScale3D.GetDeterminant()));
	
	return ElementScale3D;
}

FTransform FIKRetargetRelativeIKOp::GetBodyRotation(const UPhysicsAsset* PhysAsset, FName BoneName)
{
	FKShapeElem* ShapeElem = FindBodyShape(PhysAsset, BoneName);
	if (!ShapeElem)
	{
		return FTransform::Identity;
	}
	
	FTransform BodyTransform = ShapeElem->GetTransform();
	return FTransform(BodyTransform.GetRotation());
}

FTransform FIKRetargetRelativeIKOp::GetBodyTransformInvariant(const UPhysicsAsset* PhysAsset, FName BoneName)
{
	FKShapeElem* ShapeElem = FindBodyShape(PhysAsset, BoneName);
	if (!ShapeElem)
	{
		return FTransform::Identity;
	}
	
	FTransform BodyTransform = ShapeElem->GetTransform();
	FTransform BodyRotInv(BodyTransform.GetRotation().Inverse());
	FTransform ElementScale3D = CalcReferenceShapeScale3D(ShapeElem);
	return BodyRotInv * ElementScale3D * BodyTransform;
}

FKShapeElem* FIKRetargetRelativeIKOp::FindBodyShape(const UPhysicsAsset* PhysAsset, FName BoneName)
{
	int32 BodyIdx = PhysAsset->FindBodyIndex(BoneName);
	if (BodyIdx == INDEX_NONE)
	{
		UE_LOG(LogAnimation, Warning, TEXT("No body index found: %s"), *BoneName.ToString());
		return nullptr;
	}
	return PhysAsset->SkeletalBodySetups[BodyIdx]->AggGeom.GetElement(0);
}

double FIKRetargetRelativeIKOp::GetDistanceWeight(double Distance, double DistThreshold, double ScalarFade)
{
	double Barrier = -(DistThreshold-Distance)*FMath::Max(DistThreshold-Distance, 0.0f) * FMath::Log2(Distance / DistThreshold);
	return Barrier / (Barrier + ScalarFade); 
}

void FIKRetargetRelativeIKOp::AnimGraphPreUpdateMainThread(USkeletalMeshComponent& SourceMeshComponent, USkeletalMeshComponent& TargetMeshComponent)
{
	FAnimMontageInstance* OldMontageInstance = MontageInstance;
	MontageInstance = nullptr;
	if (!bIsInitialized)
	{
		return;
	}

	const UAnimInstance* SourceAnimInstance = SourceMeshComponent.GetAnimInstance();
	if (!SourceAnimInstance)
	{
		return;
	}

	// TODO: Does this caching work?
	MontageInstance = SourceAnimInstance->GetActiveMontageInstance();
	if (MontageInstance == OldMontageInstance)
	{
		return;
	}
	
	PreUpdateRelativeIKNotifyInfo();
}

void FIKRetargetRelativeIKOp::UpdateCacheBoneChains(const FIKRetargetProcessor& InProcessor, const FIKRetargetRunIKRigOp* ParentRigOp)
{
	CacheBoneChains.Reset();

	// TODO: This is a reinit case from parent (need to handle appropriately)
	// Cache resolved chains in target map by goal bone
	TArray<FName> RequiredChains = ParentRigOp->GetRequiredTargetChains();
	const FRetargeterBoneChains& RetargetBoneChains = InProcessor.GetBoneChains();
	
	for (FName Chain : RequiredChains)
	{
		const FResolvedBoneChain* BoneChain = RetargetBoneChains.GetResolvedBoneChainByName(Chain, ERetargetSourceOrTarget::Target, ParentRigOp->Settings.IKRigAsset);
		if (!BoneChain)
		{
			continue;
		}

		CacheBoneChains.Emplace(BoneChain->EndBone, BoneChain);
	}
}

void FIKRetargetRelativeIKOp::UpdateAllBoneMaps(FName SourceBoneName)
{
	FName TargetBoneName = ApplyBodyMap(SourceBoneName);
	
	int32 SourceIdx = SourceBoneNames.Find(SourceBoneName);
	int32 TargetIdx = TargetBoneNames.Find(TargetBoneName);

	if (SourceIdx == INDEX_NONE || TargetIdx == INDEX_NONE)
	{
		return;
	}

	CacheSourceSkelIndices.Emplace(SourceBoneName, SourceIdx);
	CacheTargetSkelIndices.Emplace(TargetBoneName, TargetIdx);
}

void FIKRetargetRelativeIKOp::UpdateTargetBoneMap(FName TargetBoneName)
{
	int32 TargetIdx = TargetBoneNames.Find(TargetBoneName);

	if (TargetIdx == INDEX_NONE)
	{
		return;
	}
	
	CacheTargetSkelIndices.Emplace(TargetBoneName, TargetIdx);
}

void FIKRetargetRelativeIKOp::UpdateCacheSkelInfo(const FRetargetSkeleton& InSourceSkeleton, const FTargetSkeleton& InTargetSkeleton)
{
	SourceBoneNames = InSourceSkeleton.BoneNames;
	TargetBoneNames = InTargetSkeleton.BoneNames;
	
	for (FName SourceBodyName : Settings.DomainBodies)
	{
		UpdateAllBoneMaps(SourceBodyName);
	}

	for (FName SourceBodyName : Settings.ContactBodies)
	{
		UpdateAllBoneMaps(SourceBodyName);
	}

	for (FName TargetBodyName : Settings.IntersectBodies)
	{
		UpdateTargetBoneMap(TargetBodyName);
	}
}


void FIKRetargetRelativeIKOp::PreUpdateRelativeIKNotifyInfo()
{
	UpdateCacheNotifyInfo(nullptr, -1, -1);
	if (!MontageInstance)
	{
		return;
	}

	UAnimMontage* Montage = MontageInstance->Montage;
	if (!Montage)
	{
		return;
	}

	// HACK: Only grabs first physik dense notify
	for (const FSlotAnimationTrack& SlotTrack : Montage->SlotAnimTracks)
	{
		for (const FAnimSegment& Segment : SlotTrack.AnimTrack.AnimSegments)
		{
			const TObjectPtr<UAnimSequenceBase>& SeqRef = Segment.GetAnimReference();
			for (const FAnimNotifyEvent& NotifyEvent : SeqRef->Notifies)
			{
				URelativeBodyBakeAnimNotify* DenseInfo = Cast<URelativeBodyBakeAnimNotify>(NotifyEvent.Notify);
				if (DenseInfo)
				{
					UpdateCacheNotifyInfo(DenseInfo, Segment.AnimStartTime, Segment.AnimEndTime);
					return;
				}
			}
		}
	}
}

void FIKRetargetRelativeIKOp::UpdateCacheNotifyInfo(URelativeBodyBakeAnimNotify* NotifyInfo, float AnimStart, float AnimEnd)
{
	NotifyAnimStart = -1.0f;
	NotifyAnimEnd = -1.0f;
	CachedNotifyInfo = nullptr;

	// Clear all cached data on update
	CacheSourceBodyEffectVertIdx.Reset();
	CacheSourceEffectBones.Reset();
	FrameBoneTargets.Reset();
	FrameBoneWeights.Reset();

	if (!NotifyInfo)
	{
		return;
	}

	CachedNotifyInfo = NotifyInfo;
	NotifyAnimStart = AnimStart;
	NotifyAnimEnd = AnimEnd;

	int32 NumBodies = CachedNotifyInfo->BodyPairs.Num();
	FrameBoneTargets.SetNum(NumBodies);
	FrameBoneWeights.SetNumZeroed(NumBodies);

	SampleRate = FMath::RoundToFloat(1.0f / (CachedNotifyInfo->BodyPairsSampleTime[1] - CachedNotifyInfo->BodyPairsSampleTime[0]));

	TMap<FName,int32> CheckSourceBonesMap;
	for (int BodyIdx = 0; BodyIdx < NumBodies; ++BodyIdx)
	{
		FName SourceBodyBone = CachedNotifyInfo->BodyPairs[BodyIdx];
		if (CheckSourceBonesMap.Contains(SourceBodyBone))
		{
			continue;
		}

		CheckSourceBonesMap.Emplace(SourceBodyBone, CacheSourceEffectBones.Num());
		CacheSourceEffectBones.Add(SourceBodyBone);
		CacheSourceBodyEffectVertIdx.AddDefaulted();

		UpdateAllBoneMaps(SourceBodyBone);
	}

	// Cache bone-bone effectors for creating weighted goals
	for (int PairIdx = 0; PairIdx < CachedNotifyInfo->bBodyPairsIsParentDominates.Num(); ++PairIdx)
	{
		bool bPrimaryFixed = CachedNotifyInfo->bBodyPairsIsParentDominates[PairIdx];
		
		FName PrimaryBone = CachedNotifyInfo->BodyPairs[2*PairIdx];
		FName OtherBone = CachedNotifyInfo->BodyPairs[2*PairIdx + 1];

		int32 PrimaryIdx = CheckSourceBonesMap[PrimaryBone];
		int32 OtherIdx = CheckSourceBonesMap[OtherBone];

		// Secondary (contact) Bone always affected
		CacheSourceBodyEffectVertIdx[OtherIdx].Add(2*PairIdx+1);
		if (!bPrimaryFixed)
		{
			// Primary bone can be affect if e.g. hands clapping
			CacheSourceBodyEffectVertIdx[PrimaryIdx].Add(2*PairIdx);
		}
	}
}


void FIKRetargetRelativeIKOp::OnAddedToStack(const UIKRetargeter* InRetargetAsset, const FIKRetargetOpBase* InParentOp)
{
}

FIKRetargetOpSettingsBase* FIKRetargetRelativeIKOp::GetSettings()
{
	return &Settings;
}

const UScriptStruct* FIKRetargetRelativeIKOp::GetSettingsType() const
{
	return FIKRetargetRelativeIKOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetRelativeIKOp::GetType() const
{
	return FIKRetargetRelativeIKOp::StaticStruct();
}

const UScriptStruct* FIKRetargetRelativeIKOp::GetParentOpType() const
{
	return FIKRetargetRunIKRigOp::StaticStruct();
}

void FIKRetargetRelativeIKOp::OnParentReinitPropertyEdited(const FIKRetargetOpBase& InParentOp, const FPropertyChangedEvent* InPropertyChangedEvent)
{
}

#if WITH_EDITOR

FCriticalSection FIKRetargetRelativeIKOp::DebugDataMutex;

void FIKRetargetRelativeIKOp::DebugDraw(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& InSourceTransform,
	const FTransform& InComponentTransform,
	const double InComponentScale,
	const FIKRetargetDebugDrawState& InEditorState) const
{
	if (!Settings.bEnableDebugDraw)
	{
		return;
	}
	
	FScopeLock ScopeLock(&DebugDataMutex);

	const double SourceScale = InSourceTransform.GetScale3D().GetMax();
	FTransform SourceNoScaleTfm(InSourceTransform.GetRotation(), InSourceTransform.GetTranslation());
	const FTransform& SourceScaleCheckedTfm = (Settings.bIgnoreSourceScale) ? InSourceTransform : SourceNoScaleTfm;

	if (Settings.bDebugDrawBodyCoords)
	{
		const float CoordSize = 10.0f;
		const float CoordThickness = 1.0f;
		
		// Show Source Body coords
		for (const FTransform& BodyTfm : DebugDrawInfo.SourceBodyTfms)
		{
			FTransform BodyFrame = BodyTfm * SourceNoScaleTfm;
			DrawCoordinateSystem(
				InPDI,
				BodyFrame.GetLocation(),
				BodyFrame.GetRotation().Rotator(),
				static_cast<float>(CoordSize * SourceScale),
				SDPG_Foreground,
				static_cast<float>(CoordThickness * SourceScale));
		}

		// Show Target Body coords
		for (const FTransform& BodyTfm : DebugDrawInfo.TargetBodyTfms)
		{
			FTransform BodyFrame = BodyTfm * InComponentTransform;
			DrawCoordinateSystem(
				InPDI,
				BodyFrame.GetLocation(),
				BodyFrame.GetRotation().Rotator(),
				static_cast<float>(CoordSize * InComponentScale),
				SDPG_Foreground,
				static_cast<float>(CoordThickness * InComponentScale));
		}
	}

	if (Settings.bDebugDrawRetargetVertAverages)
	{
		// Show retarget contribution average with offsets
		for (const FDebugRelativeTargetPairSpace& t : DebugDrawInfo.PairContrib)
		{
			FTransform V1Tfm = FTransform(t.PairRangeStart) * InComponentTransform;
			FTransform V2Tfm = FTransform(t.PairRangeEnd) * InComponentTransform;
			IKRigDebugRendering::DrawWireCube(InPDI, V1Tfm, FLinearColor::Red,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));
			IKRigDebugRendering::DrawWireCube(InPDI, V2Tfm, FLinearColor::Red,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));

			FVector V1 = V1Tfm.GetTranslation();
			FVector V2 = V2Tfm.GetTranslation();
			// DrawDashedLine(InPDI, VBone, V1, FLinearColor::Yellow, 1, SDPG_Foreground);
			// DrawDashedLine(InPDI, VBone, V2, FLinearColor::Yellow, 1, SDPG_Foreground);
			DrawDashedLine(InPDI, V1, V2, FLinearColor::Black, 1, SDPG_Foreground);

			FTransform VAvgTfm = FTransform(t.PairTarget) * InComponentTransform;
			IKRigDebugRendering::DrawWireCube(InPDI, VAvgTfm, FLinearColor::Gray,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));

			FVector FeasibleMinV =  FMath::Lerp(t.PairRangeStart, t.PairRangeEnd, t.FeasibleRange.Min);
			FTransform VMinTfm = FTransform(FeasibleMinV) * InComponentTransform;
			IKRigDebugRendering::DrawWireCube(InPDI, VMinTfm, FLinearColor::Yellow,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));

			FVector FeasibleMaxV =  FMath::Lerp(t.PairRangeStart, t.PairRangeEnd, t.FeasibleRange.Max);
			FTransform VMaxTfm = FTransform(FeasibleMaxV) * InComponentTransform;
			IKRigDebugRendering::DrawWireCube(InPDI, VMaxTfm, FLinearColor::Green,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));
			// DrawDashedLine(InPDI, VOffset, VOffset + t.Get<3>(), FLinearColor::Black, 1, SDPG_Foreground);
		}
	}

	if (Settings.bDebugDrawGoalContributions)
	{
		// Show IK Goals (and contribs)
		for (const FDebugDrawTargetGoal& t : DebugDrawInfo.TargetGoals)
		{
			FTransform GoalTfm = FTransform(t.Goal) * InComponentTransform;
			FVector GoalPoint = GoalTfm.GetTranslation();
			for (const FVector& v: t.PairTargets)
			{
				FTransform ContribTfm = FTransform(v) * InComponentTransform;
				FVector ContribPt = ContribTfm.GetTranslation();
				DrawDashedLine(InPDI, ContribPt, GoalPoint, FLinearColor::Red, 1, SDPG_Foreground);
				IKRigDebugRendering::DrawWireCube(InPDI, ContribTfm, FLinearColor::White,static_cast<float>(InComponentScale),static_cast<float>(InComponentScale));
			}
			IKRigDebugRendering::DrawWireCube(InPDI, GoalTfm, FLinearColor::Yellow,static_cast<float>(InComponentScale),static_cast<float>(InComponentScale));
		}
	}

	if (Settings.bDebugDrawBodyPairs)
	{
		// Draw Source body pairs
		for (int Index = 0; Index < DebugDrawInfo.SourcePairVerts.Num(); ++Index)
		{
			FTransform PrimTfm = FTransform(DebugDrawInfo.SourcePairVerts[Index].Get<0>()) * SourceScaleCheckedTfm;
			FTransform SecTfm = FTransform(DebugDrawInfo.SourcePairVerts[Index].Get<1>()) * SourceScaleCheckedTfm;

			FVector v1 = PrimTfm.GetTranslation();
			FVector v2 = SecTfm.GetTranslation();
		
			IKRigDebugRendering::DrawWireCube(InPDI, PrimTfm, FLinearColor::Blue,static_cast<float>(SourceScale),static_cast<float>(SourceScale));
			IKRigDebugRendering::DrawWireCube(InPDI, SecTfm, FLinearColor::Red,static_cast<float>(SourceScale),static_cast<float>(SourceScale));
			DrawDashedLine(InPDI, v1, v2, FLinearColor::Black, 1, SDPG_Foreground);
		}

		// Draw target body pairs (relative to original retarget body)
		for (int Index = 0; Index < DebugDrawInfo.TargetPairVerts.Num(); Index += 2)
		{
			FTransform PrimTfmA = FTransform(DebugDrawInfo.TargetPairVerts[Index].Get<0>()) * InComponentTransform;
			FTransform SecTfmA = FTransform(DebugDrawInfo.TargetPairVerts[Index].Get<1>()) * InComponentTransform;

			FTransform PrimTfmB = FTransform(DebugDrawInfo.TargetPairVerts[Index+1].Get<0>()) * InComponentTransform;
			FTransform SecTfmB = FTransform(DebugDrawInfo.TargetPairVerts[Index+1].Get<1>()) * InComponentTransform;

			FVector v1 = PrimTfmA.GetTranslation();
			FVector v2 = SecTfmA.GetTranslation();
			FVector v3 = PrimTfmB.GetTranslation();
			FVector v4 = SecTfmB.GetTranslation();
		
			IKRigDebugRendering::DrawWireCube(InPDI, PrimTfmA, FLinearColor::Blue,static_cast<float>(InComponentScale),static_cast<float>(InComponentScale));
			IKRigDebugRendering::DrawWireCube(InPDI, SecTfmA, FLinearColor::Red,static_cast<float>(InComponentScale),static_cast<float>(InComponentScale));

			IKRigDebugRendering::DrawWireCube(InPDI, PrimTfmB, FLinearColor::Black,static_cast<float>(InComponentScale),static_cast<float>(InComponentScale));
			IKRigDebugRendering::DrawWireCube(InPDI, SecTfmB, FLinearColor::Yellow,static_cast<float>(InComponentScale),static_cast<float>(InComponentScale));
			
			DrawDashedLine(InPDI, v1, v3, FLinearColor::Yellow, 1, SDPG_Foreground);
			DrawDashedLine(InPDI, v2, v3, FLinearColor::Black, 1, SDPG_Foreground);
			DrawDashedLine(InPDI, v2, v4, FLinearColor::Red, 1, SDPG_Foreground);
			DrawDashedLine(InPDI, v4, v1, FLinearColor::Black, 1, SDPG_Foreground);
		}
	}

	// if (Settings.bDebugDrawIntersectTest)
	// {
	// 	for (int32 BodyIdx = 0; BodyIdx < DebugDrawInfo.TargetIntersectTfms.Num(); ++BodyIdx)
	// 	{
	// 		if (!Settings.IntersectBodies.IsValidIndex(BodyIdx))
	// 		{
	// 			continue;
	// 		}
	// 		
	// 		FName BodyName = Settings.IntersectBodies[BodyIdx];
	// 		FKShapeElem* ShapeElem = FindBodyShape(TargetPhysicsAsset, BodyName);
	// 		if (!ShapeElem || ShapeElem->GetShapeType() != EAggCollisionShape::Sphyl)
	// 		{
	// 			continue;
	// 		}
	//
	// 		const FKSphylElem* CapsuleElem = static_cast<FKSphylElem*>(ShapeElem);
	// 		FTransform Tfm = CapsuleElem->GetTransform() * DebugDrawInfo.TargetIntersectTfms[BodyIdx] * InComponentTransform;
	// 		const FVector Translation = Tfm.GetTranslation();
	// 		const FVector UnitXAxis   = Tfm.GetUnitAxis( EAxis::X );
	// 		const FVector UnitYAxis   = Tfm.GetUnitAxis( EAxis::Y );
	// 		const FVector UnitZAxis   = Tfm.GetUnitAxis( EAxis::Z );
	//
	// 		DrawWireCapsule(InPDI, Translation,
	// 			UnitXAxis, UnitYAxis, UnitZAxis,
	// 			FLinearColor::Yellow,
	// 			CapsuleElem->Radius * InComponentScale,
	// 			(0.5*CapsuleElem->Length + CapsuleElem->Radius) * InComponentScale,
	// 			25, SDPG_Foreground, 0, 1.0);
	// 	}
	// }
}

void FIKRetargetRelativeIKOp::ResetDebugInfo()
{
	DebugDrawInfo.SourcePairVerts.Reset();
	DebugDrawInfo.TargetPairVerts.Reset();
	
	DebugDrawInfo.SourceBodyTfms.Reset();
	DebugDrawInfo.TargetBodyTfms.Reset();
	
	DebugDrawInfo.TargetIntersectTfms.Reset();
	DebugDrawInfo.TestSpheres.Reset();
	
	DebugDrawInfo.PairContrib.Reset();
	DebugDrawInfo.TargetGoals.Reset();
}

#endif //WITH_EDITOR

FIKRetargetRelativeIKOpSettings UIKRetargetRelativeIKController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetRelativeIKOpSettings*>(OpSettingsToControl);
}

void UIKRetargetRelativeIKController::SetSettings(FIKRetargetRelativeIKOpSettings InSettings)
{
	OpSettingsToControl->CopySettingsAtRuntime(&InSettings);
}

#undef LOCTEXT_NAMESPACE