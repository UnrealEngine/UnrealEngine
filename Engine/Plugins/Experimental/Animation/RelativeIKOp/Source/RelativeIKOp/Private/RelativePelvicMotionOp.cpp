// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativePelvicMotionOp.h"

#include "RelativeBodyPhysicsHelpers.h"
#include "RelativeConstraintSolver.h"
#include "RelativePinHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativePelvicMotionOp)

#define LOCTEXT_NAMESPACE "RelativePelvicMotionOp"

// --- FIKRetargetRelativePelvicMotionOpSettings Implementations ---

const UClass* FIKRetargetRelativePelvicMotionOpSettings::GetControllerType() const
{
	return UIKRetargetRelativePelvicMotionController::StaticClass();
}

void FIKRetargetRelativePelvicMotionOpSettings::CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom)
{
	static TArray<FName> PropertiesToIgnore = {};
	FIKRetargetOpBase::CopyStructProperties(
		FIKRetargetRelativePelvicMotionOpSettings::StaticStruct(),
		InSettingsToCopyFrom,
		this,
		PropertiesToIgnore);
}

#if WITH_EDITOR
USkeleton* FIKRetargetRelativePelvicMotionOpSettings::GetSkeleton(const FName InPropertyName)
{
	// TODO: This is a little misleading this will hit on ANY prop named sourcebone
	if (InPropertyName == GET_MEMBER_NAME_CHECKED(FPinBoneSettings, SourceBone))
	{
		return const_cast<USkeleton*>(SourceSkeletonAsset);
	}

	return const_cast<USkeleton*>(TargetSkeletonAsset);
}
#endif //WITH_EDITOR

// --- FIKRetargetRelativePelvicMotionOp Implementations ---

// Op public interface functions

bool FIKRetargetRelativePelvicMotionOp::Initialize(
	const FIKRetargetProcessor& InProcessor,
	const FRetargetSkeleton& InSourceSkeleton,
	const FTargetSkeleton& InTargetSkeleton,
	const FIKRetargetOpBase* InParentOp,
	FIKRigLogger& InLog)
{
	bIsInitialized = false;
	
	TargetPhysicsAsset = Settings.TargetPhysicsAssetOverride;
	if (!TargetPhysicsAsset)
	{
		InLog.LogWarning( FText::Format(LOCTEXT("MissingPhysicsAssets", "{0}: Target Physics Asset must be specified. "), FText::FromName(GetName())));
		return false;
	}
	
	TargetPelvisBone = InProcessor.GetPelvisBone(ERetargetSourceOrTarget::Target, ERetargetOpsToSearch::ProcessorOps);
	if (TargetPelvisBone == NAME_None
		|| InTargetSkeleton.FindBoneIndexByName(TargetPelvisBone) == INDEX_NONE)
	{
		InLog.LogWarning(FText::Format(LOCTEXT("InvalidPelvicBone", "{0}: GetPelvisBone returned invalid pelvis check IKRig settings"), FText::FromName(GetName())));
		return false;
	}
	
	InitializeSkelInfo(InSourceSkeleton, InTargetSkeleton);
	
	// Add all pin bones to the source/target skel lookup tables
	InitializePinData(InProcessor);
	
	// TODO: Remove old cache data
	ResetNotifyCache();
	
	// TODO: Possibly put this in general reset function
	// Force delta-data reset on reinit
	NodeDeltaData.Reset();
	
	bIsInitialized = true;
	return bIsInitialized;
}

