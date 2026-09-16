// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativePelvicMotionOp.h"

#include "RelativeBodyAttribDataHelper.h"
#include "RelativeBodyPhysicsHelpers.h"
#include "RelativeBodyTransform.h"
#include "RelativeBodyVolumeHelpers.h"
#include "RelativeConstraintSolver.h"
#include "RelativePinHelpers.h"
#include "IKRigDebugRendering.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"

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
	if (!Settings.SourcePhysicsAssetOverride || !Settings.TargetPhysicsAssetOverride)
	{
		InLog.LogWarning( FText::Format(
		LOCTEXT("MissingPhysicsAssets", "{0}: Both Source and Target Physics Assets must be specified. "), FText::FromName(GetName())));
		return false;
	}
	
	SourcePelvisBone = InProcessor.GetPelvisBone(ERetargetSourceOrTarget::Source, ERetargetOpsToSearch::ProcessorOps);
	TargetPelvisBone = InProcessor.GetPelvisBone(ERetargetSourceOrTarget::Target, ERetargetOpsToSearch::ProcessorOps);
	if (SourcePelvisBone == NAME_None
		|| TargetPelvisBone == NAME_None
		|| InSourceSkeleton.FindBoneIndexByName(SourcePelvisBone) == INDEX_NONE
		|| InTargetSkeleton.FindBoneIndexByName(TargetPelvisBone) == INDEX_NONE)
	{
		InLog.LogWarning(FText::Format(LOCTEXT("InvalidPelvicBone", "{0}: GetPelvisBone returned invalid pelvis check IKRig settings"), FText::FromName(GetName())));
		return false;
	}
	
	// TODO: Could auto-add pelvic bone, but then we have to have a separate interface for the settings?
	// Verify that the pelvic bone is in our list of tracking volumes
	const FName SourcePelvisBoneName = SourcePelvisBone;
	if (!Settings.TrackingVolumes.FindByPredicate([SourcePelvisBoneName](const FRelativeNodeSettingEntry& Entry){return Entry.SourceBone.BoneName == SourcePelvisBoneName;}))
	{
		InLog.LogWarning(FText::Format(LOCTEXT("MissingPelvicEntry", "{0}: No entry for pelvis bone in Tracking Volumes: {1}"), FText::FromName(GetName()), FText::FromName(SourcePelvisBone)));
		return false;
	}
	
	InitializeSkelInfo(InSourceSkeleton, InTargetSkeleton);
	
	// Add all pin bones to the source/target skel lookup tables
	InitializePinData(InProcessor);
	// Initialize runtime/floor graph
	InitializeRuntimeGraph(InProcessor);
	InitializeRuntimeVolumes(InProcessor);
	
#if WITH_EDITOR
	SetupDebugAttachComponents();
#endif
	
	// TODO: Remove old cache data
	ResetNotifyCache();
	
	// TODO: Possibly put this in general reset function
	// Force delta-data reset on reinit
	NodeDeltaData.Reset();
	bForceReset = false;
    bPelvisDampingInitialized = false;
	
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
	
	const FRetargetSkeleton& SourceSkeleton = InProcessor.GetSkeleton(ERetargetSourceOrTarget::Source);
    int32 SourcePelvisIdx = SourceSkeleton.FindBoneIndexByName(SourcePelvisBone);
	const FRetargetSkeleton& TargetSkeleton = InProcessor.GetSkeleton(ERetargetSourceOrTarget::Target);
	int32 TargetPelvisIdx = TargetSkeleton.FindBoneIndexByName(TargetPelvisBone);
	if (SourcePelvisIdx == INDEX_NONE || TargetPelvisIdx == INDEX_NONE)
	{
		return;
	}
	// Apply delta to all children (recursive)
	TArray<int32> TargetPelvisChildIndices;
	TargetSkeleton.GetChildrenIndicesRecursive(TargetPelvisIdx, TargetPelvisChildIndices);
	
	// Initialize pose overlay per-frame
	TargetPoseOverlay.Reset(OutTargetGlobalPose);
	// Clear target container
	NodeTargetContainer.Reset(0);
	
	
	bUseBakedData = false;
	// // TODO: Remove old cache data
	// LoadAttribsFromNotifyCache();
	if (bValidBakeData)
	{
		// TODO: Generalize this or just do it on bake-side and filter?
		bUseBakedData = AssignPelvisOffsetAnchors();
	}
	
	// NOTE: baked pair data is already populated, but we compute runtime data later
	const FRelativeBodyGraphData& GraphData = (bUseBakedData) ? BakeGraphData : RuntimeGraphData;
	const FRelativeBodyFrameData& FrameData = (bUseBakedData) ? BakeFrameData : RuntimeFrameData;
	
	// Reset Frame bone constraints
	FrameBoneConstraints.Reset();
	
	// Initialize per-frame node data
	SetupNodeFrameData(GraphData, InProcessor, InSourceGlobalPose, TargetPoseOverlay);
	int32 PelvisNodeIdx = NodeFrameData.IndexOfByPredicate([TargetPelvisIdx](const FNodeTargetFrameData& Node){return Node.TargetSkelIndex == TargetPelvisIdx;});
	if (PelvisNodeIdx != INDEX_NONE)
	{
		NodeFrameData[PelvisNodeIdx].bAccumulateDelta = Settings.bSolveWithPelvisDamping;
		NodeFrameData[PelvisNodeIdx].bIsDamped = Settings.bSolveWithPelvisDamping;
	}
	else
	{
		return;
	}
	
	// Initialize (if reset) cross-frame node delta data
	SetupNodeDeltaData(GraphData, InSourceGlobalPose);
	
	// Drop floor node edges if floor is flipped relative to gravity
	VerifyFloorNode(GraphData);
	
	// Initialize targets (movable nodes)
	SetupRelativePelvicTarget(GraphData, InProcessor, TargetPelvisIdx);
	
	// Fail if we didn't properly set up pelvis target
	if (NodeTargetContainer.NumTargets() == 0)
	{
		return;
	}
	
	const double SourceScale = InProcessor.GetSourceScaleFactor();
	{
		// Initial guess Pelivis position based on Anchor Point
		FRelativeBodyTransform SourcePelvisBodyTfm;
		FRelativeBodyTransform TargetPelvisBodyTfm;
		const FNodeTargetFrameData PelvisNodeData = NodeFrameData[PelvisNodeIdx];
		ComputeBodyTransform(SourcePelvisBodyTfm, PelvisNodeData.SourceOffsetTfm, InSourceGlobalPose[SourcePelvisIdx], FQuat::Identity, SourceScale);
		ComputeBodyTransform(TargetPelvisBodyTfm, PelvisNodeData.TargetOffsetTfm, TargetPoseOverlay[TargetPelvisIdx], PelvisNodeData.TargetDeltaRot);

		const FVector SourceAnchorPos = ApplyBodyTransform(SourcePelvisBodyTfm, Settings.InitialAnchor);
		const FVector TargetAnchorPos = ApplyBodyTransform(TargetPelvisBodyTfm, Settings.InitialAnchor);
		const FVector AnchorDelta = Settings.InitialAnchorWeight * (SourceAnchorPos-TargetAnchorPos);
		TargetPoseOverlay.OverlayTransform(TargetPelvisIdx).AddToTranslation(AnchorDelta);
		// Apply delta to all children (recursive)
		for (int32 ChildIdx : TargetPelvisChildIndices)
		{
			TargetPoseOverlay.OverlayTransform(ChildIdx).AddToTranslation(AnchorDelta);
		}
	}

	if (NodeFrameData[PelvisNodeIdx].bAccumulateDelta)
	{
		const FVector AccumDelta = NodeDeltaData[PelvisNodeIdx].AccumDeltaPos;
		TargetPoseOverlay.OverlayTransform(TargetPelvisIdx).AddToTranslation(AccumDelta);
		// Apply delta to all children (recursive)
		for (int32 ChildIdx : TargetPelvisChildIndices)
		{
			TargetPoseOverlay.OverlayTransform(ChildIdx).AddToTranslation(AccumDelta);
		}
	}

	// Setup pinned prop bones in target using pin bone settings
	PreupdateTargetPins(TargetPoseOverlay, InProcessor, InSourceGlobalPose);
	
	// Setup context for constraint computations/solver
	FRelativeConstraintsContext SolverContext = {
		InSourceGlobalPose,
		TargetPoseOverlay,
		GraphData,
		FrameData,
		NodeTargetContainer,
		NodeFrameData,
		EdgeFrameData,
		NodeDeltaData
	};
    		
	// Update bone goals to relative IK positions
	TArray<FRelativeConstraintSolveResult> SolveDeltas;
