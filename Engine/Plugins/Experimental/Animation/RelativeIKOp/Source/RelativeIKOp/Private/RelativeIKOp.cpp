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

	const double SourceScale = InProcessor.GetSourceScaleFactor();
	const double InvSourceScale = (Settings.bIgnoreSourceScale) ? 1.0 / InProcessor.GetSourceScaleFactor() : 1.0;

	const FTransform SourceScaleTfm(FQuat::Identity, FVector::Zero(), FVector(SourceScale));
	const FTransform InvScaleTfm(FQuat::Identity, FVector::Zero(), FVector(InvSourceScale)); 

	TArray<TTuple<FVector,FVector>> DebugSourceVerts;
	TArray<TTuple<FVector,FVector>> DebugTargetVerts;

	DebugSourceVerts.Reserve(CachedNotifyInfo->bBodyPairsIsParentDominates.Num());
	DebugTargetVerts.Reserve(CachedNotifyInfo->bBodyPairsIsParentDominates.Num());

	TArray<TTuple<FVector,FVector,FVector,FVector,FVector>> DebugTargetPairVerts;
	DebugTargetPairVerts.SetNum(CachedNotifyInfo->BodyPairs.Num());
	
	FIKRigGoalContainer& GoalContainer = InProcessor.GetIKRigGoalContainer();
	TArray<FIKRigGoal>& IKGoals = GoalContainer.GetGoalArray();

	TMap<FName,double> ChainLengthMap;
	TMap<FName,FVector> ChainStartMap;
	
	const double RetargetContactAlpha = FMath::Clamp(Settings.RetargetContactAlpha, 0.0, 1.0);
	const double RetargetSpringAlpha = FMath::Clamp(Settings.RetargetSpringAlpha, 0.0, 1.0);
	// Get pair target body verts and weights
	for (int PairIdx = 0; PairIdx < CachedNotifyInfo->bBodyPairsIsParentDominates.Num(); ++PairIdx)
	{
		FrameBoneWeights[2*PairIdx] = 0;
		FrameBoneWeights[2*PairIdx + 1] = 0;
		
		FName PrimaryBone = CachedNotifyInfo->BodyPairs[2*PairIdx];
		FName OtherBone = CachedNotifyInfo->BodyPairs[2*PairIdx + 1];

		// TODO: Early-out if missing body in current source/target PhysAsset
		// Check this in update?

		int32 SourcePrimaryPoseIdx = CacheSourceSkelIndices[PrimaryBone];
		int32 SourceOtherPoseIdx = CacheSourceSkelIndices[OtherBone];

		// Compute source transforms and source-space vertex distance
		const FVector3f& LocalPrimaryVert = CachedNotifyInfo->BodyPairsLocalReference[FramePairIdx + 2*PairIdx];
		FTransform SourcePrimaryBodyTfm = GetBodyTransform(SourcePhysicsAsset, PrimaryBone) * SourceScaleTfm;
		FTransform SourcePrimaryCompTfm = SourcePrimaryBodyTfm * InSourceGlobalPose[SourcePrimaryPoseIdx] * InvScaleTfm;
		FVector SourcePrimaryCompV = SourcePrimaryCompTfm.TransformPosition(FVector(LocalPrimaryVert));

		const FVector3f& LocalOtherVert = CachedNotifyInfo->BodyPairsLocalReference[FramePairIdx + 2*PairIdx + 1];
		FTransform SourceOtherBodyTfm = GetBodyTransform(SourcePhysicsAsset, OtherBone) * SourceScaleTfm;
		FTransform SourceOtherCompTfm = SourceOtherBodyTfm * InSourceGlobalPose[SourceOtherPoseIdx] * InvScaleTfm;
		FVector SourceOtherCompV = SourceOtherCompTfm.TransformPosition(FVector(LocalOtherVert));

		double SourceVDist = FVector::Distance(SourcePrimaryCompV, SourceOtherCompV);
		double LinearWeight = FMath::Clamp(1.0 - (SourceVDist / Settings.DistanceThreshold), 0.0, 1.0);
		double Weight = GetDistanceWeight(SourceVDist, Settings.DistanceThreshold, Settings.DistanceFade);

		// Compute Source pair verts as represented in alternate pair body local space
		FVector SourcePrimaryOtherV = SourceOtherCompTfm.InverseTransformPosition(SourcePrimaryCompV);
		FVector SourceOtherPrimaryV = SourcePrimaryCompTfm.InverseTransformPosition(SourceOtherCompV);

		// Get average of retarget verts
		int32 TargetPrimaryPoseIdx = CacheTargetSkelIndices[PrimaryBone];
		int32 TargetOtherPoseIdx = CacheTargetSkelIndices[OtherBone];
		FTransform TargetPrimaryBodyTfm = GetBodyTransform(TargetPhysicsAsset, PrimaryBone);
		FTransform TargetOtherBodyTfm = GetBodyTransform(TargetPhysicsAsset, OtherBone);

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

		// TODO: Experiment with bi-directional distance weighting when Primary/Other can both move
		FDoubleInterval FeasibleRange(0.0, 1.0);
		if (bDistanceWeighting && Settings.bTestFeasibilityWeight)
		{
			// Figure out alpha of feasible point along contribution target line 
			if (CacheBoneChains.Contains(OtherBone) && !ChainLengthMap.Contains(OtherBone))
			{
				TArray<FTransform> ChainTransforms;
				ChainTransforms.Reserve(CacheBoneChains[OtherBone]->BoneIndices.Num());
				for (int32 BoneIdx : CacheBoneChains[OtherBone]->BoneIndices)
				{
					ChainTransforms.Add(OutTargetGlobalPose[BoneIdx]);
				}

				ChainLengthMap.Emplace(OtherBone, CacheBoneChains[OtherBone]->GetChainLength(ChainTransforms));
				ChainStartMap.Emplace(OtherBone, OutTargetGlobalPose[CacheBoneChains[OtherBone]->BoneIndices[0]].GetTranslation());
			}
			
			FVector OffsetChainStart = ChainStartMap[OtherBone] - RelativeOtherOffset - TargetOtherBoneOffset;
			// TODO: Better bias range
			double CheckRadius = FMath::Max(ChainLengthMap[OtherBone] + Settings.FeasibilityLengthBias, 0.0);
			
			double ChainDistStart = FVector::Distance(TargetRelativeToOtherV, OffsetChainStart);
			double ChainDistEnd = FVector::Distance(TargetRelativeToPrimaryV, OffsetChainStart);

			bool UpperRange = ChainDistStart > ChainDistEnd; 
			if (FMath::Max(ChainDistStart, ChainDistEnd) <= CheckRadius)
			{
				FeasibleRange = FDoubleInterval(0.0,1.0);
			}
			else if (FMath::Min(ChainDistStart, ChainDistEnd) >= CheckRadius)
			{
				double RangePt = (UpperRange) ? 1.0 : 0.0;
				FeasibleRange = FDoubleInterval(RangePt,RangePt);
			}
			else
			{
				double RangePt = CalcLineSphereIntersect(OffsetChainStart, CheckRadius, TargetRelativeToOtherV, TargetRelativeToPrimaryV);
				double MinVal = (UpperRange) ? RangePt : 0.0;
				double MaxVal = (UpperRange) ? 1.0 : RangePt;

				FeasibleRange = FDoubleInterval(MinVal, MaxVal);
			}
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
			DebugSourceVerts.Add(TTuple<FVector,FVector>(SourcePrimaryCompV, SourceOtherCompV));

			if (Settings.DrawTargetPairBones.Contains(PrimaryBone))
			{
				DebugTargetVerts.Add(TTuple<FVector,FVector>(TargetPrimaryCompV_P, TargetOtherCompV_O));
				DebugTargetVerts.Add(TTuple<FVector,FVector>(TargetPrimaryCompV_O, TargetOtherCompV_P));
			}

			FVector DbgFeasTargetPrimaryMin = FMath::Lerp(TargetRelativeToOtherV, TargetRelativeToPrimaryV, FeasibleRange.Min) + RelativePrimaryOffset;
			FVector DbgFeasTargetPrimaryMax = FMath::Lerp(TargetRelativeToOtherV, TargetRelativeToPrimaryV, FeasibleRange.Max) + RelativePrimaryOffset;
			FVector DbgFeasTargetOtherMin = FMath::Lerp(TargetRelativeToOtherV, TargetRelativeToPrimaryV, FeasibleRange.Min) + RelativeOtherOffset;
			FVector DbgFeasTargetOtherMax = FMath::Lerp(TargetRelativeToOtherV, TargetRelativeToPrimaryV, FeasibleRange.Max) + RelativeOtherOffset;
		
			DebugTargetPairVerts[2*PairIdx] = TTuple<FVector,FVector,FVector,FVector,FVector>(TargetRelativeToPrimaryV+RelativePrimaryOffset, TargetRelativeToOtherV+RelativePrimaryOffset, WeightedTargetPrimary, DbgFeasTargetPrimaryMin, DbgFeasTargetPrimaryMax);
			DebugTargetPairVerts[2*PairIdx+1] = TTuple<FVector,FVector,FVector,FVector,FVector>(TargetRelativeToPrimaryV+RelativeOtherOffset, TargetRelativeToOtherV+RelativeOtherOffset, WeightedTargetOther, DbgFeasTargetOtherMin, DbgFeasTargetOtherMax);
		}
#endif //WITH_EDITOR
	}

	// Update bone goals to relative IK positions
	TArray<TTuple<FVector,double>> DebugTestSpheres;
	TArray<TTuple<FVector,TArray<FVector>>> DebugIKGoalPoints;
	TArray<TTuple<FVector,FVector,FVector,FVector,FVector>> DebugTargetContrib;
	DebugIKGoalPoints.Reserve(CacheBodyEffectVertIdx.Num());
	for (int EffectIdx = 0; EffectIdx < CacheBodyEffectVertIdx.Num(); ++ EffectIdx)
	{
		TArray<int32>& EffectIndices = CacheBodyEffectVertIdx[EffectIdx];
		if (EffectIndices.IsEmpty())
		{
			continue;
		}

		FName BoneName = CacheEffectBones[EffectIdx];
		// HACK: Quick and dirty goal-by-bone find
		FIKRigGoal* IKGoal = IKGoals.FindByPredicate([BoneName](const FIKRigGoal& Other){return Other.BoneName == BoneName;});
		if (!IKGoal)
		{
			continue;
		}

		double TotalWeight = 0;
		FVector GoalPoint = FVector::ZeroVector;
		DebugIKGoalPoints.AddDefaulted();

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
				DebugIKGoalPoints.Last().Get<1>().Add(FrameBoneTargets[Index]);
				DebugTargetContrib.Emplace(DebugTargetPairVerts[Index]);
			}
