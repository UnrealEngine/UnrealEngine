// Copyright Epic Games, Inc. All Rights Reserved.

#include "BodyIntersectIKOp.h"

#include "IKRigObjectVersion.h"
#include "PhysicsBodyHelpers.h"
#include "Engine/SkeletalMesh.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "Rig/Solvers/PointsToRotation.h"

#if WITH_EDITOR
#include "PrimitiveDrawingUtils.h"
#include "Engine/EngineTypes.h"
#endif


#include UE_INLINE_GENERATED_CPP_BY_NAME(BodyIntersectIKOp)

#define LOCTEXT_NAMESPACE "BodyIntersectIKOp"


const UClass* FIKRetargetBodyIntersectIKOpSettings::GetControllerType() const
{
	return UIKRetargetBodyIntersectController::StaticClass();
}

void FIKRetargetBodyIntersectIKOpSettings::CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom)
{
	static TArray<FName> PropertiesToIgnore = {};
	FIKRetargetOpBase::CopyStructProperties(
		FIKRetargetBodyIntersectIKOpSettings::StaticStruct(),
		InSettingsToCopyFrom,
		this,
		PropertiesToIgnore);
}

bool FIKRetargetBodyIntersectIKOp::Initialize(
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

	PhysicsAsset = Settings.TargetPhysicsAssetOverride;

	if (!PhysicsAsset)
	{
		InLog.LogWarning( FText::Format(
		LOCTEXT("MissingPhysicsAsset", "{0}: Intersect Physics Asset must be specified. "), FText::FromName(GetName())));
		return false;
	}

	UpdateCacheSkelInfo(InTargetSkeleton);

	const FIKRigGoalContainer& GoalContainer = InProcessor.GetIKRigGoalContainer();
	for (int i = 0; i < Settings.IntersectGoalSettings.Num(); i++)
	{
		FIKGoalIntersectShapeSettings& GoalSettings = Settings.IntersectGoalSettings[i];
		const FIKRigGoal* IKGoal = GoalContainer.FindGoalByName(GoalSettings.Goal);
		if (!IKGoal)
		{
			continue;
		}
		
		UpdateTargetBoneMap(IKGoal->BoneName);
	}
	
	bIsInitialized = true;
	return bIsInitialized;
}