#if WITH_EDITOR
	TArray<FDebugConstraintSpace> ConstraintSpaces;
#endif //WITH_EDITOR
	for (int32 iter=0; iter<Settings.MaxIterationNumber; iter++)
	{
		if (!bUseBakedData)
		{
			// TODO: Also need runtime setup, such as pin-bounds loaded in here (or update in target pin update above)
			// Compute runtime floor points for constraint solver
			ComputeRuntimePairData(RuntimeFrameData, GraphData, InSourceGlobalPose, SourceScale);
		}
		
		FQuat FloorOrient;
		FVector FloorOffset;
		GetFloorData(FloorOrient, FloorOffset);
		
		// Setup compute constraint params
		FRelativeConstraintComputeParams ComputeParams = {
			Settings.bDebugDraw,
			Settings.bIgnoreSourceScale,
			Settings.DistanceWeightMode,
			Settings.DistanceThreshold,
			Settings.DistHalfPointLambda,
			0.0,
			0.5,
			Settings.FloorThreshold,
			Settings.FloorConstraintScalar,
			FloorOrient,
			FloorOffset,
			0.0,
			0.0
		};
		
		// Compute retarget local space pairs
		ComputePairConstraints(FrameBoneConstraints, SolverContext, ComputeParams, SourceScale);
		// Apply user node weights
		ApplyNodeWeights(GraphData);
		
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
			Velocity[NodeIdx] = (!FMath::IsNearlyZero(InDeltaTime*Settings.DistanceThreshold*Settings.MaxIterationNumber)) ? 10*BoneDelta/(InDeltaTime*Settings.DistanceThreshold*Settings.MaxIterationNumber) : FVector::ZeroVector;
			// Velocity[NodeIdx] = BoneDelta;
		}
		
		// Pull solver params from op settings
		FRelativeConstraintSolverParams SolverParams{
			Settings.ContributionSumWeight,
			Settings.MultiBoneRegularization,
			Settings.PropBoneRegularization,
			0.0,
			0.0,
			0.0,
			Settings.PelvisDampingLearningRate,
			Settings.PelvisDampingRange,
		};
		
		// Apply prop damping if enabled and have already done initial solve (otherwise do normal solve)
		const bool bApplyDamping = Settings.bSolveWithPelvisDamping && bPelvisDampingInitialized;
		SolveConstraints(SolveDeltas, FrameBoneConstraints, SolverContext, Velocity, SolverParams, false, bApplyDamping);
		
#if WITH_EDITOR
		// Have to get pair spaces before overlay is updated
		BuildSolverPairSpaceDebugInfo(
			ConstraintSpaces,
			FrameBoneConstraints,
			GraphData,
			NodeFrameData,
			TargetPoseOverlay);
#endif //WITH_EDITOR
		
		// Update pose overlay from (solved) deltas
		const FVector PelvisBaseLoc = TargetPoseOverlay[TargetPelvisIdx].GetLocation();
		ApplyConstraintDeltas(SolverContext, SolveDeltas, {PelvisBaseLoc});
		const FVector PelvisUpdateLoc = TargetPoseOverlay[TargetPelvisIdx].GetLocation();
		const FVector ApplyDelta = PelvisUpdateLoc - PelvisBaseLoc;
		// Apply delta to all children (recursive)
		TArray<int32> ChildIndices;
		TargetSkeleton.GetChildrenIndicesRecursive(TargetPelvisIdx, ChildIndices);
		for (int32 ChildIdx : ChildIndices)
		{
			TargetPoseOverlay.OverlayTransform(ChildIdx).AddToTranslation(ApplyDelta);
		}
		
		// Update delta accumulators for next frame
		UpdateConstraintNodeDeltas(SolverContext, SolveDeltas, Settings.bSolveWithPelvisDamping);
	}

#if WITH_EDITOR
	UpdateDebugInfo(GraphData, SourceScale, InProcessor, InSourceGlobalPose, TargetPoseOverlay, SolveDeltas, ConstraintSpaces);
#endif

	// Update ik goals from pose overlay data (pure copy)
	if (!Settings.bDryRun || !Settings.bDebugDraw)
	{
		// Add pelvic bone delta to bone/children
		UpdatePelvisTarget(OutTargetGlobalPose, InProcessor, TargetPoseOverlay, TargetPelvisIdx);

		// Update Pin Bone
		for (int32 PinIdx=0; PinIdx < CheckPinData.Num(); ++PinIdx)
		{
			const FRelativePinBoneData& PinData = CheckPinData[PinIdx]; 
			int32 TargetBoneIdx = PinData.TargetBoneIndex;
			const FVector SourcePinScale = FVector(SourcePinScales[PinIdx]);
			FTransform PinTransform = ComputePinBoneTransform(PinData, SourcePinScale, InProcessor, InSourceGlobalPose, OutTargetGlobalPose);
		
			OutTargetGlobalPose[TargetBoneIdx] = PinTransform;
		}

		// Mark damping initialized after first solve/apply
		bPelvisDampingInitialized = true;
	}
}

void FIKRetargetRelativePelvicMotionOp::AnimGraphPreUpdateMainThread(USkeletalMeshComponent& SourceMeshComponent, USkeletalMeshComponent& TargetMeshComponent)
{
	bValidBakeData = false;
	if (!IsEnabled() || !bIsInitialized)
	{
		return;
	}
	
	const FTransform CompTfm = SourceMeshComponent.GetComponentTransform();
	UpdateFloorData(CompTfm);
	
	bValidBakeData = FRelativeBodyAttribDataLoader::LoadAttribData(BakeGraphData, BakeFrameData, 0, SourceMeshComponent);
	
#if WITH_EDITOR
	// Feed editor-only debug-attach preview components into their matching pin
	HookupDebugAttachComponents(TargetMeshComponent);
#endif
	
	// TODO: Gate on baked data (or other things)?
	UpdateCheckPinData(SourceMeshComponent, TargetMeshComponent);
	
	// CacheNotifyData.AnimGraphPreUpdate(SourceMeshComponent, TargetMeshComponent);
}

