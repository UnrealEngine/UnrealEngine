// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeIKOp.h"

#include "IKRigDebugRendering.h"
#include "PhysicsBodyHelpers.h"
#include "RelativeBodyPhysicsHelpers.h"
#include "RelativeConstraintSolver.h"
#include "RelativePinHelpers.h"
#include "Animation/Skeleton.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"

#if WITH_EDITOR
#include "PrimitiveDrawingUtils.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeIKOp)

#define LOCTEXT_NAMESPACE "RelativeIKOp"

// --- FIKRetargetRelativeIKOpSettings Implementations ---

const UClass* FIKRetargetRelativeIKOpSettings::GetControllerType() const
{
	return UIKRetargetRelativeIKController::StaticClass();
}

void FIKRetargetRelativeIKOpSettings::CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom)
{
	static TArray<FName> PropertiesToIgnore = {};
	FIKRetargetOpBase::CopyStructProperties(
		FIKRetargetRelativeIKOpSettings::StaticStruct(),
		InSettingsToCopyFrom,
		this,
		PropertiesToIgnore);
}

// --- FIKRetargetRelativeIKOp Implementations ---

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
		LOCTEXT("MissingIKRig", "{0}, is missing an IK rig. No goals can be updated. "), FText::FromName(GetName())));
		return false;
	}
	
	TargetPhysicsAsset = Settings.TargetPhysicsAssetOverride;

	if (!TargetPhysicsAsset)
	{
		InLog.LogWarning( FText::Format(
		LOCTEXT("MissingPhysicsAssets", "{0}: Both Source and Target Physics Assets must be specified. "), FText::FromName(GetName())));
		return false;
	}

	InitializeBoneChainInfo(InProcessor, ParentRigOp);
	InitializeSkelInfo(InSourceSkeleton, InTargetSkeleton);
	
	// Add all pin bones to the source/target skel lookup tables
	InitializePinData(InProcessor);
	
	// TODO: Remove old cache data
	ResetNotifyCache();
	
	// TODO: Possibly put this in general reset function
	// Force delta-data reset on reinit
	NodeDeltaData.Reset();
	bPropDampingInitialized = false;
	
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
	
	if (!bIsInitialized)
	{
		return;
	}
	
	// Initialize pose overlay per-frame
	TargetPoseOverlay.Reset(OutTargetGlobalPose);
	// Clear target container
	NodeTargetContainer.Reset(0);
	
	// TODO: Remove old cache data
	LoadAttribsFromNotifyCache();
	if (AttributeFrameData.LocalPairPts.IsEmpty())
	{
		return;
	}
	
	// Reset Frame bone constraints
	FrameBoneConstraints.Reset();
	
	// Initialize per-frame node data
	SetupNodeFrameData(InProcessor, InSourceGlobalPose, TargetPoseOverlay);
	// Initialize (if reset) cross-frame node delta data
	SetupNodeDeltaData(InSourceGlobalPose);
	// Initialize targets (movable nodes)
	SetupRelativeIKTargets(InProcessor);
	
	FIKRigGoalContainer& GoalContainer = InProcessor.GetIKRigGoalContainer();
	TArray<FIKRigGoal>& IKGoals = GoalContainer.GetGoalArray();

	// Setup pinned prop bones in target using pin bone settings
	PreupdateTargetPins(TargetPoseOverlay, InProcessor, InSourceGlobalPose);
	
	// TODO: Potentially enable/re-write this to solve from prev goal positions
	// PreupdateTargetOverlayTransforms(TargetPoseOverlay, IKGoals);
	
	// Setup context for constraint computations/solver
	FRelativeConstraintsContext SolverContext = {
		InSourceGlobalPose,
		TargetPoseOverlay,
		AttributeGraphData,
		AttributeFrameData,
		NodeTargetContainer,
		NodeFrameData,
		NodeDeltaData
	};
	
	// Setup compute constraint params
	FRelativeConstraintComputeParams ComputeParams = {
		Settings.bDebugDraw,
		Settings.bIgnoreSourceScale,
		Settings.DistanceWeightMode,
		Settings.DistanceThreshold,
		Settings.DistHalfPointLambda,
		Settings.FloorThreshold,
		Settings.FloorConstraintScalar,
		Settings.FeasibilityLengthBias,
		0.5
	};
	
	// Compute retarget local space pairs
	const double SourceScale = InProcessor.GetSourceScaleFactor();
	ComputePairConstraints(FrameBoneConstraints, SolverContext, ComputeParams, SourceScale);
	
	if (Settings.bApplyImportanceWeighting)
	{
		FRelativeConstraintAmplifyParams AmpParams = {
			Settings.AmplifyCloseThreshold,
			Settings.AmplifyCloseDistance,
			Settings.AmplifyScale
		};
		
		AmplifyConstraintWeights(FrameBoneConstraints, SolverContext, AmpParams);
	}
	
	// TODO: Potentially move this back into solver and just compute internally
	// Setup velocities for solver (prop damping)
	TArray<FVector> Velocity;
	Velocity.Init(FVector::ZeroVector, NodeFrameData.Num());
	for (int32 NodeIdx=0; NodeIdx<NodeFrameData.Num(); ++NodeIdx)
	{
		int32 SourceBoneIdx = NodeFrameData[NodeIdx].SourceSkelIndex;
		if (!InSourceGlobalPose.IsValidIndex(SourceBoneIdx))
		{
			continue;
		}
		
		const FVector BoneLoc = InSourceGlobalPose[SourceBoneIdx].GetLocation();
		const FVector BoneDelta = BoneLoc - NodeDeltaData[NodeIdx].PrevSourceLocation;
		// Velocity[NodeIdx] = (!FMath::IsNearlyZero(InDeltaTime)) ? BoneDelta / InDeltaTime : FVector::ZeroVector;
		Velocity[NodeIdx] = BoneDelta;
	}
	
	// Pull solver params from op settings
	FRelativeConstraintSolverParams SolverParams{
		Settings.ContributionSumWeight,
		Settings.MultiBoneRegularization,
		Settings.PropBoneRegularization,
		Settings.PropScalarLearningRate,
		Settings.PropScalarRange,
		Settings.PropScalarDamping,
		Settings.PropDampingLearningRate,
		Settings.PropDampingRange,
	};
	
	// Update bone goals to relative IK positions
	TArray<FRelativeConstraintSolveResult> SolveDeltas;
	// Apply prop damping if enabled and have already done initial solve (otherwise do normal solve)
	const bool bApplyDamping = Settings.bSolveWithPropDamping && bPropDampingInitialized;
	SolveConstraints(SolveDeltas, FrameBoneConstraints, SolverContext, Velocity, SolverParams, Settings.bSolveWithPropScale, bApplyDamping);
	
#if WITH_EDITOR
	// Have to get pair spaces before overlay is updated
	TArray<FDebugConstraintSpace> ConstraintSpaces;
	BuildSolverPairSpaceDebugInfo(
		ConstraintSpaces,
		FrameBoneConstraints,
		AttributeGraphData,
		NodeFrameData,
		TargetPoseOverlay);
	