void FIKRetargetRelativePelvicMotionOp::Run(
	FIKRetargetProcessor& InProcessor,
	const double InDeltaTime,
	const TArray<FTransform>& InSourceGlobalPose,
	TArray<FTransform>& OutTargetGlobalPose)
{
#if WITH_EDITOR
	ResetDebugInfo();
#endif //WITH_EDITOR

	if (!bIsInitialized)
	{
		return;
	}
	
	const FRetargetSkeleton& TargetSkeleton = InProcessor.GetSkeleton(ERetargetSourceOrTarget::Target);
	int32 TargetPelvisIdx = TargetSkeleton.FindBoneIndexByName(TargetPelvisBone);
	if (TargetPelvisIdx == INDEX_NONE)
	{
		return;
	}
	
	// Initialize pose overlay per-frame
	TargetPoseOverlay.Reset(OutTargetGlobalPose);
	// Clear target container
	NodeTargetContainer.Reset(0);
	
	// TODO: Remove old cache data
	LoadAttribsFromNotifyCache();
	AssignPelvisOffsetAnchors();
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
	SetupRelativePelvicTarget(InProcessor, TargetPelvisIdx);
	
	// Fail if we didn't properly set up pelvis target
	if (NodeTargetContainer.NumTargets() == 0)
	{
		return;
	}

	// Setup pinned prop bones in target using pin bone settings
	PreupdateTargetPins(TargetPoseOverlay, InProcessor, InSourceGlobalPose);
	
	// Need a real lvalue for edge data even though it's not really used
	TArray<FEdgeTargetFrameData> EdgeData;
	
	// Setup context for constraint computations/solver
	FRelativeConstraintsContext SolverContext = {
		InSourceGlobalPose,
		TargetPoseOverlay,
		AttributeGraphData,
		AttributeFrameData,
		NodeTargetContainer,
		NodeFrameData,
		EdgeData,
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
		0.0,
		0.5
	};
	
	// Compute retarget local space pairs
	const double SourceScale = InProcessor.GetSourceScaleFactor();
	ComputePairConstraints(FrameBoneConstraints, SolverContext, ComputeParams, SourceScale);
	
	// if (Settings.bApplyImportanceWeighting)
	// {
	// 	FRelativeConstraintAmplifyParams AmpParams = {
	// 		Settings.AmplifyCloseThreshold,
	// 		Settings.AmplifyCloseDistance,
	// 		Settings.AmplifyScale
	// 	};
	// 	
	// 	AmplifyConstraintWeights(FrameBoneConstraints, SolverContext, AmpParams);
	// }
	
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
	};
	
	// Update bone goals to relative IK positions
	TArray<FRelativeConstraintSolveResult> SolveDeltas;
	// Apply prop damping if enabled and have already done initial solve (otherwise do normal solve)
	SolveConstraints(SolveDeltas, FrameBoneConstraints, SolverContext, Velocity, SolverParams, false, false);
	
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
	
	// Update pose overlay from (solved) deltas
	const FVector PelvisBaseLoc = TargetPoseOverlay[TargetPelvisIdx].GetLocation();
	ApplyConstraintDeltas(SolverContext, SolveDeltas, {PelvisBaseLoc});
	
	// Update ik goals from pose overlay data (pure copy)
	if (!Settings.bDryRun || !Settings.bDebugDraw)
	{
		// Add pelvic bone delta to bone/children
		UpdatePelvisTarget(OutTargetGlobalPose, InProcessor, TargetPoseOverlay, TargetPelvisIdx);
		
		// Update delta accumulators for next frame
		UpdateConstraintNodeDeltas(SolverContext, SolveDeltas, false);
	}

#if WITH_EDITOR
	UpdateDebugInfo(SourceScale, InProcessor, InSourceGlobalPose, TargetPoseOverlay, SolveDeltas, ConstraintSpaces);
#endif
}

void FIKRetargetRelativePelvicMotionOp::AnimGraphPreUpdateMainThread(USkeletalMeshComponent& SourceMeshComponent, USkeletalMeshComponent& TargetMeshComponent)
{
	if (!IsEnabled() || !bIsInitialized)
	{
		return;
	}
	
	CacheNotifyData.AnimGraphPreUpdate(SourceMeshComponent, TargetMeshComponent);
}

FIKRetargetOpSettingsBase* FIKRetargetRelativePelvicMotionOp::GetSettings()
{
	return &Settings;
}

const UScriptStruct* FIKRetargetRelativePelvicMotionOp::GetSettingsType() const
{
	return FIKRetargetRelativePelvicMotionOpSettings::StaticStruct();
}