void FIKRetargetRelativePelvicMotionOp::OnPlaybackReset()
{
	bForceReset = true;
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

	SettingsPinIndex.Init(INDEX_NONE, Settings.CheckPropBones.Num());
	CheckPinData.Reset(Settings.CheckPropBones.Num());
	SourcePinScales.Reset(Settings.CheckPropBones.Num());
	// for (const FPinBoneSettings& PinBoneInfo : Settings.CheckPropBones)
	for (int32 SettingId = 0; SettingId < Settings.CheckPropBones.Num(); ++SettingId)
	{
		const FPinBoneSettings& PinBoneInfo = Settings.CheckPropBones[SettingId];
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

		SettingsPinIndex[SettingId] = CheckPinData.Num();
		CheckPinData.Add(PinData);
		SourcePinScales.Add(1.0);
	}
}

void FIKRetargetRelativePelvicMotionOp::InitializeRuntimeGraph(const FIKRetargetProcessor& Processor)
{
	// This is basically irrelevant for runtime
	// TODO: We do need delta reset functionality based on some runtime thresholds or something
	RuntimeGraphData.UID = 0;
	
	const int32 GuessNumPins = CheckPinData.Num();
	const int32 NumTracking = Settings.TrackingVolumes.Num();
	
	// Clear nodes, edges, etc.
	const int32 GuessNodeNum = NumTracking + (GuessNumPins + 1);
	const int32 GuessEdgeNum = NumTracking * (GuessNumPins + 1);
	
	// Convenience accessors for nodes/edges/edgenodes subarrays
	TArray<FRelativeBodyNodeData>& RelNodes = RuntimeGraphData.Nodes;
	TArray<FRelativeBodyPairData>& RelEdges = RuntimeGraphData.Edges;
	TArray<FRelativeBodyEdgeNodeData>& RelEdgeNodes = RuntimeGraphData.EdgeNodes;
	
	RelNodes.Reset(GuessNodeNum);
	RelEdges.Reset(GuessEdgeNum);
	RelEdgeNodes.Reset(2*GuessEdgeNum);
	
	// Add all tracking (non-moving relative to animation volumes)
	for (const FRelativeNodeSettingEntry& TrackingVolume : Settings.TrackingVolumes)
	{
		RelNodes.Add({
			TrackingVolume.SourceBone.BoneName,
			FTransform::Identity,
			true,
			false,
			false
		});
	}
	
	// Add special "Floor" node
	const int32 FloorNodeIdx = RelNodes.Num();
	const int32 FloorOffsetIdx = 0;
	RelNodes.Add({
		FName("Floor"),
		FTransform::Identity,
		true,
		false,
		false
	});
	
	for (int32 TrackingIdx = 0; TrackingIdx < NumTracking; ++TrackingIdx)
	{
		int32 NodeIdxA = TrackingIdx + FloorOffsetIdx;
		RelEdgeNodes.Add({static_cast<int8>(NodeIdxA), true});
		RelEdgeNodes.Add({static_cast<int8>(FloorNodeIdx), false});
		RelEdges.Add({ERelativeBodyNodeConstraintType::Normal, FVector3f::UpVector});
	}

	// Add all pin nodes (as effectors)
	for (int32 PinIdx=0; PinIdx < Settings.CheckPropBones.Num(); ++PinIdx)
	{
		// Skip unmapped pins
		const FPinBoneSettings& PinBone = Settings.CheckPropBones[PinIdx];
		if (SettingsPinIndex[PinIdx] == INDEX_NONE)
		{
			continue;
		}
    	
		const FName SourceBoneName = PinBone.SourceBone.BoneName;
		const int32 PinNodeIdx = RelNodes.Num();
		RelNodes.Add({
			SourceBoneName,
			FTransform::Identity,
			true,
			true,
			false
		});

		for (int32 TrackingIdx = 0; TrackingIdx < NumTracking; ++TrackingIdx)
		{
			RelEdgeNodes.Add({static_cast<int8>(TrackingIdx), true});
			RelEdgeNodes.Add({static_cast<int8>(PinNodeIdx), false});
			RelEdges.Add({ERelativeBodyNodeConstraintType::Full, FVector3f::ZeroVector});
		}
	}
}

void FIKRetargetRelativePelvicMotionOp::InitializeRuntimeVolumes(const FIKRetargetProcessor& Processor)
{
	RuntimeVolumes.Init({}, RuntimeGraphData.Nodes.Num());
	for (int32 NodeIdx = 0; NodeIdx < RuntimeGraphData.Nodes.Num(); ++NodeIdx)
	{
		FName SourceBoneName = RuntimeGraphData.Nodes[NodeIdx].BoneName;
		FName TargetBoneName = ApplyBodyMap(SourceBoneName);
		if (SourceBoneName == NAME_None || TargetBoneName == NAME_None)
		{
			continue;
		}
		
		if (!FRelativeBodyVolumeHelpers::BuildShapeFromPhysBody(RuntimeVolumes[NodeIdx].SourceVolume, Settings.SourcePhysicsAssetOverride, SourceBoneName, 0, true))
		{
			continue;
		}
		
		if (!FRelativeBodyVolumeHelpers::BuildShapeFromPhysBody(RuntimeVolumes[NodeIdx].TargetVolume, Settings.TargetPhysicsAssetOverride, TargetBoneName, 0, true))
		{
			continue;
		}
		
		RuntimeVolumes[NodeIdx].bValid = true;
	}
}