void FIKRetargetBodyIntersectIKOp::Run(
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

	if (!bIsInitialized)
	{
		return;
	}

#if WITH_EDITOR
	FDebugBodyIntersectDrawInfo LocalDebugInfo;
	LocalDebugInfo.TargetIntersectDetected.SetNumZeroed(Settings.IntersectBodies.Num());
#endif //WITH_EDITOR

	FIKRigGoalContainer& GoalContainer = InProcessor.GetIKRigGoalContainer();
	for (int i = 0; i < Settings.IntersectGoalSettings.Num(); i++)
	{
		FIKGoalIntersectShapeSettings& GoalSettings = Settings.IntersectGoalSettings[i];
		FIKRigGoal* IKGoal = GoalContainer.FindGoalByName(GoalSettings.Goal);
		if (!IKGoal || !IKGoal->bEnabled)
		{
			continue;
		}

		const FName GoalBoneName = IKGoal->BoneName;
		if (!CacheTargetSkelIndices.Contains(GoalBoneName))
		{
			// UE_LOG(LogAnimation, Warning, TEXT("---- Could not find cache bone: %s"), *GoalBoneName.ToString());
			continue;
		}

		const int32 TargetBoneIdx = CacheTargetSkelIndices[GoalBoneName];
		const FTransform TargetBoneTfm = OutTargetGlobalPose[TargetBoneIdx];

		FKShapeElem* GoalShape = FindBodyShape(PhysicsAsset, IKGoal->BoneName);
		double GoalRadius = CalcShapeSmallRadius(GoalShape); // * GoalSettings.SphereScale;
		if (FMath::IsNearlyZero(GoalRadius))
		{
			continue;
		}

		// TODO: Handle actual rotation w/ a lever arm and second sphere
		FVector CompGoalUpdate = GoalLocBlendCompSpace(IKGoal, TargetBoneTfm);
		FVector CompSphereOffset = TargetBoneTfm.TransformVector(GoalSettings.GoalShapeOffset);
		FVector SphereOffsetGoal = CompGoalUpdate + CompSphereOffset;
		FTransform GoalTfm = FTransform(TargetBoneTfm.Rotator(), SphereOffsetGoal, TargetBoneTfm.GetScale3D()*GoalSettings.GoalShapeScale);
		
		for (int j = 0; j < Settings.IntersectBodies.Num(); ++j)
		{
			FName BodyName = Settings.IntersectBodies[j];
			if (!CacheTargetSkelIndices.Contains(BodyName))
			{
				continue;
			}

			if (PhysicsAsset->FindBodyIndex(GoalBoneName) == INDEX_NONE || PhysicsAsset->FindBodyIndex(BodyName) == INDEX_NONE
				|| !PhysicsAsset->IsCollisionEnabled(PhysicsAsset->FindBodyIndex(GoalBoneName), PhysicsAsset->FindBodyIndex(BodyName)))
			{
				continue;
			}
				
			int32 BodyPoseIdx = CacheTargetSkelIndices[BodyName];
			FTransform BodyTfm = OutTargetGlobalPose[BodyPoseIdx];
			FKShapeElem* ShapeElem = FindBodyShape(PhysicsAsset, BodyName);
			if (!ShapeElem)
			{
				continue;
			}

			FVector DeltaDir = FVector::ZeroVector;
			double Dist = FBodyIntersectHelper::CalcIntersectionPairDelta(GoalTfm, GoalShape, BodyTfm, ShapeElem, DeltaDir);
			if (Dist > 0.0)
			{
				SphereOffsetGoal += Dist * DeltaDir;
				GoalTfm.SetTranslation(SphereOffsetGoal);
#if WITH_EDITOR
				LocalDebugInfo.TargetIntersectDetected[j] = true;
#endif //WITH_EDITOR
			}
		}
		
		SetGoalPosFromCompSpace(IKGoal, TargetBoneTfm, SphereOffsetGoal-CompSphereOffset);
#if WITH_EDITOR
		if (Settings.bDebugDraw)
		{
			LocalDebugInfo.GoalIntersectTfms.Emplace(GoalBoneName, GoalTfm);
		}
#endif //WITH_EDITOR
	}

#if WITH_EDITOR
	if (Settings.bDebugDraw)
	{
		FScopeLock ScopeLock(&DebugDataMutex);
		
		DebugDrawInfo.GoalIntersectTfms = LocalDebugInfo.GoalIntersectTfms;

		// Cache debug info for target intersect bodies
		DebugDrawInfo.TargetIntersectTfms.Reset(Settings.IntersectBodies.Num());
		DebugDrawInfo.TargetIntersectDetected = LocalDebugInfo.TargetIntersectDetected;
		for (FName TargetBoneName : Settings.IntersectBodies)
		{
			if (!CacheTargetSkelIndices.Contains(TargetBoneName))
			{
				continue;
			}
			
			int32 TargetPoseIdx = CacheTargetSkelIndices[TargetBoneName];
			DebugDrawInfo.TargetIntersectTfms.Add({TargetBoneName,OutTargetGlobalPose[TargetPoseIdx]});
		}
	}
#endif
}

FVector FIKRetargetBodyIntersectIKOp::GoalLocBlendCompSpace(const FIKRigGoal* Goal, const FTransform& BoneTfm) const
{
	switch (Goal->PositionSpace)
	{
	case EIKRigGoalSpace::Additive:
		{
			return FMath::Lerp(FVector::ZeroVector, Goal->Position, Goal->PositionAlpha) + BoneTfm.GetLocation();
		}
	case EIKRigGoalSpace::Component:
		{
			return FMath::Lerp(BoneTfm.GetLocation(), Goal->Position, Goal->PositionAlpha);
		}
	case EIKRigGoalSpace::World:
		{
			// We assume no World-space goals will be set using retarget stack
		}
	}

	return BoneTfm.GetLocation();
}

void FIKRetargetBodyIntersectIKOp::SetGoalPosFromCompSpace(FIKRigGoal* Goal, const FTransform& BoneTfm, const FVector& CompSpaceLoc) const
{
	// TODO: Alpha passthrough and/or alpha ignore
	// Should we just update position space to be component always?
	switch (Goal->PositionSpace)
	{
	case EIKRigGoalSpace::Additive:
		{
			Goal->Position = CompSpaceLoc - BoneTfm.GetLocation();
			Goal->PositionAlpha = 1.0f;
			break;
		}
	case EIKRigGoalSpace::Component:
		{
			Goal->Position = CompSpaceLoc;
			Goal->PositionAlpha = 1.0f;
			break;
		}
	case EIKRigGoalSpace::World:
	default:
		{
			// We assume no World-space goals will be set using retarget stack
			Goal->Position = CompSpaceLoc;
			Goal->PositionAlpha = 1.0f;
			break;
		}
	}
}