#endif //WITH_EDITOR
		}

		if (!FMath::IsNearlyZero(TotalWeight))
		{
			GoalPoint /= TotalWeight;
			DebugIKGoalPoints.Last().Get<0>() = GoalPoint;
			
			// TODO: Play with total weight functions to alpha goal
			float GoalAlpha = FMath::Min(1.0f, static_cast<float>(TotalWeight*FMath::Clamp(Settings.ContributionSumWeight, 0.0f, 1.0f)));
			IKGoal->bEnabled = true;
			IKGoal->Position = GoalPoint;
			IKGoal->PositionAlpha = GoalAlpha;
			IKGoal->PositionSpace = EIKRigGoalSpace::Component;

			// Sphere-capsule intersection goal deltas
			if (Settings.bTestIntersectionFixup)
			{
				FKShapeElem* BoneShape = FindBodyShape(TargetPhysicsAsset, BoneName);
				double BoneRadius = CalcShapeSmallRadius(BoneShape);
				if (FMath::IsNearlyZero(BoneRadius))
				{
					continue;
				}
				
				for (FName BodyName : Settings.IntersectBodies)
				{
					if (BoneName == BodyName)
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

					FVector DeltaDir = FVector::ZeroVector;
					double Dist = CalcIntersectionDelta(GoalPoint, BoneRadius, BodyTfm, ShapeElem, DeltaDir);
					if (Dist > 0.0)
					{
						IKGoal->Position += Dist * DeltaDir;
					}
				}

				if (Settings.bDebugDrawIntersectTest)
				{
					DebugTestSpheres.Emplace(IKGoal->Position, BoneRadius);
				}
			}
		}
	}