const UScriptStruct* FIKRetargetRelativePelvicMotionOp::GetType() const
{
	return FIKRetargetRelativePelvicMotionOp::StaticStruct();
}

FIKRetargetRelativePelvicMotionOpSettings UIKRetargetRelativePelvicMotionController::GetSettings()
{
	return *reinterpret_cast<FIKRetargetRelativePelvicMotionOpSettings*>(OpSettingsToControl);
}

void UIKRetargetRelativePelvicMotionController::SetSettings(FIKRetargetRelativePelvicMotionOpSettings InSettings)
{
	OpSettingsToControl->CopySettingsAtRuntime(&InSettings);
}

// FIKRetargetRelativePelvicMotionOp private functions

void FIKRetargetRelativePelvicMotionOp::InitializeSkelInfo(const FRetargetSkeleton& InSourceSkeleton, const FTargetSkeleton& InTargetSkeleton)
{
	SourceInitPose = InSourceSkeleton.RetargetPoses.FindRetargetPoseByName(InSourceSkeleton.RetargetPoses.CurrentRetargetPoseName);
	TargetInitPose = InTargetSkeleton.RetargetPoses.FindRetargetPoseByName(InTargetSkeleton.RetargetPoses.CurrentRetargetPoseName);
	
	if (!SourceInitPose || !TargetInitPose)
	{
		SourceInitPose = nullptr;
		TargetInitPose = nullptr;
	}
}

void FIKRetargetRelativePelvicMotionOp::InitializePinData(const FIKRetargetProcessor& Processor)
{
	// get skeletons we are copying from/to
	const FRetargetSkeleton& SourceSkeleton = Processor.GetSkeleton(ERetargetSourceOrTarget::Source);
	const FRetargetSkeleton& TargetSkeleton = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);

	// get retarget pose of source and target
	const TArray<FTransform>& SourceRetargetRefPose = SourceSkeleton.RetargetPoses.GetGlobalRetargetPose();
	const TArray<FTransform>& TargetRetargeRefPose = TargetSkeleton.RetargetPoses.GetGlobalRetargetPose();
	
	CheckPinData.Reset(Settings.CheckPropBones.Num());
	for (const FPinBoneSettings& PinBoneInfo : Settings.CheckPropBones)
	// for (int32 SettingId = 0; SettingId < Settings.CheckPropBones.Num(); ++SettingId)
	{
		// const FPinBoneSettings& PinBoneInfo = Settings.CheckPropBones[SettingId];
		FName SourceBoneName = PinBoneInfo.SourceBone.BoneName;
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
		
		CheckPinData.Add(PinData);
	}
}


void FIKRetargetRelativePelvicMotionOp::PreupdateTargetPins(
	FPoseOverlay& OutPoseOverlay,
	const FIKRetargetProcessor& Processor,
	const TArray<FTransform>& SourcePose)
{
	for (FRelativePinBoneData& PinData : CheckPinData)
	{
		FName TargetPropBone = PinData.TargetBone;
		// Will calculate non-target pins in ApplyAfterParent
		int32 PropTargetIdx = NodeTargetContainer.FindTargetByBone(TargetPropBone);
		if (PropTargetIdx == INDEX_NONE)
		{
			continue;
		}
		
		int32 TargetBoneIdx = PinData.TargetBoneIndex;
		FTransform PinTransform = ComputePinBoneTransform(PinData, Processor, SourcePose, OutPoseOverlay.GetBasePose());
		PinTransform.SetScale3D(FVector(PinData.AttachScale));
		
		OutPoseOverlay.OverlayTransform(TargetBoneIdx) = PinTransform;
	}
}