double FIKRetargetBodyIntersectIKOp::CalcShapeSmallRadius(FKShapeElem* ShapeElem)
{
	// Return 1.0 as default so scaling can set "size" of sphere
	const double DefaultRadius = 1.0;
	if (!ShapeElem)
	{
		return DefaultRadius;
	}
	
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
	case EAggCollisionShape::Box:
		{
			FKBoxElem* BoxElem = static_cast<FKBoxElem*>(ShapeElem);
			return 0.5 * FMath::Min(FMath::Min(BoxElem->X, BoxElem->Y), BoxElem->Z);
		}
		// case EAggCollisionShape::Convex:
		// 	{
		// 		FKConvexElem* ConvElem = static_cast<FKConvexElem*>(ShapeElem);
		// 		return 0.5 * ConvElem->ElemBox.GetSize().GetMin();
		// 	}

	default:
		{
			return DefaultRadius;
		}
	}
}

double FIKRetargetBodyIntersectIKOp::CalcShapeAvgRadius(FKShapeElem* ShapeElem)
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

FKShapeElem* FIKRetargetBodyIntersectIKOp::FindBodyShape(const UPhysicsAsset* PhysAsset, FName BoneName)
{
	int32 BodyIdx = PhysAsset->FindBodyIndex(BoneName);
	if (BodyIdx == INDEX_NONE)
	{
		UE_LOG(LogAnimation, Warning, TEXT("No body index found: %s"), *BoneName.ToString());
		return nullptr;
	}
	return PhysAsset->SkeletalBodySetups[BodyIdx]->AggGeom.GetElement(0);
}

void FIKRetargetBodyIntersectIKOp::UpdateTargetBoneMap(FName TargetBoneName)
{
	int32 TargetIdx = TargetBoneNames.Find(TargetBoneName);
	if (TargetIdx == INDEX_NONE)
	{
		return;
	}
	
	CacheTargetSkelIndices.Emplace(TargetBoneName, TargetIdx);
}

void FIKRetargetBodyIntersectIKOp::UpdateCacheSkelInfo(const FTargetSkeleton& InTargetSkeleton)
{
	TargetBoneNames = InTargetSkeleton.BoneNames;
	CacheTargetSkelIndices.Reset();
	
	for (FName TargetBodyName : Settings.IntersectBodies)
	{
		UpdateTargetBoneMap(TargetBodyName);
	}
}

void FIKRetargetBodyIntersectIKOp::OnAddedToStack(const UIKRetargeter* InRetargetAsset, const FIKRetargetOpBase* InParentOp)
{
}

FIKRetargetOpSettingsBase* FIKRetargetBodyIntersectIKOp::GetSettings()
{
	return &Settings;
}