#endif //WITH_EDITOR
	
	// Compute target locations for 
	TArray<FVector> TargetLocs;
	LoadTargetLocations(TargetLocs, IKGoals);
	
	// Update pose overlay from (solved) deltas
	ApplyConstraintDeltas(SolverContext, SolveDeltas, TargetLocs);
	
	if (Settings.bEnableIntersectPushOut)
	{
		// Apply pushout (stores in pose overlay)
		IntersectPushOut(TargetPoseOverlay, InProcessor);
	}
	
	// Update ik goals from pose overlay data (pure copy)
	if (!Settings.bDryRun || !Settings.bDebugDraw)
	{
		// Set IK Goals from pose overlay
		UpdateIKGoalTargets(IKGoals, TargetPoseOverlay);
		
		// Update delta accumulators for next frame
		UpdateConstraintNodeDeltas(SolverContext, SolveDeltas, Settings.bSolveWithPropDamping);
		
		// Mark damping initialized after first solve/apply
		bPropDampingInitialized = true;
	}

#if WITH_EDITOR
	UpdateDebugInfo(SourceScale, InProcessor, InSourceGlobalPose, TargetPoseOverlay, SolveDeltas, ConstraintSpaces);
#endif
}

void FIKRetargetRelativeIKOp::RunAfterParent(
	FIKRetargetProcessor& InProcessor,
	const double InDeltaTime,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
	if (!Settings.bApplyPostSolvePinning)
	{
		return;
	}
	
	for (const FRelativePinBoneData& PinData : PinBoneData)
	{
		FName TargetPinBone = PinData.TargetBone;
		int32 TargetBoneIdx = PinData.TargetBoneIndex;
		
		bool bDryRun = Settings.bDryRun && Settings.bDebugDraw;
		
		int32 TargetIdx = NodeTargetContainer.FindTargetByBone(TargetPinBone);
		if (!bDryRun && TargetIdx != INDEX_NONE)
		{
			int32 NodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
			double AttachScale = NodeFrameData[NodeIdx].BaseAttachScale + NodeDeltaData[NodeIdx].AccumDeltaScale;
			FTransform PinTfm = TargetPoseOverlay[TargetBoneIdx];
			PinTfm.SetScale3D(FVector(AttachScale));
			OutTargetGlobalPose[TargetBoneIdx] = PinTfm;
		}
		else
		{
			OutTargetGlobalPose[TargetBoneIdx] = ComputePinBoneTransform(PinData, InProcessor, InSourceGlobalPose, OutTargetGlobalPose);
		}
	}
}

void FIKRetargetRelativeIKOp::AnimGraphPreUpdateMainThread(
	USkeletalMeshComponent& SourceMeshComponent,
	USkeletalMeshComponent& TargetMeshComponent)
{
	// TODO: See if we should disable preupdate calls at the processor level?
	if (!IsEnabled() || !bIsInitialized)
	{
		return;
	}
	
	CacheNotifyData.AnimGraphPreUpdate(SourceMeshComponent, TargetMeshComponent);
}


void FIKRetargetRelativeIKOp::InitializePinData(const FIKRetargetProcessor& Processor)
{
	// get skeletons we are copying from/to
	const FRetargetSkeleton& SourceSkeleton = Processor.GetSkeleton(ERetargetSourceOrTarget::Source);
	const FRetargetSkeleton& TargetSkeleton = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);

	// get retarget pose of source and target
	const TArray<FTransform>& SourceRetargetRefPose = SourceSkeleton.RetargetPoses.GetGlobalRetargetPose();
	const TArray<FTransform>& TargetRetargeRefPose = TargetSkeleton.RetargetPoses.GetGlobalRetargetPose();
	
	PinBoneData.Reset(Settings.PinPropBones.Num());
	for (int32 SettingId = 0; SettingId < Settings.PinPropBones.Num(); ++SettingId)
	{
		const FPinBoneSettings& PinBoneInfo = Settings.PinPropBones[SettingId];
		FName SourceBoneName = PinBoneInfo.SourceBoneName;
		FName TargetBoneName = ApplyBodyMap(SourceBoneName);
		if (SourceBoneName == NAME_None || TargetBoneName == NAME_None)
		{
			continue;
		}
		
		int32 PropBoneIdx = SourceSkeleton.FindBoneIndexByName(SourceBoneName);
		if (PropBoneIdx == INDEX_NONE)
		{
			continue;
		}
		
		int32 TargetBoneIdx = TargetSkeleton.FindBoneIndexByName(TargetBoneName);
		if (TargetBoneIdx == INDEX_NONE)
		{
			continue;
		}
		
		// get relevant transforms from the retarget poses
		FTransform PropBoneParentRefPoseGlobal = GetParentTransform(SourceSkeleton, PropBoneIdx, SourceRetargetRefPose);
		FTransform PropBoneRefPoseGlobal = SourceRetargetRefPose[PropBoneIdx];
		
		FTransform TargetBoneParentRefPoseGlobal = GetParentTransform(TargetSkeleton, TargetBoneIdx, TargetRetargeRefPose);
		FTransform TargetBoneRefPoseGlobal = TargetRetargeRefPose[TargetBoneIdx];
		
		FRelativePinBoneData PinData;
		PinData.TranslationMode = PinBoneInfo.TranslationMode;
		PinData.RotationMode = PinBoneInfo.RotationMode;
		PinData.ScaleMode = PinBoneInfo.ScaleMode;
		
		PinData.TargetBone = TargetBoneName;
		
		PinData.SourceBoneIndex = PropBoneIdx;
		PinData.TargetBoneIndex = TargetBoneIdx;

		PinData.AttachScale = PinBoneInfo.AttachScale;
		PinData.SourceTargetOffsetTfm = PropBoneRefPoseGlobal.GetRelativeTransform(TargetBoneRefPoseGlobal);
		PinData.SourceLocalRefTfm = PropBoneParentRefPoseGlobal.GetRelativeTransform(PropBoneRefPoseGlobal);
		PinData.TargetLocalRefTfm = TargetBoneParentRefPoseGlobal.GetRelativeTransform(TargetBoneRefPoseGlobal);
		PinData.RefRotDelta = TargetBoneRefPoseGlobal.GetRotation() * PropBoneRefPoseGlobal.GetRotation().Inverse();
		
		PinData.PropPhysicsAsset = PinBoneInfo.PropPhysicsAsset;
		
		PinBoneData.Add(PinData);
	}
}

void FIKRetargetRelativeIKOp::PreupdateTargetPins(
	FPoseOverlay& OutPoseOverlay,
	const FIKRetargetProcessor& Processor,
	const TArray<FTransform>& SourcePose)
{
	for (FRelativePinBoneData& PinData : PinBoneData)
	{
		FName TargetPropBone = PinData.TargetBone;
		// Will calculate non-target pins in ApplyAfterParent
		int32 PropTargetIdx = NodeTargetContainer.FindTargetByBone(TargetPropBone);
		if (PropTargetIdx == INDEX_NONE)
		{
			continue;
		}
		
		int32 TargetNodeIdx = NodeTargetContainer.GetNodeIndex(PropTargetIdx);
		int32 TargetBoneIdx = PinData.TargetBoneIndex;
		FTransform PinTransform = ComputePinBoneTransform(PinData, Processor, SourcePose, OutPoseOverlay.GetBasePose());
		// TODO: Should we separately handle scale later (or put this in general computation)?
		if (Settings.bDryRun)
		{
			PinTransform.SetScale3D(FVector(PinData.AttachScale));
		}
		else
		{
			const double AttachScale = NodeFrameData[TargetNodeIdx].BaseAttachScale + NodeDeltaData[TargetNodeIdx].AccumDeltaScale;
			PinTransform.AddToTranslation(NodeDeltaData[TargetNodeIdx].AccumDeltaPos);
			PinTransform.SetScale3D(FVector(AttachScale));
		}
		OutPoseOverlay.OverlayTransform(TargetBoneIdx) = PinTransform;
	}
}