void FIKRetargetRelativePelvicMotionOp::PreupdateTargetPins(
	FPoseOverlay& OutPoseOverlay,
	const FIKRetargetProcessor& Processor,
	const TArray<FTransform>& SourcePose)
{
	for (int32 PinIdx=0; PinIdx < CheckPinData.Num(); ++PinIdx)
	{
		const FRelativePinBoneData& PinData = CheckPinData[PinIdx]; 
		int32 TargetBoneIdx = PinData.TargetBoneIndex;
		const FVector SourcePinScale = FVector(SourcePinScales[PinIdx]);
		FTransform PinTransform = ComputePinBoneTransform(PinData, SourcePinScale, Processor, SourcePose, OutPoseOverlay.GetBasePose());
		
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

void FIKRetargetRelativePelvicMotionOp::UpdateCheckPinData(const USkeletalMeshComponent& SourceMeshComponent, const USkeletalMeshComponent& TargetMeshComponent)
{
	for (int32 SettingsIdx = 0; SettingsIdx < SettingsPinIndex.Num(); ++SettingsIdx)
	{
		const int32 PinIdx = SettingsPinIndex[SettingsIdx];
		if (PinIdx == INDEX_NONE || !Settings.CheckPropBones.IsValidIndex(SettingsIdx))
		{
			continue;
		}
		
		CheckPinData[PinIdx].bAttached = false;
		CheckPinData[PinIdx].VolumeRotation = FQuat::Identity;
		CheckPinData[PinIdx].VolumeOffset = FVector::ZeroVector;
		CheckPinData[PinIdx].VolumeExtents = FVector::OneVector;
		CheckPinData[PinIdx].PropPhysicsAsset = nullptr;
		
		// TODO: Also a hack to assume scales are same, but probably fine for our cases
		const FTransform SourceTfm = SourceMeshComponent.GetBoneTransform(CheckPinData[PinIdx].SourceBoneIndex, FTransform::Identity);
		SourcePinScales[PinIdx] = SourceTfm.GetScale3D()[0];
		
		USceneComponent* Component = Settings.CheckPropBones[SettingsIdx].AttachedComponent;
		if (!IsValid(Component) || !Component->ShouldRender())
		{
			continue;
		}
		
		// TODO: Check if this is used, drop < 0.01-scale comps
		const FTransform& CompTfm = Component->GetComponentTransform();
		if (FMath::IsNearlyZero(CompTfm.GetScale3D().GetAbsMin(), 0.01))
		{
			continue;
		}
		
		const FTransform& ParentTfm = TargetMeshComponent.GetBoneTransform(CheckPinData[PinIdx].TargetBoneIndex);
		const FBoxSphereBounds Bounds = Component->GetLocalBounds();
		const FTransform RelativeTransform = CompTfm.GetRelativeTransform(ParentTfm);
		const FTransform BoundsTfm = FTransform(Bounds.Origin) * RelativeTransform;
		
		CheckPinData[PinIdx].bAttached = true;
		CheckPinData[PinIdx].VolumeRotation = BoundsTfm.GetRotation();
		CheckPinData[PinIdx].VolumeOffset = BoundsTfm.GetTranslation();
		CheckPinData[PinIdx].VolumeExtents = Bounds.BoxExtent;
		
		if (const USkeletalMeshComponent* SkelMesh = Cast<USkeletalMeshComponent>(Component))
		{
			CheckPinData[PinIdx].PropPhysicsAsset = SkelMesh->GetPhysicsAsset();
		}
		// TODO: Static-mesh specific code
	}
}

void FIKRetargetRelativePelvicMotionOp::SetupNodeFrameData(
	const FRelativeBodyGraphData& GraphData, 
	const FIKRetargetProcessor& Processor,
	const TArray<FTransform>& SourcePose,
	const FPoseOverlay& PoseOverlay)
{
	const FRetargetSkeleton& SourceSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Source);
	const FRetargetSkeleton& TargetSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	// Use last-index + 1 for "Global" bone (currently used for Floor constraints)
	GlobalIndicatorIndex = FMath::Max(SourceSkel.BoneNames.Num(), TargetSkel.BoneNames.Num());
	
	const int32 NumNodes = GraphData.Nodes.Num();
	GraphFloorNodeIndex = INDEX_NONE;
	NodeFrameData.Init({}, NumNodes);
	
	// Setup node runtime data
	for (int32 NodeIdx=0; NodeIdx < GraphData.Nodes.Num(); ++NodeIdx)
	{
		// TODO: More general special (global) bone handling
		FName TargetBoneName = NAME_None;
		bool bGlobalBone = GraphData.Nodes[NodeIdx].BoneName == FName("Floor");
		if (!bGlobalBone)
		{
			// Standard bone/mapping handling (get indices in source/target skel)
			FName SourceBoneName = GraphData.Nodes[NodeIdx].BoneName;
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
			
			// Make per-frame node->pin mapping (INDEX_NONE if not pin)
			const int32 PinIdx = CheckPinData.IndexOfByPredicate([SourceBoneIdx](const FRelativePinBoneData& Pin){return (Pin.SourceBoneIndex == SourceBoneIdx);});
			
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
			
			// Setup rot/trans/scale for source/target body (if available, also weight)
			if (bUseBakedData)
			{
				NodeFrameData[NodeIdx].SourceOffsetTfm = GraphData.Nodes[NodeIdx].LocalOffsetTfm;
				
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
				NodeFrameData[NodeIdx].Weight = 0.0;
				double Weight = 0.0;
				// TODO: Potentially just make different setup for runtime graph nodes
				const FRelativeNodeSettingEntry* EntryPtr = GetRuntimeSettingEntry(NodeIdx);
				
				// TODO: Potentially hook this up separately or more generally if we use hybrid graph
				if (PinIdx != INDEX_NONE)
				{
					const FRelativePinBoneData& PinData = CheckPinData[PinIdx];
					RuntimeVolumes[NodeIdx].bValid = PinData.bAttached;
					const FRelativeBodyVolumeShape UnitSphere{ERelativeBodyVolumeShapeType::Sphere, FVector::ZeroVector, FQuat::Identity, FVector::OneVector};
					const FRelativeBodyVolumeShape PinVol{ERelativeBodyVolumeShapeType::Box, PinData.VolumeOffset, PinData.VolumeRotation, PinData.VolumeExtents};
					RuntimeVolumes[NodeIdx].SourceVolume = (PinData.bAttached) ? PinVol : UnitSphere;
					RuntimeVolumes[NodeIdx].TargetVolume = (PinData.bAttached) ? PinVol : UnitSphere;

					Weight = 1.0;
				}
				else if (!ensure(EntryPtr != nullptr))
				{
					continue;
				}
				else
				{
					Weight = EntryPtr->Weight;
				}
				
				if (!RuntimeVolumes.IsValidIndex(NodeIdx) || !RuntimeVolumes[NodeIdx].bValid)
				{
					continue;
				}
				
				// Set up here so we don't need to redo this later
				NodeFrameData[NodeIdx].SourceOffsetTfm = FRelativeBodyVolumeHelpers::GetVolumePackedTransform(RuntimeVolumes[NodeIdx].SourceVolume);
				NodeFrameData[NodeIdx].TargetOffsetTfm = FRelativeBodyVolumeHelpers::GetVolumePackedTransform(RuntimeVolumes[NodeIdx].TargetVolume);
				
				// Also set pull weight over if we're looking at runtime data
				NodeFrameData[NodeIdx].Weight = Weight; 
			}
			
			// Downweight for source-scales that are very small
			if (PinIdx != INDEX_NONE)
			{
				// TODO: Cleanup the pin/node interface if we can
				// Need to set this up earlier so we actually can gate properly
				const FRelativePinBoneData& PinBone = CheckPinData[PinIdx];
				// Pull source/attach scale factor
				const double SourcePinScale = (PinBone.ScaleMode == EPinBoneScaleMode::CopySourceScale) ? SourcePinScales[PinIdx] : PinBone.AttachScale;
				// Use base-scale w/ small (0.01-0.1 -> 0-1 lerp) to mask low-scale "invis" props/weapons
				const double MinScaleThresh = 0.01 + UE_KINDA_SMALL_NUMBER;
				const double MaxScaleThresh = 0.1;
				const double LinearMapScale = (SourcePinScale - MinScaleThresh) / (MaxScaleThresh - MinScaleThresh);
				const double WeightModifier = FMath::Clamp(LinearMapScale, 0.0, 1.0);
				NodeFrameData[NodeIdx].Weight *= WeightModifier;
			}
			
			// Use source transforms for props (not retargeted for now)
			const bool bAttachBone = GraphData.Nodes[NodeIdx].bAttachBone;
			if (bAttachBone)
			{
				NodeFrameData[NodeIdx].TargetOffsetTfm = GraphData.Nodes[NodeIdx].LocalOffsetTfm*NodeFrameData[NodeIdx].TargetOffsetTfm;
			}
		}
		else
		{
			// Special "global" bone, always > Source/Target skel bones length
			GraphFloorNodeIndex = NodeIdx;
			NodeFrameData[NodeIdx].SourceSkelIndex = GlobalIndicatorIndex;
			NodeFrameData[NodeIdx].TargetSkelIndex = GlobalIndicatorIndex;
			
			// TODO: Do we allow floor node weight to affect baked data?
			NodeFrameData[NodeIdx].Weight = (!bUseBakedData) ? Settings.GroundConstraintWeight : 1.0;
		}
		
		NodeFrameData[NodeIdx].bAccumulateDelta = false;
		NodeFrameData[NodeIdx].bIsDamped = false;
	}
	
	// Setup plane edges special handling for floor (runtime vs. bake cases)
	EdgeFrameData.Init({}, GraphData.Edges.Num());
	for (int32 EdgeIdx=0; EdgeIdx < GraphData.Edges.Num(); ++EdgeIdx)
	{
		EdgeFrameData[EdgeIdx].bIsBaked = bUseBakedData;
		EdgeFrameData[EdgeIdx].ConstraintType = GraphData.Edges[EdgeIdx].ConstraintType;
	}
}

void FIKRetargetRelativePelvicMotionOp::SetupNodeDeltaData(const FRelativeBodyGraphData& GraphData, const TArray<FTransform>& SourcePose)
{
	// Initialize/reset delta data if sizes/hash don't match (otherwise we leave it alone to keep delta data stable)
	bool bChangedGraphData = GraphUID != GraphData.UID;
	bool bIncompatSize = NodeFrameData.Num() != NodeDeltaData.Num();
	if (bForceReset || bIncompatSize || bChangedGraphData)
	{
		GraphUID = GraphData.UID;
		NodeDeltaData.SetNumUninitialized(NodeFrameData.Num());
		for (int32 NodeIdx=0; NodeIdx < NodeFrameData.Num(); ++NodeIdx)
		{
			int32 SourceIdx = NodeFrameData[NodeIdx].SourceSkelIndex;
			const FTransform SourceTfm = (SourcePose.IsValidIndex(SourceIdx)) ? SourcePose[SourceIdx] : FTransform::Identity;
			NodeDeltaData[NodeIdx].PrevSourceLocation = SourceTfm.GetLocation();
			NodeDeltaData[NodeIdx].PrevSourceRotation = SourceTfm.GetRotation();
			// NOTE: unused but should still probably initialize
			NodeDeltaData[NodeIdx].AccumDeltaPos = FVector::ZeroVector;
			NodeDeltaData[NodeIdx].AccumDeltaScale = 0.0;
		}
		
		bForceReset = false;
		bPelvisDampingInitialized = false;
	}
}

void FIKRetargetRelativePelvicMotionOp::SetupRelativePelvicTarget(const FRelativeBodyGraphData& GraphData, const FIKRetargetProcessor& Processor, int32 TargetPelvisIdx)
{
	// Find pelvic bone node
	int32 PelvisNodeIdx = NodeFrameData.IndexOfByPredicate([TargetPelvisIdx](const FNodeTargetFrameData& Node){return Node.TargetSkelIndex == TargetPelvisIdx;});
	if (PelvisNodeIdx == INDEX_NONE)
	{
		return;
	}
	
	// Add pelvis bone target
	NodeTargetContainer.AddTarget(PelvisNodeIdx, TargetPelvisBone, INDEX_NONE);
	
	// Link targets to actual edges
	const int32 NumEdgeNodes = GraphData.EdgeNodes.Num();
	TArray<FTargetEffectPair> EffectPairs;
	EffectPairs.Reset(NumEdgeNodes);
	for (int32 EdgeNodeIdx=0; EdgeNodeIdx < NumEdgeNodes; ++EdgeNodeIdx)
	{
		const int32 OtherEdgeNodeIdx = EdgeNodeIdx ^ 0x01;
		
		const int32 NodeIdx = GraphData.EdgeNodes[EdgeNodeIdx].NodeIndex;
		const int32 OtherNodeIdx = GraphData.EdgeNodes[OtherEdgeNodeIdx].NodeIndex;
		
		// Don't add zero-weight nodes to target effects
		if (FMath::IsNearlyZero(NodeFrameData[NodeIdx].Weight) || FMath::IsNearlyZero(NodeFrameData[OtherNodeIdx].Weight))
		{
			continue;
		}
		
		// Check if this is a pelvis offset anchor (body-side of edge that should "pull" pelvis)
		const FRelativeBodyEdgeNodeData& EdgeNode = GraphData.EdgeNodes[EdgeNodeIdx];
		if (!EdgeNode.bPelvisOffsetAnchor)
		{
			continue;
		}
		
		// Effect node for pelvis target is it's OWN index (not other index in pair)
		EffectPairs.Add({0,EdgeNodeIdx});
	}
	
	NodeTargetContainer.AddTargetEffects(NumEdgeNodes, EffectPairs);
}

void FIKRetargetRelativePelvicMotionOp::ComputeRuntimePairData(FRelativeBodyFrameData& PairData, const FRelativeBodyGraphData& GraphData, const TArray<FTransform>& SourcePose, double SourceScale)
{
	const int32 NumEdges = GraphData.Edges.Num();
	const int32 NumEdgeNodes = GraphData.EdgeNodes.Num();
	PairData.LocalPairPts.Init(FVector3f::ZeroVector, NumEdgeNodes);
	
	// Skip computations if we don't have a floor node in graph
	if (GraphFloorNodeIndex == INDEX_NONE)
	{
		return;
	}
	
	// TODO: We can check this later (per-edge) if we want to support non-floor runtime edges
	/*if (FMath::IsNearlyZero(NodeFrameData[GraphFloorNodeIndex].Weight))
	{
		return;
	}*/
	
	FQuat FloorOrient;
	FVector FloorOffset;
	GetFloorData(FloorOrient, FloorOffset);
	// TODO: May also need to handle scale-pivot cases
	const FTransform FloorTfm = BuildFloorTransform(FloorOrient, FloorOffset, SourceScale);
	
	for (int32 EdgeIdx = 0; EdgeIdx < NumEdges; ++EdgeIdx)
	{
		if (!NodeTargetContainer.IsEdgeActive(EdgeIdx))
		{
			continue;
		}

		const int32 NodeIdxA = GraphData.EdgeNodes[2*EdgeIdx+0].NodeIndex;
		const int32 NodeIdxB = GraphData.EdgeNodes[2*EdgeIdx+1].NodeIndex;
		
		// TODO: Potentially could support non-floor runtime edges
		if (NodeIdxB != GraphFloorNodeIndex)
		{
			continue;
		}

		// Early-out on user weight (node/edge) — already resolved earlier this frame in SetupNodeFrameData.
		const double NodeWeightA = NodeFrameData[NodeIdxA].Weight;
		const double NodeWeightB = NodeFrameData[NodeIdxB].Weight;
		if (FMath::IsNearlyZero(NodeWeightA) || FMath::IsNearlyZero(NodeWeightB))
		{
			continue;
		}

		const int32 SourceBoneIdxA = NodeFrameData[NodeIdxA].SourceSkelIndex;
		if (SourceBoneIdxA == INDEX_NONE)
		{
			continue;
		}

		const FTransform& SourceBoneTfmA = SourcePose[SourceBoneIdxA];
		
		// Volume query needs shape data scaled to match the already-source-scaled bone positions — scaling
		// the shape (rather than the bone transform) is what correctly generalizes to fixed/non-animated
		// nodes like Floor, which never went through the engine's source-scale-with-pivot pass at all.
		const FRelativeBodyVolumeShape& VolShapeA = RuntimeVolumes[NodeIdxA].SourceVolume;
		const FRelativeBodyVolumeShape ScaledShapeA{
			VolShapeA.ShapeType,
			VolShapeA.Offset*SourceScale,
			VolShapeA.Rotation,
			VolShapeA.ScaleSize*SourceScale
		};
		
		// We compute the planar projection and actual gravity-dir constraint as part of special case floor-code in ComputePairConstraints
		const FVector FloorNormal = FloorOrient.RotateVector(FVector::UpVector);
		const FVector SurfaceA = FRelativeBodyVolumeHelpers::ComputeSupportPoint(SourceBoneTfmA, ScaledShapeA, -FloorNormal);
		const FVector PlaneVec = FloorTfm.GetTranslation() - SurfaceA;
		const FVector PlanePt = SurfaceA + PlaneVec.ProjectOnToNormal(-FloorNormal);
		
		// Convert world-space surface points into body-local space — same ComputeBodyTransform/InverseBodyTransform
		// round-trip, same SourceScale, that ComputePairConstraints will use to expand these points back to world.
		FRelativeBodyTransform BodyTfmA;
		FRelativeBodyTransform BodyTfmB;
		ComputeBodyTransform(BodyTfmA, NodeFrameData[NodeIdxA].SourceOffsetTfm, SourceBoneTfmA, FQuat::Identity, SourceScale);
		ComputeBodyTransform(BodyTfmB, NodeFrameData[NodeIdxB].SourceOffsetTfm, FloorTfm, FQuat::Identity, SourceScale);

		PairData.LocalPairPts[2*EdgeIdx+0] = FVector3f(InverseBodyTransform(BodyTfmA, SurfaceA));
		PairData.LocalPairPts[2*EdgeIdx+1] = FVector3f(InverseBodyTransform(BodyTfmB, PlanePt));
	}
}

void FIKRetargetRelativePelvicMotionOp::ApplyNodeWeights(const FRelativeBodyGraphData& GraphData)
{
	for (int32 EdgeIdx=0; EdgeIdx < GraphData.Edges.Num(); ++EdgeIdx)
	{
		// TODO: Should we not bother with this (or always set inactive weight to zero)?
		if (!NodeTargetContainer.IsEdgeActive(EdgeIdx))
		{
			continue;
		}
		
		int32 NodeIdxA = GraphData.EdgeNodes[2*EdgeIdx+0].NodeIndex;
		int32 NodeIdxB = GraphData.EdgeNodes[2*EdgeIdx+1].NodeIndex;
		
		const double NodeWeightA = NodeFrameData[NodeIdxA].Weight;
		const double NodeWeightB = NodeFrameData[NodeIdxB].Weight;
		
		const double WeightMultiplier = sqrt(NodeWeightA * NodeWeightB);
		FrameBoneConstraints[2*EdgeIdx+0].Weight *= WeightMultiplier;
		FrameBoneConstraints[2*EdgeIdx+1].Weight *= WeightMultiplier;
	}
}


const FRelativeNodeSettingEntry* FIKRetargetRelativePelvicMotionOp::GetRuntimeSettingEntry(int32 NodeIdx) const
{
	// Return just the index in tracking volumes (can be past end if it's the floor node but that shouldn't happen anyway)
	if (!Settings.TrackingVolumes.IsValidIndex(NodeIdx))
	{
		return nullptr;
	}
	
	return &Settings.TrackingVolumes[NodeIdx];
}

void FIKRetargetRelativePelvicMotionOp::VerifyFloorNode(const FRelativeBodyGraphData& GraphData)
{
	if (GraphFloorNodeIndex == INDEX_NONE)
	{
		return;
	}
	
	FQuat FloorOrient;
	FVector FloorOffset;
	GetFloorData(FloorOrient, FloorOffset);
	if (!VerifyFloorConstraint(FloorOrient))
	{
		NodeFrameData[GraphFloorNodeIndex].Weight = 0.0;
	}
}

void FIKRetargetRelativePelvicMotionOp::GetFloorData(FQuat& OutFloorOrient, FVector& OutFloorOffset) const
{
	OutFloorOrient = FloorOrientComp;
	OutFloorOffset = FloorOffsetComp;
}

void FIKRetargetRelativePelvicMotionOp::UpdateFloorData(const FTransform& WorldTfm)
{
	if (Settings.GroundPlaneSpace == EGroundPlaneSpace::WorldSpace)
	{
		FloorOrientComp = WorldTfm.InverseTransformRotation(Settings.GroundOrientation);
		FloorOffsetComp = WorldTfm.InverseTransformPosition(Settings.GroundOffset);
	}
	else
	{
		FloorOrientComp = Settings.GroundOrientation;
		FloorOffsetComp = Settings.GroundOffset;
	}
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
	LoadAttribsFromNotifyData(BakeGraphData, BakeFrameData, CacheNotifyData, Settings.AdaptiveTemporalSmoothing, Settings.TemporalSmoothingRadius);
}

bool FIKRetargetRelativePelvicMotionOp::AssignPelvisOffsetAnchors()
{
	bool bAnyAnchors = false;
	const int32 NumEdges = BakeGraphData.Edges.Num();
	for (int32 EdgeIdx = 0; EdgeIdx < NumEdges; ++EdgeIdx)
	{
		FRelativeBodyEdgeNodeData& EdgeNodeA = BakeGraphData.EdgeNodes[2*EdgeIdx+0];
		FRelativeBodyEdgeNodeData& EdgeNodeB = BakeGraphData.EdgeNodes[2*EdgeIdx+1];
		
		// TODO: We should just bake in this data now that we have the graph format (attribs or notify) all the way through
		// Support the possibility that we actually baked this stuff in
		if (EdgeNodeA.bPelvisOffsetAnchor || EdgeNodeB.bPelvisOffsetAnchor)
		{
			bAnyAnchors = true;
			break;
		}

		/*const int32 NodeIdxA = EdgeNodeA.NodeIndex;
		ensure(BakeGraphData.Nodes.IsValidIndex(NodeIdxA));
		
		// TODO: Look at body nodes as well (probably particularly floor constraints to start)
		//       depending on how quickly we get proper anim attrib plumbing
		const FRelativeBodyNodeData& NodeA = BakeGraphData.Nodes[NodeIdxA];
		if (!NodeA.bAttachBone)
		{
			continue;
		}

		const FName BoneName = NodeA.BoneName;
		const bool bAffectPelvis = Settings.CheckPropBones.ContainsByPredicate([&BoneName](const FPinBoneSettings& Pin) { return Pin.SourceBone.BoneName == BoneName; });

		EdgeNodeB.bPelvisOffsetAnchor = bAffectPelvis;
		bAnyAnchors |= bAffectPelvis;*/
	}
	
	return bAnyAnchors;
}

void FIKRetargetRelativePelvicMotionOp::ResetNotifyCache()
{
	ResetCacheNotifyData(CacheNotifyData);
}

#if WITH_EDITOR

void FIKRetargetRelativePelvicMotionOp::UpdateFromAnimSequence(UAnimSequence* Sequence, float FrameTime)
{
	bValidBakeData = false;
	if (!IsEnabled() || !bIsInitialized)
	{
		return;
	}
	
	bValidBakeData = FRelativeBodyAttribDataLoader::LoadAttribDataFromSequence(BakeGraphData, BakeFrameData, 0, Sequence, FrameTime);
	
	// CacheNotifyData.UpdateAnimPlayhead(FrameTime);
	// CacheNotifyData.UpdateAnimSeqData(Sequence);
}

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
	if (Settings.bDebugDrawInitAnchor)
	{
		const float ColorScale =  FMath::Clamp(static_cast<float>(Settings.InitialAnchorWeight), 0.0f, 1.0f);
		
		// Draw Source body pairs
		IKRigDebugRendering::DrawWireCube(InPDI, FTransform(DebugDrawInfo.SourceAnchor)* InSourceTransform, ColorScale*FLinearColor::Yellow, 2.f, 2.f);
		IKRigDebugRendering::DrawWireCube(InPDI, FTransform(DebugDrawInfo.TargetAnchor)* InComponentTransform, ColorScale*FLinearColor::Yellow, static_cast<float>(InComponentScale)*2.f, static_cast<float>(InComponentScale)*2.f);
		IKRigDebugRendering::DrawWireCube(InPDI, FTransform(DebugDrawInfo.TargetPelvisBeforeInit)* InComponentTransform, FLinearColor::Black, static_cast<float>(InComponentScale)*2.f, static_cast<float>(InComponentScale)*2.f);
		DrawDashedLine(InPDI, DebugDrawInfo.TargetPelvisBeforeInit, DebugDrawInfo.TargetAnchor, ColorScale*FLinearColor::Yellow, 2.f, SDPG_Foreground);
	}
	
	if (Settings.bDebugDrawBodyPairs)
	{
		// Draw Source body pairs
		DrawConstraintVerts(InPDI, InSourceTransform, 1.0, DebugDrawInfo.SourcePairVerts, false);

		// Draw target body pairs (Possibly with "full" retarget space display)
		DrawConstraintVerts(InPDI, InComponentTransform, InComponentScale, DebugDrawInfo.TargetPairVerts, false);
	}

	if (Settings.bDebugDrawPhysicsBodies)
	{
		// Baked mode has no real source-side geometry — SourceBodyInfo's shape/draw is a proportional
		// placeholder borrowed from the target body (see DebugDrawBodies). Runtime mode draws real
		// SourceVolume/TargetVolume shapes on both sides.
		DebugDrawBodies(InPDI, InSourceTransform, 1.0, DebugDrawInfo.SourceBodyInfo, bUseBakedData);
		DebugDrawBodies(InPDI, InComponentTransform, InComponentScale, DebugDrawInfo.TargetBodyInfo, bUseBakedData);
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
	const FRelativeBodyGraphData& GraphData,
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
	
	// Set up floor transforms for making constraint draw
	FQuat FloorOrient;
	FVector FloorOffset;
	GetFloorData(FloorOrient, FloorOffset);
	
	const FTransform SourceFloorTfm = BuildFloorTransform(FloorOrient, FloorOffset, SourceScale);
	const FTransform TargetFloorTfm = BuildFloorTransform(FloorOrient, FloorOffset);
	const int32 SourcePelvisIdx = SourceSkel.FindBoneIndexByName(SourcePelvisBone);
	const int32 TargetPelvisIdx = TargetSkel.FindBoneIndexByName(TargetPelvisBone);
	if (SourcePelvisIdx != INDEX_NONE && TargetPelvisIdx != INDEX_NONE)
	{
		int32 PelvisNodeIdx = NodeFrameData.IndexOfByPredicate([TargetPelvisIdx](const FNodeTargetFrameData& Node){return Node.TargetSkelIndex == TargetPelvisIdx;});
	
		// Initial guess Pelivis position based on Anchor Point
		FRelativeBodyTransform SourcePelvisBodyTfm;
		FRelativeBodyTransform TargetPelvisBodyTfm;
		const FNodeTargetFrameData PelvisNodeData = NodeFrameData[PelvisNodeIdx];
		ComputeBodyTransform(SourcePelvisBodyTfm, PelvisNodeData.SourceOffsetTfm, SourcePose[SourcePelvisIdx], FQuat::Identity, SourceScale);
		ComputeBodyTransform(TargetPelvisBodyTfm, PelvisNodeData.TargetOffsetTfm, OutPoseOverlay[TargetPelvisIdx], PelvisNodeData.TargetDeltaRot);
		
		// Debug Info for Anchor Point
		DebugDrawInfo.SourceAnchor = ApplyBodyTransform(SourcePelvisBodyTfm, Settings.InitialAnchor);
		DebugDrawInfo.TargetAnchor = ApplyBodyTransform(TargetPelvisBodyTfm, Settings.InitialAnchor);
		DebugDrawInfo.TargetPelvisBeforeInit = OutPoseOverlay.GetBasePose()[TargetPelvisIdx].GetLocation();
	}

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
		GraphData,
		NodeFrameData,
		SourcePose,
		OutPoseOverlay,
		Settings.DebugFullRetargetPairBones,
		SourceFloorTfm,
		TargetFloorTfm,
		bUseBakedData);

	// Debug body volume (source/target) info
	DebugDrawInfo.SourceBodyInfo.Reset(GraphData.Nodes.Num());
	DebugDrawInfo.TargetBodyInfo.Reset(GraphData.Nodes.Num());
	for (int NodeIdx = 0; NodeIdx < NodeFrameData.Num(); ++NodeIdx)
	{
		bool bIsFixed = NodeFrameData[NodeIdx].bIsFixed;
		int SourceBoneIdx = NodeFrameData[NodeIdx].SourceSkelIndex;
		int TargetBoneIdx = NodeFrameData[NodeIdx].TargetSkelIndex;

		if (SourceSkel.BoneNames.IsValidIndex(SourceBoneIdx))
		{
			FName SourceBone = SourceSkel.BoneNames[SourceBoneIdx];
			FName TargetBone = ApplyBodyMap(SourceBone);

			const FTransform& SourceTfm = NodeFrameData[NodeIdx].SourceOffsetTfm;
			const FTransform& TargetTfm = NodeFrameData[NodeIdx].TargetOffsetTfm;
			FRelativeBodyVolumeShape SourceShape;

			bool bResolvedShape = true;
			FVector RetargetScale = FVector::OneVector;
			FTransform RetargetTfm = FTransform::Identity;
			if (bUseBakedData)
			{
				// Pull shape from phys asset
				RetargetVolumeTargetSourceTfm(RetargetTfm, RetargetScale, SourceTfm, TargetTfm);
				RetargetTfm.ScaleTranslation(SourceScale);
				bResolvedShape = FRelativeBodyVolumeHelpers::BuildShapeFromPhysBody(SourceShape, TargetPhysicsAsset, TargetBone, 0);
			}
			else if (RuntimeVolumes.IsValidIndex(NodeIdx) && RuntimeVolumes[NodeIdx].bValid)
			{
				SourceShape = RuntimeVolumes[NodeIdx].SourceVolume;
			}

			if (bResolvedShape)
			{
				// Need to apply source-scale to bodies since it's directly applied to translations only in source pose
				DebugDrawInfo.SourceBodyInfo.Emplace(SourceBone, SourceScale*RetargetScale, SourcePose[SourceBoneIdx], RetargetTfm, SourceShape, bIsFixed);
			}
		}

		if (TargetSkel.BoneNames.IsValidIndex(TargetBoneIdx))
		{
			FName TargetBone = TargetSkel.BoneNames[TargetBoneIdx];
			const FTransform& TargetTfm = (Settings.bDryRun) ? OutPoseOverlay.GetBasePose()[TargetBoneIdx] : OutPoseOverlay[TargetBoneIdx];
			FRelativeBodyVolumeShape TargetShape;

			bool bResolvedShape = true;
			if (bUseBakedData)
			{
				bResolvedShape = FRelativeBodyVolumeHelpers::BuildShapeFromPhysBody(TargetShape, TargetPhysicsAsset, TargetBone, 0);
			}
			else if (RuntimeVolumes.IsValidIndex(NodeIdx) && RuntimeVolumes[NodeIdx].bValid)
			{
				TargetShape = RuntimeVolumes[NodeIdx].TargetVolume;
			}

			if (bResolvedShape)
			{
				DebugDrawInfo.TargetBodyInfo.Emplace(TargetBone, FVector::OneVector, TargetTfm, FTransform::Identity, TargetShape, bIsFixed);
			}
		}
	}
}