#if WITH_EDITOR
	if (Settings.bEnableDebugDraw)
	{
		FScopeLock ScopeLock(&DebugDataMutex);
		DebugDrawSourcePairVerts = DebugSourceVerts;
		DebugDrawTargetPairVerts = DebugTargetVerts;

		DebugDrawTargetContrib = DebugTargetContrib;
		DebugDrawGoals = DebugIKGoalPoints;

		DebugDrawSourceBodyTfms.Reset(CacheEffectBones.Num());
		DebugDrawTargetBodyTfms.Reset(CacheEffectBones.Num());
		for (FName BoneName : CacheEffectBones)
		{
			int32 SourcePoseIdx = CacheSourceSkelIndices[BoneName];
			FTransform SourceBodyTfm = GetBodyTransform(SourcePhysicsAsset, BoneName) * SourceScaleTfm;
			FTransform SourceBodyCompTfm = SourceBodyTfm * InSourceGlobalPose[SourcePoseIdx];
			DebugDrawSourceBodyTfms.Add(SourceBodyCompTfm);

			int32 TargetPoseIdx = CacheTargetSkelIndices[BoneName];
			FTransform TargetBodyTfm = GetBodyTransform(TargetPhysicsAsset, BoneName);
			FTransform TargetBodyCompTfm = TargetBodyTfm * OutTargetGlobalPose[TargetPoseIdx];
			DebugDrawTargetBodyTfms.Add(TargetBodyCompTfm);
		}

		DebugDrawIntersectTfms.Reset(Settings.IntersectBodies.Num());
		for (FName BodyName : Settings.IntersectBodies)
		{
			if (!CacheTargetSkelIndices.Contains(BodyName))
			{
				continue;
			}
			
			int32 TargetPoseIdx = CacheTargetSkelIndices[BodyName];
			DebugDrawIntersectTfms.Add(OutTargetGlobalPose[TargetPoseIdx]);
		}
	}