// void FIKRetargetRelativeIKOp::PreupdateTargetOverlayTransforms(FPoseOverlay& OutPoseOverlay, TArray<FIKRigGoal>& IKGoals)
// {
// 	for (int32 TargetIdx = 0; TargetIdx < NodeTargetContainer.NumTargets(); ++TargetIdx)
// 	{
// 		int32 GoalIdx = NodeTargetContainer.GetGoalIndex(TargetIdx);
// 		if (GoalIdx == INDEX_NONE)
// 		{
// 			continue;
// 		}
// 		
// 		FIKRigGoal& TargetIKGoal = IKGoals[GoalIdx];
// 		
// 		int32 TargetNodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
// 		int32 TargetSkelIdx = NodeFrameData[TargetNodeIdx].TargetSkelIndex;
// 		
// 		const FTransform& FKPose = OutPoseOverlay.GetBasePose()[TargetSkelIdx]; 
// 		FVector GoalLoc = FMath::Lerp(FKPose.GetLocation(), TargetIKGoal.Position, TargetIKGoal.PositionAlpha);
// 		
// 		FTransform OutTfm = OutPoseOverlay.OverlayTransform(TargetSkelIdx);
// 		OutTfm.SetLocation(GoalLoc);
// 	}
// }

void FIKRetargetRelativeIKOp::SetupNodeFrameData(const FIKRetargetProcessor& Processor, const TArray<FTransform>& SourcePose, const FPoseOverlay& PoseOverlay)
{
	const FRetargetSkeleton& SourceSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Source);
	const FRetargetSkeleton& TargetSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	// Use last-index + 1 for "Global" bone (currently used for Floor constraints)
	GlobalIndicatorIndex = FMath::Max(SourceSkel.BoneNames.Num(), TargetSkel.BoneNames.Num());
	
	const int32 NumNodes = AttributeGraphData.Nodes.Num();
	NodeFrameData.Init({}, NumNodes);
	
	// TODO: Generalize this as base-setup or specialization for relative ops (pelvis as well)
	// Setup node runtime data
	for (int32 NodeIdx=0; NodeIdx < AttributeGraphData.Nodes.Num(); ++NodeIdx)
	{
		// TODO: More general special (global) bone handling
		FName TargetBoneName = NAME_None;
		bool bGlobalBone = AttributeGraphData.Nodes[NodeIdx].BoneName == FName("Floor"); 
		if (!bGlobalBone)
		{
			// Standard bone/mapping handling (get indices in source/target skel)
			FName SourceBoneName = AttributeGraphData.Nodes[NodeIdx].BoneName;
			int32 SourceBoneIdx = SourceSkel.FindBoneIndexByName(SourceBoneName);
			if (SourceBoneIdx == INDEX_NONE)
			{
				continue;
			}
			
			// TODO: Use IK chains and/or (add) FSimpleBoneMap for mapping
			TargetBoneName = ApplyBodyMap(SourceBoneName);
			int32 TargetBoneIdx = TargetSkel.FindBoneIndexByName(TargetBoneName);
			if (TargetBoneIdx == INDEX_NONE)
			{
				continue;
			}
			
			NodeFrameData[NodeIdx].SourceSkelIndex = SourceBoneIdx;
			NodeFrameData[NodeIdx].TargetSkelIndex = TargetBoneIdx;
			
			// TODO: This is a lot of code, potentially make some helpers for some of these
			// Set up bone delta if valid poses
			if (SourceInitPose != nullptr)
			{
				const FQuat SourceRot = SourceInitPose->GlobalPose[SourceBoneIdx].GetRotation();
				const FQuat TargetInvRot = TargetInitPose->GlobalPose[TargetBoneIdx].GetRotation().Inverse();
				if (SourceRot.ContainsNaN() || TargetInvRot.ContainsNaN())
				{
					continue;
				}
				NodeFrameData[NodeIdx].TargetDeltaRot = TargetInvRot * SourceRot;
			}
			
			// Setup rot/trans/scale for target body (if available)
			const FKShapeElem* ShapeElem = FRelativeBodyPhysHelpers::FindBodyShape(TargetPhysicsAsset, TargetBoneName);
			if (ShapeElem != nullptr)
			{
				const FVector S = FRelativeBodyPhysHelpers::GetBodyOrientedScale(TargetPhysicsAsset, TargetBoneName);
				const FVector T = FRelativeBodyPhysHelpers::GetBodyTranslation(TargetPhysicsAsset, TargetBoneName);
				const FQuat R = FRelativeBodyPhysHelpers::GetBodyRotation(TargetPhysicsAsset, TargetBoneName);
				NodeFrameData[NodeIdx].TargetOffsetTfm = FTransform(R, T, S);
			}
		}
		else
		{
			// Special "global" bone, always > Source/Target skel bones length
			NodeFrameData[NodeIdx].SourceSkelIndex = GlobalIndicatorIndex;
			NodeFrameData[NodeIdx].TargetSkelIndex = GlobalIndicatorIndex;
		}
		
		// Use source transforms for props (not retargeted for now)
		const bool bAttachBone = AttributeGraphData.Nodes[NodeIdx].bAttachBone;
		if (bAttachBone)
		{
			NodeFrameData[NodeIdx].TargetOffsetTfm = AttributeGraphData.Nodes[NodeIdx].LocalOffsetTfm;
		}
		NodeFrameData[NodeIdx].bAccumulateDelta = bAttachBone;
		NodeFrameData[NodeIdx].bIsDamped = bAttachBone && Settings.bSolveWithPropDamping;
		
		// Set up resolved bone chain info for bone if it exists
		// TODO: Potentially only set this up for actual IKGoal targets
		UpdateNodeChainInfo(PoseOverlay, NodeIdx, TargetBoneName);
	}
}

void FIKRetargetRelativeIKOp::SetupNodeDeltaData(const TArray<FTransform>& SourcePose)
{
	// Initialize/reset delta data if sizes/hash don't match (otherwise we leave it alone to keep delta data stable)
	// TODO: Technically only need these for targets right now
	bool bChangedGraphData = GraphUID != AttributeGraphData.UID;
	bool bIncompatSize = NodeFrameData.Num() != NodeDeltaData.Num();
	if (bIncompatSize || bChangedGraphData)
	{
		GraphUID = AttributeGraphData.UID;
		NodeDeltaData.SetNumUninitialized(NodeFrameData.Num());
		for (int32 NodeIdx=0; NodeIdx < NodeFrameData.Num(); ++NodeIdx)
		{
			int32 SourceIdx = NodeFrameData[NodeIdx].SourceSkelIndex;
			const FTransform SourceTfm = (SourcePose.IsValidIndex(SourceIdx)) ? SourcePose[SourceIdx] : FTransform::Identity;
			NodeDeltaData[NodeIdx].PrevSourceLocation = SourceTfm.GetLocation();
			NodeDeltaData[NodeIdx].AccumDeltaPos = FVector::ZeroVector;
			NodeDeltaData[NodeIdx].AccumDeltaScale = 0.0;
		}
		
		bPropDampingInitialized = false;
	}
	
	// Force-reset scale delta accumulator (always relative to base pin scale) if not solving coupled prop scale
	// FIXME: Possibly set this up to just ignore scaling elsewhere instead?
	if (!Settings.bSolveWithPropScale)
	{
		for (int32 NodeIdx=0; NodeIdx < NodeFrameData.Num(); ++NodeIdx)
		{
			NodeDeltaData[NodeIdx].AccumDeltaScale = 0.0;
		}
	}
}