const UScriptStruct* FIKRetargetBodyIntersectIKOp::GetSettingsType() const
{
	return FIKRetargetBodyIntersectIKOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetBodyIntersectIKOp::GetType() const
{
	return FIKRetargetBodyIntersectIKOp::StaticStruct();
}

const UScriptStruct* FIKRetargetBodyIntersectIKOp::GetParentOpType() const
{
	return FIKRetargetRunIKRigOp::StaticStruct();
}

#if WITH_EDITOR

FCriticalSection FIKRetargetBodyIntersectIKOp::DebugDataMutex;

void FIKRetargetBodyIntersectIKOp::DebugDraw(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& InSourceTransform,
	const FTransform& InComponentTransform,
	const double InComponentScale,
	const FIKRetargetDebugDrawState& InEditorState) const
{
	FScopeLock ScopeLock(&DebugDataMutex);

	if (!Settings.TargetPhysicsAssetOverride)
	{
		return;
	}

	for (int i = 0; i<DebugDrawInfo.TargetIntersectTfms.Num(); ++i)
	{
		const TTuple<FName, FTransform>& IntersectBody = DebugDrawInfo.TargetIntersectTfms[i];
		const FName BodyName = IntersectBody.Get<0>();
		const FKShapeElem* ShapeElem = FindBodyShape(Settings.TargetPhysicsAssetOverride, BodyName);
		if (!ShapeElem)
		{
			continue;
		}

		FTransform TargetShapeTfm = IntersectBody.Get<1>();
		FVector ShapeScale = TargetShapeTfm.GetScale3D()*InComponentScale;
		TargetShapeTfm.RemoveScaling();
		FTransform CompTfm = TargetShapeTfm * InComponentTransform;
		FLinearColor TargetColor = FLinearColor::Green;
		if (DebugDrawInfo.TargetIntersectDetected[i])
		{
			TargetColor = FLinearColor::Yellow;
		}
		DebugDrawPhysBody(InPDI, CompTfm, ShapeScale, ShapeElem, TargetColor);
	}

	for (const TTuple<FName, FTransform>& GoalIntersectShape : DebugDrawInfo.GoalIntersectTfms)
	{
		const FName BodyName = GoalIntersectShape.Get<0>();
		const FKShapeElem* ShapeElem = FindBodyShape(Settings.TargetPhysicsAssetOverride, BodyName);
		if (!ShapeElem)
		{
			continue;
		}
		
		FTransform GoalShapeTfm = GoalIntersectShape.Get<1>();
		FVector ShapeScale = GoalShapeTfm.GetScale3D()*InComponentScale;
		GoalShapeTfm.RemoveScaling();
		FTransform CompTfm = GoalShapeTfm * InComponentTransform;
		DebugDrawPhysBody(InPDI, CompTfm, ShapeScale, ShapeElem, FLinearColor::Red);
	}
}

void FIKRetargetBodyIntersectIKOp::DebugDrawPhysBody(FPrimitiveDrawInterface* InPDI, const FTransform& ParentTransform, const FVector& Scale, const FKShapeElem* ShapeElem, const FLinearColor& Color) const
{
	FTransform BodyFrame = ShapeElem->GetTransform() * ParentTransform;

	const FVector Translation = BodyFrame.GetLocation();
	const FVector UnitXAxis = BodyFrame.GetUnitAxis( EAxis::X );
	const FVector UnitYAxis = BodyFrame.GetUnitAxis( EAxis::Y );
	const FVector UnitZAxis = BodyFrame.GetUnitAxis( EAxis::Z );
	
	switch (ShapeElem->GetShapeType())
	{
	case EAggCollisionShape::Box:
		{
			const FKBoxElem* BoxElem = static_cast<const FKBoxElem*>(ShapeElem);
			const FVector Extent = 0.5 * FVector(BoxElem->X, BoxElem->Y, BoxElem->Z) * Scale;
			DrawOrientedWireBox(InPDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, Extent, Color, SDPG_Foreground);
			return;
		}
	case EAggCollisionShape::Sphyl:
		{
			const FKSphylElem* CapsuleElem = static_cast<const FKSphylElem*>(ShapeElem);
			const FVector Scale3DAbs = Scale.GetAbs();
			const double Radius = CapsuleElem->GetScaledRadius(Scale3DAbs);
			const double HalfHeight = CapsuleElem->GetScaledHalfLength(Scale3DAbs);
			DrawWireCapsule(InPDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, Color,
						Radius, HalfHeight,25, SDPG_Foreground, 0, 1.0);
			return;
		}
	case EAggCollisionShape::Sphere:
		{
			const FKSphereElem* SphereElem = static_cast<const FKSphereElem*>(ShapeElem);
			const double Radius = SphereElem->Radius * Scale.GetAbsMin();
			DrawWireSphere(InPDI, Translation, Color, Radius, 25, SDPG_Foreground);
			return;
		}
	default:
		return;
	}
}

void FIKRetargetBodyIntersectIKOp::ResetDebugInfo()
{
	FScopeLock ScopeLock(&DebugDataMutex);
	
	DebugDrawInfo.TargetIntersectTfms.Reset();
	DebugDrawInfo.TargetIntersectDetected.Reset();
	DebugDrawInfo.GoalIntersectTfms.Reset();
}

#endif //WITH_EDITOR

FIKRetargetBodyIntersectIKOpSettings UIKRetargetBodyIntersectController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetBodyIntersectIKOpSettings*>(OpSettingsToControl);
}

void UIKRetargetBodyIntersectController::SetSettings(FIKRetargetBodyIntersectIKOpSettings InSettings)
{
	OpSettingsToControl->CopySettingsAtRuntime(&InSettings);
}

#undef LOCTEXT_NAMESPACE