void FIKRetargetRelativePelvicMotionOp::UpdatePelvisTarget(TArray<FTransform>& OutTargetPose, const FIKRetargetProcessor& Processor, const FPoseOverlay& PoseOverlay, int32 TargetPelvisIdx)
{
	const FRetargetSkeleton& TargetSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	// TODO: Could just return applied delta directly, but this just takes the data from update applydelta makes
	const FVector PelvisBaseLoc = PoseOverlay.GetBasePose()[TargetPelvisIdx].GetLocation();
	const FVector PelvisUpdateLoc = PoseOverlay[TargetPelvisIdx].GetLocation();
	
	const FVector ApplyDelta = PelvisUpdateLoc - PelvisBaseLoc;
	
	// Apply to pelvis
	OutTargetPose[TargetPelvisIdx].AddToTranslation(ApplyDelta);
	
	// Apply delta to all children (recursive)
	TArray<int32> ChildIndices;
	TargetSkel.GetChildrenIndicesRecursive(TargetPelvisIdx, ChildIndices);
	for (int32 ChildIdx : ChildIndices)
	{
		OutTargetPose[ChildIdx].AddToTranslation(ApplyDelta);
	}
}

void FIKRetargetRelativePelvicMotionOp::SetupNodeFrameData(
	const FIKRetargetProcessor& Processor,
	const TArray<FTransform>& SourcePose,
	const FPoseOverlay& PoseOverlay)
{
	const FRetargetSkeleton& SourceSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Source);
	const FRetargetSkeleton& TargetSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	// Use last-index + 1 for "Global" bone (currently used for Floor constraints)
	GlobalIndicatorIndex = FMath::Max(SourceSkel.BoneNames.Num(), TargetSkel.BoneNames.Num());
	
	const int32 NumNodes = AttributeGraphData.Nodes.Num();
	NodeFrameData.Init({}, NumNodes);
	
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
		NodeFrameData[NodeIdx].bAccumulateDelta = false;
		NodeFrameData[NodeIdx].bIsDamped = false;
	}
}

void FIKRetargetRelativePelvicMotionOp::SetupNodeDeltaData(const TArray<FTransform>& SourcePose)
{
	// Initialize/reset delta data if sizes/hash don't match (otherwise we leave it alone to keep delta data stable)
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
			// NOTE: unused but should still probably initialize
			NodeDeltaData[NodeIdx].AccumDeltaPos = FVector::ZeroVector;
			NodeDeltaData[NodeIdx].AccumDeltaScale = 0.0;
		}
	}
}

void FIKRetargetRelativePelvicMotionOp::SetupRelativePelvicTarget(const FIKRetargetProcessor& Processor, int32 TargetPelvisIdx)
{
	// Find pelvic bone node
	int32 PelvisNodeIdx = NodeFrameData.IndexOfByPredicate([TargetPelvisIdx](const FNodeTargetFrameData& Node){return Node.TargetSkelIndex == TargetPelvisIdx;});
	if (PelvisNodeIdx == INDEX_NONE)
	{
		UE_LOGF(LogAnimation, Warning, "---- Pelvic bone idx not in bake data: %ls, %d", *TargetPelvisBone.ToString(), TargetPelvisIdx);
		return;
	}
	
	// Add pelvis bone target
	NodeTargetContainer.AddTarget(PelvisNodeIdx, TargetPelvisBone, INDEX_NONE);
	
	// Link targets to actual edges
	const int32 NumEdgeNodes = AttributeGraphData.EdgeNodes.Num();
	TArray<FTargetEffectPair> EffectPairs;
	EffectPairs.Reset(NumEdgeNodes);
	for (int32 EdgeNodeIdx=0; EdgeNodeIdx < NumEdgeNodes; ++EdgeNodeIdx)
	{
		// Check if this is a pelvis offset anchor (body-side of edge that should "pull" pelvis)
		const FRelativeBodyEdgeNodeData& EdgeNode = AttributeGraphData.EdgeNodes[EdgeNodeIdx];
		if (!EdgeNode.bPelvisOffsetAnchor)
		{
			continue;
		}
		
		// Effect node for pelvis target is it's OWN index (not other index in pair)
		EffectPairs.Add({0,EdgeNodeIdx});
	}
	
	NodeTargetContainer.AddTargetEffects(NumEdgeNodes, EffectPairs);
}


FName FIKRetargetRelativePelvicMotionOp::ApplyBodyMap(FName BodyName) const
{
	if (Settings.BodyMapping.IsEmpty() || !Settings.BodyMapping.Contains(BodyName))
	{
		return BodyName;
	}

	return Settings.BodyMapping[BodyName];
}