void FIKRetargetRelativeIKOp::SetupRelativeIKTargets(const FIKRetargetProcessor& Processor)
{
	const FIKRigGoalContainer& GoalContainer = Processor.GetIKRigGoalContainer();
	const TArray<FIKRigGoal>& IKGoals = GoalContainer.GetGoalArray();
	
	const FRetargetSkeleton& TargetSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	// TODO: Generalize this as base-setup or specialization for relative ops (pelvis as well)
	// Setup node targets (Either an IK goal or a pin bone)
	// TODO: This specifically adds targets sorted by node idx which makes it (theoretically) possible to binsearch targets on node idx (profile)
	for (int32 NodeIdx=0; NodeIdx < AttributeGraphData.Nodes.Num(); ++NodeIdx)
	{
		int32 TargetBoneIdx = NodeFrameData[NodeIdx].TargetSkelIndex;
		FName TargetBoneName = (TargetSkel.BoneNames.IsValidIndex(TargetBoneIdx)) ? TargetSkel.BoneNames[TargetBoneIdx] : NAME_None;
		if (TargetBoneName == NAME_None || AttributeGraphData.Nodes[NodeIdx].bForceFixed)
		{
			continue;
		}
		
		// Check if we should make this an ik goal target
		int32 IKGoalIdx = IKGoals.IndexOfByPredicate([TargetBoneName](const FIKRigGoal& Other){return Other.BoneName == TargetBoneName;});
		if (IKGoalIdx != INDEX_NONE)
		{
			NodeTargetContainer.AddTarget(NodeIdx, TargetBoneName, IKGoalIdx);
			// TODO: Setting this up only for relik targets/edges and not for relpelvic may cause some slightly incorrect behavior
			NodeFrameData[NodeIdx].bIsFixed = false;
			continue;
		}
		
		FRelativePinBoneData* PinBone = PinBoneData.FindByPredicate([TargetBoneName](const FRelativePinBoneData& Other){return Other.TargetBone == TargetBoneName;});
		if (PinBone)
		{
			NodeTargetContainer.AddTarget(NodeIdx, TargetBoneName, INDEX_NONE);
			// Pin bone settings may have non-unit scale factor
			NodeFrameData[NodeIdx].bIsFixed = false;
			NodeFrameData[NodeIdx].BaseAttachScale = PinBone->AttachScale;
		}
	}
	
	// Link targets to actual edges
	const int32 NumEdgeNodes = AttributeGraphData.EdgeNodes.Num();
	TArray<FTargetEffectPair> EffectPairs;
	EffectPairs.Reserve(NumEdgeNodes);
	for (int32 EdgeNodeIdx=0; EdgeNodeIdx < NumEdgeNodes; ++EdgeNodeIdx)
	{
		int32 NodeIdx = AttributeGraphData.EdgeNodes[EdgeNodeIdx].NodeIndex;
		int32 TargetIdx = NodeTargetContainer.FindTargetIndex(NodeIdx);
		if (TargetIdx == INDEX_NONE)
		{
			continue;
		}
		
		// Effect node for target is it's OWN index (not other index in pair)
		EffectPairs.Add({TargetIdx, EdgeNodeIdx});
	}
	
	NodeTargetContainer.AddTargetEffects(NumEdgeNodes, EffectPairs);
}

void FIKRetargetRelativeIKOp::UpdateNodeChainInfo(const FPoseOverlay& OutPoseOverlay, int32 NodeIdx, FName TargetBoneName)
{
	if (!CacheBoneChains.Contains(TargetBoneName))
	{
		return;
	}
	
	const FResolvedBoneChain* BoneChain = CacheBoneChains[TargetBoneName];

	// Compute chain length using transform list
	double ChainLength = 0.0;
	for (int32 ChainIdx = 1; ChainIdx < BoneChain->BoneIndices.Num(); ++ChainIdx)
	{
		const FVector PosA = OutPoseOverlay[BoneChain->BoneIndices[ChainIdx-1]].GetLocation();
		const FVector PosB = OutPoseOverlay[BoneChain->BoneIndices[ChainIdx]].GetLocation();
		ChainLength += FVector::Distance(PosB, PosA);
	}
	
	NodeFrameData[NodeIdx].ChainStartBoneIndex = BoneChain->BoneIndices[0];
	// TODO: Compare w/ InitialChainLength
	NodeFrameData[NodeIdx].ChainLength = ChainLength;
}