#endif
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

FTransform FIKRetargetRelativeIKOp::GetBodyTransform(const UPhysicsAsset* PhysAsset, FName BoneName)
{
	FKShapeElem* ShapeElem = FindBodyShape(PhysAsset, BoneName);
	if (!ShapeElem)
	{
		return FTransform::Identity;
	}
	
	FTransform BodyTransform = ShapeElem->GetTransform();
	FTransform ElementScale3D = CalcReferenceShapeScale3D(ShapeElem);
	return ElementScale3D * BodyTransform;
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

void FIKRetargetRelativeIKOp::UpdateBoneMaps(FName BoneName)
{
	int32 SourceIdx = SourceBoneNames.Find(BoneName);
	int32 TargetIdx = TargetBoneNames.Find(BoneName);

	if (SourceIdx == INDEX_NONE || TargetIdx == INDEX_NONE)
	{
		return;
	}

	CacheSourceSkelIndices.Emplace(BoneName, SourceIdx);
	CacheTargetSkelIndices.Emplace(BoneName, TargetIdx);
}

void FIKRetargetRelativeIKOp::UpdateCacheSkelInfo(const FRetargetSkeleton& InSourceSkeleton, const FTargetSkeleton& InTargetSkeleton)
{
	SourceBoneNames = InSourceSkeleton.BoneNames;
	TargetBoneNames = InTargetSkeleton.BoneNames;
	
	for (FName BodyName : Settings.DomainBodies)
	{
		UpdateBoneMaps(BodyName);
	}

	for (FName BodyName : Settings.ContactBodies)
	{
		UpdateBoneMaps(BodyName);
	}

	for (FName BodyName : Settings.IntersectBodies)
	{
		UpdateBoneMaps(BodyName);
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
	CacheBodyEffectVertIdx.Reset();
	CacheEffectBones.Reset();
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

	TMap<FName,int32> CheckBonesMap;
	for (int BodyIdx = 0; BodyIdx < NumBodies; ++BodyIdx)
	{
		FName BodyBone = CachedNotifyInfo->BodyPairs[BodyIdx];
		if (CheckBonesMap.Contains(BodyBone))
		{
			continue;
		}

		CheckBonesMap.Emplace(BodyBone, CacheEffectBones.Num());
		CacheEffectBones.Add(BodyBone);
		CacheBodyEffectVertIdx.AddDefaulted();

		UpdateBoneMaps(BodyBone);
	}

	// Cache bone-bone effectors for creating weighted goals
	for (int PairIdx = 0; PairIdx < CachedNotifyInfo->bBodyPairsIsParentDominates.Num(); ++PairIdx)
	{
		bool bPrimaryFixed = CachedNotifyInfo->bBodyPairsIsParentDominates[PairIdx];
		
		FName PrimaryBone = CachedNotifyInfo->BodyPairs[2*PairIdx];
		FName OtherBone = CachedNotifyInfo->BodyPairs[2*PairIdx + 1];

		int32 PrimaryIdx = CheckBonesMap[PrimaryBone];
		int32 OtherIdx = CheckBonesMap[OtherBone];

		// Secondary (contact) Bone always affected
		CacheBodyEffectVertIdx[OtherIdx].Add(2*PairIdx+1);
		if (!bPrimaryFixed)
		{
			// Primary bone can be affect if e.g. hands clapping
			CacheBodyEffectVertIdx[PrimaryIdx].Add(2*PairIdx);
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
		for (const FTransform& BodyTfm : DebugDrawSourceBodyTfms)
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
		for (const FTransform& BodyTfm : DebugDrawTargetBodyTfms)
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
		for (const auto& t : DebugDrawTargetContrib)
		{
			FTransform V1Tfm = FTransform(t.Get<0>()) * InComponentTransform;
			FTransform V2Tfm = FTransform(t.Get<1>()) * InComponentTransform;
			IKRigDebugRendering::DrawWireCube(InPDI, V1Tfm, FLinearColor::Red,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));
			IKRigDebugRendering::DrawWireCube(InPDI, V2Tfm, FLinearColor::Red,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));

			FVector V1 = V1Tfm.GetTranslation();
			FVector V2 = V2Tfm.GetTranslation();
			// DrawDashedLine(InPDI, VBone, V1, FLinearColor::Yellow, 1, SDPG_Foreground);
			// DrawDashedLine(InPDI, VBone, V2, FLinearColor::Yellow, 1, SDPG_Foreground);
			DrawDashedLine(InPDI, V1, V2, FLinearColor::Black, 1, SDPG_Foreground);

			FTransform VAvgTfm = FTransform(t.Get<2>()) * InComponentTransform;
			IKRigDebugRendering::DrawWireCube(InPDI, VAvgTfm, FLinearColor::Gray,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));

			FTransform VMinTfm = FTransform(t.Get<3>()) * InComponentTransform;
			IKRigDebugRendering::DrawWireCube(InPDI, VMinTfm, FLinearColor::Yellow,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));

			FTransform VMaxTfm = FTransform(t.Get<4>()) * InComponentTransform;
			IKRigDebugRendering::DrawWireCube(InPDI, VMaxTfm, FLinearColor::Green,static_cast<float>(0.5*InComponentScale),static_cast<float>(0.5*InComponentScale));
			// DrawDashedLine(InPDI, VOffset, VOffset + t.Get<3>(), FLinearColor::Black, 1, SDPG_Foreground);
		}
	}

	if (Settings.bDebugDrawGoalContributions)
	{
		// Show IK Goals (and contribs)
		for (const auto& t : DebugDrawGoals)
		{
			FTransform GoalTfm = FTransform(t.Get<0>()) * InComponentTransform;
			FVector GoalPoint = GoalTfm.GetTranslation();
			for (const FVector& v: t.Get<1>())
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
		for (int Index = 0; Index < DebugDrawSourcePairVerts.Num(); ++Index)
		{
			FTransform PrimTfm = FTransform(DebugDrawSourcePairVerts[Index].Get<0>()) * SourceScaleCheckedTfm;
			FTransform SecTfm = FTransform(DebugDrawSourcePairVerts[Index].Get<1>()) * SourceScaleCheckedTfm;

			FVector v1 = PrimTfm.GetTranslation();
			FVector v2 = SecTfm.GetTranslation();
		
			IKRigDebugRendering::DrawWireCube(InPDI, PrimTfm, FLinearColor::Blue,static_cast<float>(SourceScale),static_cast<float>(SourceScale));
			IKRigDebugRendering::DrawWireCube(InPDI, SecTfm, FLinearColor::Red,static_cast<float>(SourceScale),static_cast<float>(SourceScale));
			DrawDashedLine(InPDI, v1, v2, FLinearColor::Black, 1, SDPG_Foreground);
		}

		// Draw target body pairs (relative to original retarget body)
		for (int Index = 0; Index < DebugDrawTargetPairVerts.Num(); Index += 2)
		{
			FTransform PrimTfmA = FTransform(DebugDrawTargetPairVerts[Index].Get<0>()) * InComponentTransform;
			FTransform SecTfmA = FTransform(DebugDrawTargetPairVerts[Index].Get<1>()) * InComponentTransform;

			FTransform PrimTfmB = FTransform(DebugDrawTargetPairVerts[Index+1].Get<0>()) * InComponentTransform;
			FTransform SecTfmB = FTransform(DebugDrawTargetPairVerts[Index+1].Get<1>()) * InComponentTransform;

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

	if (Settings.bDebugDrawIntersectTest)
	{
		for (int32 BodyIdx = 0; BodyIdx < DebugDrawIntersectTfms.Num(); ++BodyIdx)
		{
			if (!Settings.IntersectBodies.IsValidIndex(BodyIdx))
			{
				continue;
			}
			
			FName BodyName = Settings.IntersectBodies[BodyIdx];
			FKShapeElem* ShapeElem = FindBodyShape(TargetPhysicsAsset, BodyName);
			if (!ShapeElem || ShapeElem->GetShapeType() != EAggCollisionShape::Sphyl)
			{
				continue;
			}
	
			const FKSphylElem* CapsuleElem = static_cast<FKSphylElem*>(ShapeElem);
			FTransform Tfm = CapsuleElem->GetTransform() * DebugDrawIntersectTfms[BodyIdx] * InComponentTransform;
			const FVector Translation = Tfm.GetTranslation();
			const FVector UnitXAxis   = Tfm.GetUnitAxis( EAxis::X );
			const FVector UnitYAxis   = Tfm.GetUnitAxis( EAxis::Y );
			const FVector UnitZAxis   = Tfm.GetUnitAxis( EAxis::Z );
	
			// DrawWireCapsule(InPDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, FLinearColor::Yellow, CapsuleElem->GetScaledRadius()*InComponentScale, CapsuleElem->GetScaledHalfLength()*InComponentScale, 25, SDPG_Foreground);
		}
	}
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