void FIKRetargetRelativePelvicMotionOp::ResetDebugInfo()
{
	FScopeLock ScopeLock(&DebugDataMutex);
	DebugDrawInfo.SourceAnchor = FVector::ZeroVector;
	DebugDrawInfo.TargetAnchor = FVector::ZeroVector;
	DebugDrawInfo.TargetPelvisBeforeInit = FVector::ZeroVector;

	DebugDrawInfo.SourcePairVerts.Reset();
	DebugDrawInfo.TargetPairVerts.Reset();

	DebugDrawInfo.SourceBodyInfo.Reset();
	DebugDrawInfo.TargetBodyInfo.Reset();

	DebugDrawInfo.PairRetargetInfo.Reset();
	DebugDrawInfo.TargetGoals.Reset();
}

// NOTE: Only move-semantics are actually valid but we impl these so full op copy-from-template works
FIKRetargetRelativePelvicMotionOp::FStrongDebugCompHandle::FStrongDebugCompHandle(const FStrongDebugCompHandle&)
{}

FIKRetargetRelativePelvicMotionOp::FStrongDebugCompHandle& FIKRetargetRelativePelvicMotionOp::FStrongDebugCompHandle::operator=(const FStrongDebugCompHandle& Other)
{
	// This should never be called w/ non-null ref
	if (this != &Other)
	{
		MeshCompPtr.Reset();
	}
	return *this;
}