// Apply single/multibody pushout (pose overlay in/out)
void FIKRetargetRelativeIKOp::IntersectPushOut(FPoseOverlay& OutPoseOverlay, FIKRetargetProcessor& Processor)
{
	const UPhysicsAsset* TargetIntersectPhysicsAsset = Settings.IntersectPhysicsAssetOverride;
	if (TargetIntersectPhysicsAsset == nullptr)
	{
		// TODO: Just return instead?
		TargetIntersectPhysicsAsset = TargetPhysicsAsset;
	}
	
	const FRetargetSkeleton& TargetSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	// IntersectBody -> BoneIdx lookup
	TArray<int32> IntersectBodySkelIdx;
	IntersectBodySkelIdx.Reserve(Settings.IntersectBodies.Num());
	for (int32 IntersectIdx=0; IntersectIdx < Settings.IntersectBodies.Num(); ++IntersectIdx)
	{
		int32 SkelIdx = TargetSkel.FindBoneIndexByName(Settings.IntersectBodies[IntersectIdx]);
		IntersectBodySkelIdx.Add(SkelIdx);
	}
	
	// Target -> PinBoneData lookup
	TArray<int32> TargetPinIdx;
	TargetPinIdx.Reserve(NodeTargetContainer.NumTargets());
	for (int32 TargetIdx=0; TargetIdx < NodeTargetContainer.NumTargets(); ++TargetIdx)
	{
		int32 NodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
		int32 TargetSkelIdx = NodeFrameData[NodeIdx].TargetSkelIndex;
		FName BoneName = TargetSkel.BoneNames[TargetSkelIdx];
		int32 PinDataIdx = PinBoneData.IndexOfByPredicate([BoneName](const FRelativePinBoneData& Other){return Other.TargetBone == BoneName;});
		TargetPinIdx.Add(PinDataIdx);
	}
	
	// DFS vars
	TArray<int32> DfsStack;
	TArray<bool> TargetVisited;
	// Target->Glued-cluster index
	TArray<int32> TargetGlueIdx;
	// Target->physbody index (in TargetIntersectPhyAsset)
	TArray<int32> TargetCollisionIdx;
	// Array of glued-clusters (target collections)
	TArray<TArray<int32>> GluedBodies;
	
	// Depth-first search (hard threshold on "glued bodies")
	DfsStack.Reserve(NodeTargetContainer.NumTargets());
	TargetVisited.Init(false, NodeTargetContainer.NumTargets());
	TargetGlueIdx.Init(INDEX_NONE, NodeTargetContainer.NumTargets());
	TargetCollisionIdx.Init(INDEX_NONE, NodeTargetContainer.NumTargets());
	for (int32 TargetIdx = 0; TargetIdx < NodeTargetContainer.NumTargets(); ++TargetIdx)
	{
		int32 TargetNodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
		int32 TargetSkelIdx = NodeFrameData[TargetNodeIdx].TargetSkelIndex;
		FName TargetBoneName = TargetSkel.BoneNames[TargetSkelIdx];
		TargetCollisionIdx[TargetIdx] = TargetIntersectPhysicsAsset->FindBodyIndex(TargetBoneName); 
		
		DfsStack.Push(TargetIdx);
		while (!DfsStack.IsEmpty())
		{
			int32 CheckTargetIdx = DfsStack.Pop();
			if (TargetVisited[CheckTargetIdx])
			{
				continue;
			}
			
			// Mark visited
			TargetVisited[CheckTargetIdx] = true;
			
			// Add new glue body if not already exists
			int32& GluedBodyIdx = TargetGlueIdx[CheckTargetIdx];
			if (GluedBodyIdx == INDEX_NONE)
			{
				GluedBodyIdx = GluedBodies.Num();
				GluedBodies.AddDefaulted();
			}
			
			// Set up new glue body in dfs search
			TArray<int32>& GluedBody = GluedBodies[GluedBodyIdx];
			GluedBody.Add(CheckTargetIdx);
			
			TArrayView<const int32> EffectIndices = NodeTargetContainer.GetEffectIndices(CheckTargetIdx);
			for (int32 EdgeNodeIdx : EffectIndices)
			{
				const FSolverNodeConstraint& BoneConstraint = FrameBoneConstraints[EdgeNodeIdx];
				if (FMath::IsNearlyZero(BoneConstraint.Weight))
				{
					continue;
				}
				
				if (BoneConstraint.SourceDist > Settings.GlueThreshold)
				{
					continue;
				}
				
				int32 OtherEdgeNodeIdx = (EdgeNodeIdx ^ 0x01);
				int32 OtherNodeIdx = AttributeGraphData.EdgeNodes[OtherEdgeNodeIdx].NodeIndex;
				int32 OtherTargetIdx = NodeTargetContainer.FindTargetIndex(OtherNodeIdx);
				
				if (OtherTargetIdx == INDEX_NONE)
				{
					continue;
				}
				
				DfsStack.Push(OtherTargetIdx);
				TargetGlueIdx[OtherTargetIdx] = GluedBodyIdx;
			}
		}
	}
	
	TArray<FVector> GluedBodyDelta;
	GluedBodyDelta.SetNumZeroed(GluedBodies.Num());
	for (int32 IterCount = 0; IterCount < Settings.IntersectPushOutIter; ++IterCount)
	{
		for (int32 GlueBodyIdx=0; GlueBodyIdx < GluedBodies.Num(); ++GlueBodyIdx)
		{
			const TArray<int32>& GluedTargets = GluedBodies[GlueBodyIdx];
			FVector& IntersectDelta = GluedBodyDelta[GlueBodyIdx];
			for (int32 GlueTargetIdx : GluedTargets)
			{
				int32 TargetNodeIdx = NodeTargetContainer.GetNodeIndex(GlueTargetIdx);
				int32 TargetSkelIdx = NodeFrameData[TargetNodeIdx].TargetSkelIndex;
				FName TargetBoneName = TargetSkel.BoneNames[TargetSkelIdx];
				const FTransform& TargetBonePose = OutPoseOverlay[TargetSkelIdx];
				
				int32 TargetCollisionBodyIdx = TargetCollisionIdx[GlueTargetIdx];
				
				bool bAttachBone = AttributeGraphData.Nodes[TargetNodeIdx].bAttachBone;
				
				FVector TargetBoneLoc = TargetBonePose.GetLocation() + IntersectDelta;
				FTransform CollisionProxyTfm = FTransform(TargetBonePose.Rotator(), TargetBoneLoc, TargetBonePose.GetScale3D());
				
				FVector UpdateDelta = FVector::ZeroVector;
				if (bAttachBone) // Props
				{
					int32 PinPropIdx = TargetPinIdx[GlueTargetIdx];
					if (PinPropIdx == INDEX_NONE)
					{
						continue;
					}
					
					const UPhysicsAsset* PropPhysicsAsset = PinBoneData[PinPropIdx].PropPhysicsAsset;
					if (!PropPhysicsAsset)
					{
						continue;
					}
					
					FTransform UpdateTfm = CollisionProxyTfm;
					const FTransform PropAttachTransform = NodeFrameData[TargetNodeIdx].TargetOffsetTfm;
					for (int32 PropBodyIdx=0; PropBodyIdx<PropPhysicsAsset->SkeletalBodySetups.Num(); ++PropBodyIdx)
					{
						const FKAggregateGeom* CollisionProxyAggGeom = &PropPhysicsAsset->SkeletalBodySetups[PropBodyIdx]->AggGeom;
						for (int j = 0; j < Settings.IntersectBodies.Num(); ++j)
						{
							FName BodyName = Settings.IntersectBodies[j];
							int32 BodyPoseIdx = IntersectBodySkelIdx[j];
						
							if (BodyPoseIdx == INDEX_NONE)
							{
								continue;
							}
			
							int32 BodyPhysIdx = TargetIntersectPhysicsAsset->FindBodyIndex(BodyName);
							if (BodyPhysIdx == INDEX_NONE)
							{
								continue;
							}
		
							FTransform BodyTfm = OutPoseOverlay[BodyPoseIdx];
							const FKAggregateGeom* BodyAggGeom = FPhysShapeUtils::FindBodyAggGeom(TargetIntersectPhysicsAsset, BodyName);
							if (!BodyAggGeom)
							{
								continue;
							}

							FVector DeltaDir = FVector::ZeroVector;
							double Dist = FBodyIntersectUtils::CalcIntersectionPairDelta(PropAttachTransform*UpdateTfm, CollisionProxyAggGeom, BodyTfm, BodyAggGeom, DeltaDir);
							if (Dist > 0.0)
							{
								UpdateDelta += Dist * DeltaDir;
								UpdateTfm.SetTranslation(CollisionProxyTfm.GetTranslation() + UpdateDelta);
							}
						}
					}
				}
				else if (TargetCollisionBodyIdx != INDEX_NONE)
				{
					const FKAggregateGeom* CollisionProxyAggGeom = FPhysShapeUtils::FindBodyAggGeom(TargetIntersectPhysicsAsset, TargetBoneName);
					
					FTransform UpdateTfm = CollisionProxyTfm;
					for (int j = 0; j < Settings.IntersectBodies.Num(); ++j)
					{
						FName BodyName = Settings.IntersectBodies[j];
						int32 BodyPoseIdx = IntersectBodySkelIdx[j];
						
						if (BodyPoseIdx == INDEX_NONE)
						{
							continue;
						}
			
						int32 BodyPhysIdx = TargetIntersectPhysicsAsset->FindBodyIndex(BodyName);
						if (BodyPhysIdx == INDEX_NONE)
						{
							continue;
						}

						// Check if body-target/intersect can collide
						if (!TargetIntersectPhysicsAsset->IsCollisionEnabled(TargetCollisionBodyIdx, BodyPhysIdx))
						{
							continue;
						}
			
						FTransform BodyTfm = OutPoseOverlay[BodyPoseIdx];
						const FKAggregateGeom* BodyAggGeom = FPhysShapeUtils::FindBodyAggGeom(TargetIntersectPhysicsAsset, BodyName);
						if (!BodyAggGeom)
						{
							continue;
						}

						FVector DeltaDir = FVector::ZeroVector;
						double Dist = FBodyIntersectUtils::CalcIntersectionPairDelta(UpdateTfm, CollisionProxyAggGeom, BodyTfm, BodyAggGeom, DeltaDir);
						if (Dist > 0.0)
						{
							UpdateDelta += Dist * DeltaDir;
							UpdateTfm.SetTranslation(CollisionProxyTfm.GetTranslation() + UpdateDelta);
						}
					}
				}
				
				IntersectDelta += UpdateDelta;
			}
		}
	}
	
	bool bSetGoals = !Settings.bDebugDraw || !Settings.bDryRun;
	if (bSetGoals)
	{
		for (int32 GlueBodyIdx=0; GlueBodyIdx<GluedBodies.Num(); ++GlueBodyIdx)
		{
			const TArray<int32>& GluedTargets = GluedBodies[GlueBodyIdx];
			const FVector& IntersectDelta = GluedBodyDelta[GlueBodyIdx] * Settings.IntersectOffsetScale;
			for (int32 TargetIdx: GluedTargets)
			{
				int32 NodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
				int32 TargetSkelIdx = NodeFrameData[NodeIdx].TargetSkelIndex;
				
				FTransform& OutPose = OutPoseOverlay.OverlayTransform(TargetSkelIdx);
				OutPose.SetLocation(OutPose.GetLocation() + IntersectDelta);
			}
		}
	}
}