void FIKRetargetRelativePelvicMotionOp::LoadAttribsFromNotifyCache()
{
	LoadAttribsFromNotifyData(AttributeGraphData, AttributeFrameData, CacheNotifyData,
		Settings.AdaptiveTemporalSmoothing, Settings.TemporalSmoothingRadius);
}

void FIKRetargetRelativePelvicMotionOp::AssignPelvisOffsetAnchors()
{
	const int32 NumEdges = AttributeGraphData.Edges.Num();
	for (int32 EdgeIdx = 0; EdgeIdx < NumEdges; ++EdgeIdx)
	{
		FRelativeBodyEdgeNodeData& EdgeNodeA = AttributeGraphData.EdgeNodes[2*EdgeIdx+0];
		FRelativeBodyEdgeNodeData& EdgeNodeB = AttributeGraphData.EdgeNodes[2*EdgeIdx+1];

		const int32 NodeIdxA = EdgeNodeA.NodeIndex;
		ensure(AttributeGraphData.Nodes.IsValidIndex(NodeIdxA));
		
		// TODO: Look at body nodes as well (probably particularly floor constraints to start)
		//       depending on how quickly we get proper anim attrib plumbing
		const FRelativeBodyNodeData& NodeA = AttributeGraphData.Nodes[NodeIdxA];
		if (!NodeA.bAttachBone)
		{
			continue;
		}

		const FName BoneName = NodeA.BoneName;
		const bool bAffectPelvis = Settings.CheckPropBones.ContainsByPredicate([&BoneName](const FPinBoneSettings& Pin) { return Pin.SourceBone.BoneName == BoneName; });

		EdgeNodeB.bPelvisOffsetAnchor = bAffectPelvis;
	}
}

void FIKRetargetRelativePelvicMotionOp::ResetNotifyCache()
{
	ResetCacheNotifyData(CacheNotifyData);
}

#if WITH_EDITOR

void FIKRetargetRelativePelvicMotionOp::DebugDraw(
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

	if (Settings.bDebugDrawRetargetVertAverages)
	{
		// Show retarget contribution average with offsets
		DrawConstraintSpaces(InPDI, InComponentTransform, InComponentScale, DebugDrawInfo.PairRetargetInfo);
	}

	if (Settings.bDebugDrawGoalContributions)
	{
		// Show pelvis target (and contribs)
		DrawSolverGoals(InPDI, InComponentTransform, InComponentScale, DebugDrawInfo.TargetGoals);
	}
}

void FIKRetargetRelativePelvicMotionOp::UpdateDebugInfo(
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

	// Direct copy (computed before overlay updates)
	DebugDrawInfo.PairRetargetInfo = PairSpaces;

	// Make solve contribution info (deltas) relative to final goal location
	BuildSolverGoalDebugInfo(
		DebugDrawInfo.TargetGoals,
		SolveDeltas,
		FrameBoneConstraints,
		NodeTargetContainer,
		NodeFrameData,
		OutPoseOverlay);

	// Make source/target constraint info
	BuildConstraintDebugInfo(
		DebugDrawInfo.SourcePairVerts,
		DebugDrawInfo.TargetPairVerts,
		FrameBoneConstraints,
		AttributeGraphData,
		NodeFrameData,
		SourcePose,
		OutPoseOverlay,
		Settings.DebugFullRetargetPairBones);
}

void FIKRetargetRelativePelvicMotionOp::ResetDebugInfo()
{
	FScopeLock ScopeLock(&DebugDataMutex);

	DebugDrawInfo.SourcePairVerts.Reset();
	DebugDrawInfo.TargetPairVerts.Reset();

	DebugDrawInfo.PairRetargetInfo.Reset();
	DebugDrawInfo.TargetGoals.Reset();
}

FCriticalSection FIKRetargetRelativePelvicMotionOp::DebugDataMutex;

#endif //WITH_EDITOR

#undef LOCTEXT_NAMESPACE