FIKRetargetRelativePelvicMotionOp::FStrongDebugCompHandle::~FStrongDebugCompHandle()
{
	// Just let the object clean itself up (and maybe leak an attach) if any of these
	if (!MeshCompPtr.IsValid() || IsEngineExitRequested() || !IsInGameThread())
	{
		return;
	}
	
	USkeletalMeshComponent* MeshComp = MeshCompPtr.Get();
	if (IsValid(MeshComp))
	{
		MeshComp->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
		MeshComp->UnregisterComponent();
	}
}

void FIKRetargetRelativePelvicMotionOp::SetupDebugAttachComponents()
{
	// Re-attach on the next HookupDebugAttachComponents call, since a reinit may have replaced/rebuilt some of these components
	bDebugAttachNeedsHookup = true;
	DebugAttachComponents.Reset();
	for (FPinBoneSettings& PinBone : Settings.CheckPropBones)
	{
		PinBone.AttachedComponent = nullptr;
	}
}

void FIKRetargetRelativePelvicMotionOp::HookupDebugAttachComponents(USkeletalMeshComponent& TargetMeshComponent)
{
	// Initialize/attach debug components after init/reinit
	if (bDebugAttachNeedsHookup)
	{
		DebugAttachComponents.SetNum(Settings.DebugPelvicAttachMeshes.Num());
		for (int32 DebugIdx = 0; DebugIdx < Settings.DebugPelvicAttachMeshes.Num(); ++DebugIdx)
		{
			USkeletalMesh* DebugMesh = Settings.DebugPelvicAttachMeshes[DebugIdx].SkeletalMesh;
			if (!DebugMesh)
			{
				continue;
			}
			
			DebugAttachComponents[DebugIdx].MeshCompPtr.Reset(NewObject<USkeletalMeshComponent>(GetTransientPackage()));
			DebugAttachComponents[DebugIdx].MeshCompPtr->SetSkeletalMesh(DebugMesh);
		}
		
		for (int32 DebugIdx = 0; DebugIdx < DebugAttachComponents.Num(); ++DebugIdx)
		{
			USkeletalMeshComponent* DebugComponent = DebugAttachComponents[DebugIdx].MeshCompPtr.Get();
			if (!IsValid(DebugComponent))
			{
				continue;
			}

			const FDebugPelvicAttachMesh& DebugSettings = Settings.DebugPelvicAttachMeshes[DebugIdx];
			bool bAttached = DebugComponent->AttachToComponent(&TargetMeshComponent, FAttachmentTransformRules::SnapToTargetIncludingScale, DebugSettings.TargetBone.BoneName);
			if (!bAttached)
			{
				continue;
			}
			
			DebugComponent->RegisterComponentWithWorld(TargetMeshComponent.GetWorld());
			DebugComponent->SetRelativeLocationAndRotation(DebugSettings.OffsetTranslation, DebugSettings.OffsetRotation);
		}

		bDebugAttachNeedsHookup = false;
	}

	// Make sure debug components (valid or null) are hooked in to test AttachedComp code in retarget editor
	for (int32 DebugIdx = 0; DebugIdx < DebugAttachComponents.Num(); ++DebugIdx)
	{
		USkeletalMeshComponent* DebugComponent = DebugAttachComponents[DebugIdx].MeshCompPtr.Get();
		if (!Settings.DebugPelvicAttachMeshes.IsValidIndex(DebugIdx))
		{
			continue;
		}
		
		const FName TargetPinBone = Settings.DebugPelvicAttachMeshes[DebugIdx].TargetBone.BoneName;
		if (TargetPinBone == NAME_None)
		{
			continue;
		}
		
		const int32 PinSettingsIdx = Settings.CheckPropBones.IndexOfByPredicate([this,TargetPinBone](const FPinBoneSettings& Pin){return (ApplyBodyMap(Pin.SourceBone.BoneName) == TargetPinBone);});
		if (PinSettingsIdx == INDEX_NONE)
		{
			continue;
		}

		Settings.CheckPropBones[PinSettingsIdx].AttachedComponent = DebugComponent;
	}
}

FCriticalSection FIKRetargetRelativePelvicMotionOp::DebugDataMutex;

#endif //WITH_EDITOR

#undef LOCTEXT_NAMESPACE