void FIKRetargetRelativeIKOp::LoadTargetLocations(TArray<FVector>& OutTargetLocs, const TArray<FIKRigGoal>& IKGoals)
{
	OutTargetLocs.Reset(NodeTargetContainer.NumTargets());
	for (int32 TargetIdx=0; TargetIdx<NodeTargetContainer.NumTargets(); ++TargetIdx)
	{
		const int32 GoalIdx = NodeTargetContainer.GetGoalIndex(TargetIdx);
		const int32 NodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
		const int32 TargetBoneIdx = NodeFrameData[NodeIdx].TargetSkelIndex;
		FVector TargetLoc = TargetPoseOverlay[TargetBoneIdx].GetLocation();
		
		// TODO: If we enable target poseoverlay update before constraint comp then this loop can just grab pose overlay locs
		// We specifically DON'T update IK goals overlay earlier so we can read same base as from pair constraint setup (that's where deltas are from)
		// For Props, delta will be PrevPropDeltaPos + PosDelta. But since OutPoseOverlay is already overwritten with this PrevPropDeltaPos, still correct here
		
		// Blend toward goal position if it's an IK Goal
		if (GoalIdx != INDEX_NONE)
		{
			const FIKRigGoal& IKGoal = IKGoals[GoalIdx];
			// Goals should always be in comp-space now, see: 
			TargetLoc = FMath::Lerp(TargetLoc, IKGoal.Position, IKGoal.PositionAlpha);
		}
		
		OutTargetLocs.Add(TargetLoc);
	}
}

// Update IK goal targets from pose overlay
void FIKRetargetRelativeIKOp::UpdateIKGoalTargets(TArray<FIKRigGoal>& OutIKGoals, const FPoseOverlay& PoseOverlay)
{
	int32 NumTargets = NodeTargetContainer.NumTargets();
	
	// Update Goals for targets w/ valid goal ref
	for (int32 TargetIdx = 0; TargetIdx < NumTargets; ++TargetIdx)
	{
		int32 GoalIdx = NodeTargetContainer.GetGoalIndex(TargetIdx);
		if (GoalIdx == INDEX_NONE)
		{
			continue;
		}
		
		int32 TargetNodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
		int32 TargetSkelIdx = NodeFrameData[TargetNodeIdx].TargetSkelIndex;
		
		// TODO: Make sure we don't make targets (for non-enabled nodes, but probably leave them in pair list?)
		FIKRigGoal& IKGoal = OutIKGoals[GoalIdx];
		IKGoal.Position = PoseOverlay[TargetSkelIdx].GetLocation();
		IKGoal.PositionAlpha = 1.0;
		IKGoal.PositionSpace = EIKRigGoalSpace::Component;
	}
}

FName FIKRetargetRelativeIKOp::ApplyBodyMap(FName BodyName) const
{
	if (Settings.BodyMapping.IsEmpty() || !Settings.BodyMapping.Contains(BodyName))
	{
		return BodyName;
	}

	return Settings.BodyMapping[BodyName];
}

void FIKRetargetRelativeIKOp::LoadAttribsFromNotifyCache()
{
	LoadAttribsFromNotifyData(AttributeGraphData, AttributeFrameData, CacheNotifyData,
		Settings.AdaptiveTemporalSmoothing, Settings.TemporalSmoothingRadius);
}

void FIKRetargetRelativeIKOp::ResetNotifyCache()
{
	ResetCacheNotifyData(CacheNotifyData);
}


FVector FIKRetargetRelativeIKOp::GoalLocBlendCompSpace(const FIKRigGoal* Goal, const FTransform& BoneTfm) const
{
	if (!Goal->bEnabled)
	{
		return BoneTfm.GetLocation();
	}

	switch (Goal->PositionSpace)
	{
		// FIXME: Should alwasy be comp-space now
		case EIKRigGoalSpace::Additive:
		{
			return FMath::Lerp(FVector::ZeroVector, Goal->Position, Goal->PositionAlpha) + BoneTfm.GetLocation();
		}
		case EIKRigGoalSpace::Component:
		{
			return FMath::Lerp(BoneTfm.GetLocation(), Goal->Position, Goal->PositionAlpha);
		}
		case EIKRigGoalSpace::World:
		default:
		{
			// We assume no World-space goals will be set using retarget stack
		}
	}

	return BoneTfm.GetLocation();
}

void FIKRetargetRelativeIKOp::InitializeBoneChainInfo(const FIKRetargetProcessor& InProcessor, const FIKRetargetRunIKRigOp* ParentRigOp)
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

void FIKRetargetRelativeIKOp::InitializeSkelInfo(const FRetargetSkeleton& InSourceSkeleton, const FTargetSkeleton& InTargetSkeleton)
{
	SourceInitPose = InSourceSkeleton.RetargetPoses.FindRetargetPoseByName(InSourceSkeleton.RetargetPoses.CurrentRetargetPoseName);
	TargetInitPose = InTargetSkeleton.RetargetPoses.FindRetargetPoseByName(InTargetSkeleton.RetargetPoses.CurrentRetargetPoseName);
	
	if (!SourceInitPose || !TargetInitPose)
	{
		SourceInitPose = nullptr;
		TargetInitPose = nullptr;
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

FIKRetargetRelativeIKOpSettings UIKRetargetRelativeIKController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetRelativeIKOpSettings*>(OpSettingsToControl);
}

void UIKRetargetRelativeIKController::SetSettings(FIKRetargetRelativeIKOpSettings InSettings)
{
	OpSettingsToControl->CopySettingsAtRuntime(&InSettings);
}

#if WITH_EDITOR

void FIKRetargetRelativeIKOp::UpdateFromAnimSequence(UAnimSequence* Sequence, float FrameTime)
{
	if (!bIsInitialized)
	{
		return;
	}
	
	CacheNotifyData.UpdateAnimPlayhead(FrameTime);
	CacheNotifyData.UpdateAnimSeqData(Sequence);
}

FCriticalSection FIKRetargetRelativeIKOp::DebugDataMutex;

void FIKRetargetRelativeIKOp::DebugDraw(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& InSourceTransform,
	const FTransform& InComponentTransform,
	const double InComponentScale,
	const FIKRetargetDebugDrawState& InEditorState) const
{
	if (!Settings.bDebugDraw)
	{
		return;
	}
	
	FScopeLock ScopeLock(&DebugDataMutex);
	if (Settings.bDebugDrawBodyPairs)
	{
		// Draw Source body pairs
		DrawConstraintVerts(InPDI, InSourceTransform, 1.0, DebugDrawInfo.SourcePairVerts);

		// Draw target body pairs (Possibly with "full" retarget space display)
		DrawConstraintVerts(InPDI, InComponentTransform, InComponentScale, DebugDrawInfo.TargetPairVerts);
	}
	
	if (Settings.bDebugDrawPhysicsBodies)
	{
		if (Settings.TargetPhysicsAssetOverride)
		{
			// TODO: if only bake source transforms instead of PA, this source draw is meaningless
			DebugDrawBodies(InPDI, InSourceTransform, 1.0, Settings.TargetPhysicsAssetOverride, DebugDrawInfo.SourceBodyInfo, true);
			DebugDrawBodies(InPDI, InComponentTransform, InComponentScale, Settings.TargetPhysicsAssetOverride, DebugDrawInfo.TargetBodyInfo, false);
		}
	}
	
	if (Settings.bDebugDrawBodyTransforms)
	{
		DebugDrawBodyCoords(InPDI, InSourceTransform, 1.0, DebugDrawInfo.SourceTfmInfo);
		DebugDrawBodyCoords(InPDI, InComponentTransform, InComponentScale,  DebugDrawInfo.TargetTfmInfo);
	}

	if (Settings.bDebugDrawRetargetVertAverages)
	{
		// Show retarget contribution average with offsets
		DrawConstraintSpaces(InPDI, InComponentTransform, InComponentScale, DebugDrawInfo.PairRetargetInfo);
	}

	if (Settings.bDebugDrawGoalContributions)
	{
		// Show IK Goals (and contribs)
		DrawSolverGoals(InPDI, InComponentTransform, InComponentScale, DebugDrawInfo.TargetGoals);
	}
}

void FIKRetargetRelativeIKOp::DebugDrawBodies(FPrimitiveDrawInterface* InPDI, const FTransform& BaseTransform, double Scale, UPhysicsAsset* PhysAsset, const TArray<FDebugDrawBodyInfo>& PhysBodies, bool TargetPAForSource) const
{
	for (const FDebugDrawBodyInfo& BodyInfo : PhysBodies)
	{
		FName TargetBodyName = TargetPAForSource? ApplyBodyMap(BodyInfo.BodyName) : BodyInfo.BodyName;
		const FKShapeElem* ShapeElem = FRelativeBodyPhysHelpers::FindBodyShape(PhysAsset, TargetBodyName);
		if (!ShapeElem)
		{
			continue;
		}
		
		FTransform CompTfm = BodyInfo.BoneTfm * BaseTransform;
		if (TargetPAForSource)
		{
			FTransform TargetShapeTfm = ShapeElem->GetTransform();
			FTransform SourceShapeTfm = BodyInfo.RetargetTfm;
			SourceShapeTfm.RemoveScaling();
			
			FVector PhysScale = FRelativeBodyPhysHelpers::CalcReferenceShapeScale3D(ShapeElem);
			CompTfm = TargetShapeTfm.Inverse() * SourceShapeTfm * CompTfm;
			CompTfm.SetScale3D(BodyInfo.RetargetTfm.GetScale3D() / PhysScale);
		}

		// Draw physics body
		if (DebugDrawInfo.TargetDomainBones.Contains(TargetBodyName))
		{
			DebugDrawPhysBody(InPDI, CompTfm, Scale * BodyInfo.Scale, ShapeElem, FLinearColor::Black);
		}
		else
		{
			DebugDrawPhysBody(InPDI, CompTfm, Scale * BodyInfo.Scale, ShapeElem, FLinearColor::Gray);
		}
	}
}

void FIKRetargetRelativeIKOp::DebugDrawPhysBody(FPrimitiveDrawInterface* InPDI, const FTransform& ParentTransform, double Scale, const FKShapeElem* ShapeElem, const FLinearColor& Color) const
{
	FVector AbsBodyScale = (ParentTransform.GetScale3D() * Scale).GetAbs();
	FTransform ParentTransformNoScale(ParentTransform);
	ParentTransformNoScale.RemoveScaling();
	FTransform BodyFrame = ShapeElem->GetTransform() * ParentTransformNoScale;

	const FVector Translation = BodyFrame.GetLocation();
	const FVector UnitXAxis = BodyFrame.GetUnitAxis( EAxis::X );
	const FVector UnitYAxis = BodyFrame.GetUnitAxis( EAxis::Y );
	const FVector UnitZAxis = BodyFrame.GetUnitAxis( EAxis::Z );

	
	switch (ShapeElem->GetShapeType())
	{
	case EAggCollisionShape::Box:
		{
			const FKBoxElem* BoxElem = static_cast<const FKBoxElem*>(ShapeElem);
			const FVector Extent = 0.5 * FVector(BoxElem->X, BoxElem->Y, BoxElem->Z) * AbsBodyScale;
			DrawOrientedWireBox(InPDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, Extent, Color, SDPG_Foreground);
			return;
		}
	case EAggCollisionShape::Sphyl:
		{
			const FKSphylElem* CapsuleElem = static_cast<const FKSphylElem*>(ShapeElem);
			const double Radius =CapsuleElem->GetScaledRadius(AbsBodyScale);
			const double HalfHeight = CapsuleElem->GetScaledHalfLength(AbsBodyScale);
			DrawWireCapsule(InPDI, Translation, UnitXAxis, UnitYAxis, UnitZAxis, Color,
						Radius, HalfHeight,25, SDPG_Foreground, 0, 1.0);
			return;
		}
	case EAggCollisionShape::Sphere:
		{
			const FKSphereElem* SphereElem = static_cast<const FKSphereElem*>(ShapeElem);
			const double Radius = SphereElem->Radius * AbsBodyScale.GetMin();
			DrawWireSphere(InPDI, Translation, Color, Radius, 25, SDPG_Foreground);
			return;
		}
	default:
		return;
	}
}


void FIKRetargetRelativeIKOp::DebugDrawBodyCoords(FPrimitiveDrawInterface* InPDI, const FTransform& BaseTransform, double Scale, const TArray<FDebugBodyTfmInfo>& BodyTfms) const
{
	// Stop scale from making coords too large
	const float MaxScale = 1.0f;
	const float CoordSize = 10.0f * FMath::Min(MaxScale, static_cast<float>(Scale));
	const float CoordThickness = 0.5f * FMath::Min(MaxScale, static_cast<float>(Scale));

	for (const FDebugBodyTfmInfo& BodyTfm : BodyTfms)
	{

		FVector StartV = BaseTransform.TransformPosition(BodyTfm.Center);
		FVector CoordX = BaseTransform.TransformPosition(BodyTfm.TfmX);
		FVector CoordY = BaseTransform.TransformPosition(BodyTfm.TfmY);
		FVector CoordZ = BaseTransform.TransformPosition(BodyTfm.TfmZ);
		
		InPDI->DrawLine(StartV, CoordX, FLinearColor::Red, SDPG_Foreground, CoordThickness);
		InPDI->DrawLine(StartV, CoordY, FLinearColor::Green, SDPG_Foreground, CoordThickness);
		InPDI->DrawLine(StartV, CoordZ, FLinearColor::Blue, SDPG_Foreground, CoordThickness);
	}
}

void FIKRetargetRelativeIKOp::UpdateDebugInfo(
	double SourceScale,
	const FIKRetargetProcessor& Processor,
	const TArray<FTransform>& SourcePose,
	const FPoseOverlay& OutPoseOverlay,
	const TArray<FRelativeConstraintSolveResult>& SolveDeltas,
	const TArray<FDebugConstraintSpace>& PairSpaces)
{
	if (!Settings.bDebugDraw)
	{
		return;
	}
	
	FScopeLock ScopeLock(&DebugDataMutex);
	
	const FRetargetSkeleton& SourceSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Source);
	const FRetargetSkeleton& TargetSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	// Direct copy (computed before overlay updates)
	DebugDrawInfo.PairRetargetInfo = PairSpaces;
	
	// TODO: Allow swapping to solve positions for debugging
	// Make solve contribution info (deltas) relative to final goal location
	BuildSolverGoalDebugInfo(
		DebugDrawInfo.TargetGoals,
		SolveDeltas,
		FrameBoneConstraints,
		NodeTargetContainer,
		NodeFrameData,
		OutPoseOverlay);
	// Make source/target constraint info from 
	BuildConstraintDebugInfo(
		DebugDrawInfo.SourcePairVerts,
		DebugDrawInfo.TargetPairVerts,
		FrameBoneConstraints,
		AttributeGraphData,
		NodeFrameData,
		SourcePose,
		OutPoseOverlay,
		Settings.DebugFullRetargetPairBones);
	
	DebugDrawInfo.TargetDomainBones.Reset(AttributeGraphData.Nodes.Num());
	for (int NodeIdx=0; NodeIdx < AttributeGraphData.Nodes.Num(); ++NodeIdx)
	{
		if(NodeFrameData[NodeIdx].bIsFixed && !AttributeGraphData.Nodes[NodeIdx].bAttachBone)
		{
			FName DomainBody = ApplyBodyMap(AttributeGraphData.Nodes[NodeIdx].BoneName);
			DebugDrawInfo.TargetDomainBones.AddUnique(DomainBody);
		}
	}

	// Cache debug info for source/target bodies
	DebugDrawInfo.SourceBodyInfo.Reset(AttributeGraphData.Nodes.Num());
	DebugDrawInfo.TargetBodyInfo.Reset(AttributeGraphData.Nodes.Num());
	for (int NodeIdx = 0; NodeIdx < NodeFrameData.Num(); ++NodeIdx)
	{
		int SourceBoneIdx = NodeFrameData[NodeIdx].SourceSkelIndex;
		int TargetBoneIdx = NodeFrameData[NodeIdx].TargetSkelIndex;
		
		if (SourceSkel.BoneNames.IsValidIndex(SourceBoneIdx))
		{
			FName SourceBone = SourceSkel.BoneNames[SourceBoneIdx];
			const FTransform& OffsetTfm = AttributeGraphData.Nodes[NodeIdx].LocalOffsetTfm;
			// Need to apply source-scale to bodies since it's directly applied to translations only in source pose
			FTransform SourceScaleTfm{FQuat::Identity, FVector::ZeroVector, FVector(SourceScale)};
			DebugDrawInfo.SourceBodyInfo.Emplace(SourceBone, SourceScale, SourceScaleTfm*SourcePose[SourceBoneIdx], OffsetTfm);
		}
		
		if (TargetSkel.BoneNames.IsValidIndex(TargetBoneIdx))
		{
			FName TargetBone = TargetSkel.BoneNames[TargetBoneIdx];
			const FTransform& TargetTfm = (Settings.bDryRun) ? OutPoseOverlay.GetBasePose()[TargetBoneIdx] : OutPoseOverlay[TargetBoneIdx];
			DebugDrawInfo.TargetBodyInfo.Emplace(TargetBone, 1.0, TargetTfm, FTransform::Identity);
		}
	}

	DebugDrawInfo.SourceTfmInfo.Reset(AttributeGraphData.Nodes.Num());
	DebugDrawInfo.TargetTfmInfo.Reset(AttributeGraphData.Nodes.Num());
	for (int NodeIdx = 0; NodeIdx < NodeFrameData.Num(); ++NodeIdx)
	{
		int SourceBoneIdx = NodeFrameData[NodeIdx].SourceSkelIndex;
		int TargetBoneIdx = NodeFrameData[NodeIdx].TargetSkelIndex;
		
		if (SourceSkel.BoneNames.IsValidIndex(SourceBoneIdx))
		{
			FRelativeBodyTransform SourceFullTfm;
			const FRelativeBodyNodeData& SourceNode = AttributeGraphData.Nodes[NodeIdx]; 
			FTransform SourceBodyRot(SourceNode.LocalOffsetTfm.GetRotation());
			ComputeBodyTransform(SourceFullTfm, SourceNode.LocalOffsetTfm, SourcePose[SourceBoneIdx], FQuat::Identity, SourceScale);

			FVector SourceBodyCenter = ApplyBodyTransform(SourceFullTfm, FVector::ZeroVector);
			FVector SourceBodyX = ApplyBodyTransform(SourceFullTfm, SourceBodyRot.GetUnitAxis(EAxis::X));
			FVector SourceBodyY = ApplyBodyTransform(SourceFullTfm, SourceBodyRot.GetUnitAxis(EAxis::Y));
			FVector SourceBodyZ = ApplyBodyTransform(SourceFullTfm, SourceBodyRot.GetUnitAxis(EAxis::Z));
		
			DebugDrawInfo.SourceTfmInfo.Emplace(SourceBodyCenter, SourceBodyX, SourceBodyY, SourceBodyZ);
		}

		if (TargetSkel.BoneNames.IsValidIndex(TargetBoneIdx))
		{
			FRelativeBodyTransform TargetFullTfm;
			const FRelativeBodyNodeData& SourceNode = AttributeGraphData.Nodes[NodeIdx]; 
			FTransform SourceBodyRot(SourceNode.LocalOffsetTfm.GetRotation());
			// TODO: Decide whether to show updated (or base) pose
			const FTransform& BaseTargetTfm = OutPoseOverlay.GetBasePose()[TargetBoneIdx];
			ComputeBodyTransform(TargetFullTfm, NodeFrameData[NodeIdx].TargetOffsetTfm, BaseTargetTfm, NodeFrameData[NodeIdx].TargetDeltaRot);

			FVector TargetBodyCenter = ApplyBodyTransform(TargetFullTfm, FVector::ZeroVector);
			FVector TargetBodyX = ApplyBodyTransform(TargetFullTfm, SourceBodyRot.GetUnitAxis(EAxis::X));
			FVector TargetBodyY = ApplyBodyTransform(TargetFullTfm, SourceBodyRot.GetUnitAxis(EAxis::Y));
			FVector TargetBodyZ = ApplyBodyTransform(TargetFullTfm, SourceBodyRot.GetUnitAxis(EAxis::Z));
		
			DebugDrawInfo.TargetTfmInfo.Emplace(TargetBodyCenter, TargetBodyX, TargetBodyY, TargetBodyZ);
		}
	}
}

void FIKRetargetRelativeIKOp::ResetDebugInfo()
{
	FScopeLock ScopeLock(&DebugDataMutex);
	
	DebugDrawInfo.SourcePairVerts.Reset();
	DebugDrawInfo.TargetPairVerts.Reset();
	
	DebugDrawInfo.SourceBodyInfo.Reset();
	DebugDrawInfo.TargetBodyInfo.Reset();

	DebugDrawInfo.SourceTfmInfo.Reset();
	DebugDrawInfo.TargetTfmInfo.Reset();
	
	DebugDrawInfo.PairRetargetInfo.Reset();
	DebugDrawInfo.TargetGoals.Reset();
}

#endif //WITH_EDITOR

#undef LOCTEXT_NAMESPACE
