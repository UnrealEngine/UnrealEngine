// Copyright Epic Games, Inc. All Rights Reserved.

#include "RelativeIKOp.h"

#include "BonePose.h"
#include "IKRigDebugRendering.h"
#include "PhysicsBodyHelpers.h"
#include "RelativeBodyAnimNotifies.h"
#include "RelativeConstraintSolver.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/SkeletalBodySetup.h"
#include "Retargeter/IKRetargetProcessor.h"
#include "Retargeter/RetargetOps/RunIKRigOp.h"
#include "UObject/Package.h"

#if WITH_EDITOR
#include "PrimitiveDrawingUtils.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeIKOp)

#define LOCTEXT_NAMESPACE "RelativeIKOp"

// --- FRelativeIKCacheNotifyData Implementation ---
// TODO: Remove once we've fully integrated anim attributes

void FRelativeIKCacheNotifyData::AnimGraphPreUpdate(USkeletalMeshComponent& SourceMeshComponent, USkeletalMeshComponent& TargetMeshComponent)
{
	const FAnimMontageInstance* PrevMontageInstance = MontageInstance;
	MontageInstance = nullptr;

	UAnimInstance* SourceAnimInstance = SourceMeshComponent.GetAnimInstance();
	if (!SourceAnimInstance)
	{
		return;
	}
	
	MontageInstance = SourceAnimInstance->GetActiveMontageInstance();
	if (MontageInstance)
	{
		// Early-out for montages
		if (MontageInstance == PrevMontageInstance)
		{
			PreUpdateMontagePlayhead();
			return;
		}
		
		SetupRelativeIKNotifyInfoMontage();
		return;
	}

	UpdateRelativeIKNotifyInfoAnimSeq(SourceAnimInstance);
}

void FRelativeIKCacheNotifyData::PreUpdateMontagePlayhead()
{
	if (!MontageInstance)
	{
		UpdateAnimPlayhead(-1.0f);
		return;
	}
	
	float MontageTime = MontageInstance->GetPosition();
	if (MontageTime < SegmentStartTime || MontageTime > SegmentEndTime)
	{
		UpdateAnimPlayhead(-1.0f);
		return;
	}
	
	UpdateAnimPlayhead(MontageTime - SegmentStartTime);
}

void FRelativeIKCacheNotifyData::SetupRelativeIKNotifyInfoMontage()
{
	ResetCacheNotifyInfo();
	
	CacheSourceAnimSequence = nullptr;
	UAnimMontage* Montage = MontageInstance->Montage;
	if (!Montage)
	{
		return;
	}
	
	for (const FSlotAnimationTrack& SlotTrack : Montage->SlotAnimTracks)
	{
		for (const FAnimSegment& Segment : SlotTrack.AnimTrack.AnimSegments)
		{
			const TObjectPtr<UAnimSequenceBase>& SeqRef = Segment.GetAnimReference();
			UAnimSequence* AnimSeq = Cast<UAnimSequence>(SeqRef.Get());
			if (!AnimSeq)
			{
				continue;
			}

			// TODO: This loop only really works w/ at most one of each notify
			for (const FAnimNotifyEvent& NotifyEvent : SeqRef->Notifies)
			{
				const TObjectPtr<UAnimNotify>& Notify = NotifyEvent.Notify;
				if (Cast<URelativeBodyBakeAnimNotify>(Notify) || Cast<URelativePropsBakeAnimNotify>(Notify))
				{
					UpdateAnimSeqData(AnimSeq);
					
					// Have to cache these for quick updating montage frame-time
					SegmentStartTime = Segment.AnimStartTime;
					SegmentEndTime = Segment.AnimEndTime;
					PreUpdateMontagePlayhead();
					return;
				}
			}
		}
	}
}

void FRelativeIKCacheNotifyData::UpdateRelativeIKNotifyInfoAnimSeq(UAnimInstance* SourceAnimInstance)
{
	// Get source tick records
	TMap<FName, FAnimGroupInstance> SyncGroupTickRecords = SourceAnimInstance->GetSyncGroupMapRead();
	TArray<FAnimTickRecord> UngroupedTickRecords = SourceAnimInstance->GetUngroupedActivePlayersRead();

	// Check for active players with baked notify data, keep hightest blend amount
	float MaxBlend = -1.0f;
	const FAnimTickRecord* MaxNotifyRecord = nullptr;
	auto ProcessTickRecords = [&MaxBlend,&MaxNotifyRecord](const TArray<FAnimTickRecord>& ActivePlayers)
		{
			for (const FAnimTickRecord& ActivePlayer : ActivePlayers)
			{
				if ( ActivePlayer.EffectiveBlendWeight <= MaxBlend )
				{
					continue;
				}
				if (UAnimSequence* Sequence = Cast<UAnimSequence>(ActivePlayer.SourceAsset))
				{
					// Used to determine which notifies should we considered "active".
					// check(ActivePlayer.DeltaTimeRecord->IsPreviousValid())
					for (const FAnimNotifyEvent& NotifyEvent : Sequence->Notifies)
					{
						if (URelativeBodyBakeAnimNotify* BakedNotifyInfo = Cast<URelativeBodyBakeAnimNotify>(NotifyEvent.Notify))
						{
							MaxBlend = ActivePlayer.EffectiveBlendWeight;
							MaxNotifyRecord = &ActivePlayer;
						}
						else if (URelativePropsBakeAnimNotify* PropInfo = Cast<URelativePropsBakeAnimNotify>(NotifyEvent.Notify))
						{
							MaxBlend = ActivePlayer.EffectiveBlendWeight;
							MaxNotifyRecord = &ActivePlayer;
						}
					}
				}
			}
		};
	
	// Find all the anim sequences (with sync groups) we updated this tick.
	for (const TTuple<FName, FAnimGroupInstance>& SyncGroupPair : SyncGroupTickRecords)
	{
		ProcessTickRecords(SyncGroupPair.Value.ActivePlayers);
	}
	
	// Find all the anim sequences (no sync groups) we updated this tick.
	ProcessTickRecords(UngroupedTickRecords);
	
	float FrameTime = 0.0f;
	UAnimSequence* AnimSeq = nullptr;
	if (MaxNotifyRecord)
	{
		if (MaxNotifyRecord->DeltaTimeRecord->IsPreviousValid())
		{
			FrameTime = MaxNotifyRecord->DeltaTimeRecord->GetPrevious() + MaxNotifyRecord->DeltaTimeRecord->Delta;
		}
		else
		{
			FrameTime = MaxNotifyRecord->DeltaTimeRecord->Delta;
		}
		AnimSeq = Cast<UAnimSequence>(MaxNotifyRecord->SourceAsset);
	}

	UpdateAnimPlayhead(FrameTime);
	UpdateAnimSeqData(AnimSeq);
}

void FRelativeIKCacheNotifyData::UpdateAnimPlayhead(float FrameTime)
{
	AnimSeqPlayHead = FrameTime;
}

void FRelativeIKCacheNotifyData::UpdateAnimSeqData(UAnimSequence* Sequence)
{
	if (Sequence == CacheSourceAnimSequence)
	{
		return;
	}

	ResetCacheNotifyInfo();
	CacheSourceAnimSequence = Sequence;
	
	if (!Sequence)
	{
		return;
	}

	// TODO: This loop only really works w/ at most one of each notify
	for (const FAnimNotifyEvent& NotifyEvent : CacheSourceAnimSequence->Notifies)
	{
		if (URelativeBodyBakeAnimNotify* BakedNotifyInfo = Cast<URelativeBodyBakeAnimNotify>(NotifyEvent.Notify))
		{
			UpdateCacheNotifyInfo(BakedNotifyInfo);
		}
		else if (URelativePropsBakeAnimNotify* PropInfo = Cast<URelativePropsBakeAnimNotify>(NotifyEvent.Notify))
		{
			UpdateCachePropNotifyInfo(PropInfo);
		}
	}
	
	// Set UID to Package+FName hash (index) of animseq
	CachedUID = HashCombine(
		GetTypeHash(Sequence->GetPackage()->GetFName()),
		GetTypeHash(Sequence->GetFName()));
}

void FRelativeIKCacheNotifyData::ResetCacheNotifyInfo()
{
	CachedUID = 0;
	SegmentStartTime = -1.0f;
	SegmentEndTime = -1.0f;
	CachedNotifyInfo = nullptr;
	CachedPropNotifyInfo = nullptr;
}

void FRelativeIKCacheNotifyData::UpdateCacheNotifyInfo(URelativeBodyBakeAnimNotify* NotifyInfo)
{
	if (NotifyInfo->OffsetTransformsForBones.IsEmpty())
	{
		return;
	}

	if (!CachedNotifyInfo)
	{
		CachedNotifyInfo = NotifyInfo;
	}
	else
	{
		return;
	}
	
	MeshSampleRate = 30.0f;
	if (CachedNotifyInfo->BodyPairsSampleTime.Num() >= 2)
	{
		const float DeltaT = CachedNotifyInfo->BodyPairsSampleTime[1] - CachedNotifyInfo->BodyPairsSampleTime[0];
		MeshSampleRate = FMath::RoundToFloat(1.0f / DeltaT);
	}
}

void FRelativeIKCacheNotifyData::UpdateCachePropNotifyInfo(URelativePropsBakeAnimNotify* NotifyInfo)
{
	if (NotifyInfo->bPropsPairsIsParentDominates.IsEmpty())
	{
		return;
	}
	
	if (!CachedPropNotifyInfo)
	{
		CachedPropNotifyInfo = NotifyInfo;
	}
	else
	{
		return;
	}

	PropSampleRate = 30.0f;
	if (CachedPropNotifyInfo->PropsPairsSampleTime.Num() >= 2)
	{
		const float DeltaT = CachedPropNotifyInfo->PropsPairsSampleTime[1] - CachedPropNotifyInfo->PropsPairsSampleTime[0];
		PropSampleRate = FMath::RoundToFloat(1.0f / DeltaT);
	}
}

void FRelativeIKCacheNotifyData::SampleCompSpacePose(TArray<FTransform>& OutPose, const FBoneContainer& BoneContainer, const FReferenceSkeleton& RefSkel, double Time)
{
	FCompactPose CompactPose;
	FBlendedCurve Curves;
	UE::Anim::FStackAttributeContainer Attributes;
	FAnimationPoseData PoseData(CompactPose, Curves, Attributes);
	CompactPose.SetBoneContainer(&BoneContainer);
	Curves.InitFrom(BoneContainer);

	CacheSourceAnimSequence->GetAnimationPose(PoseData, FAnimExtractContext(Time, false));
	PoseData.GetPose().CopyBonesTo(OutPose);

	// Local → component space, parents guaranteed before children
	for (int32 BoneIdx = 0; BoneIdx < OutPose.Num(); ++BoneIdx)
	{
		const int32 ParentIdx = RefSkel.GetParentIndex(BoneIdx);
		if (ParentIdx != INDEX_NONE)
		{
			OutPose[BoneIdx] = OutPose[BoneIdx] * OutPose[ParentIdx];
		}
	}
}

void FRelativeIKCacheNotifyData::ComputePairBoneSpeeds(TArray<double>& OutFrameSpeeds, float Time, float SampleRate, int32 NumSamples, const TArray<FName>& PairBones)
{
	int32 NumBodyPairs = PairBones.Num();
	OutFrameSpeeds.SetNumZeroed(NumBodyPairs);

	if (!CacheSourceAnimSequence || PairBones.IsEmpty() || NumSamples <= 0)
	{
		return;
	}

	const USkeleton* Skel = CacheSourceAnimSequence->GetSkeleton();
	if (!Skel)
	{
		return;
	}

	const FReferenceSkeleton& RefSkel = Skel->GetReferenceSkeleton();
	const int32 NumBones = RefSkel.GetNum();
	const float SeqLength = CacheSourceAnimSequence->GetPlayLength();
	
	const float dt = 1.0f / SampleRate;
	const float TimeA = FMath::Clamp(Time - dt, 0.f, SeqLength);
	const float TimeB = FMath::Clamp(Time + dt, 0.f, SeqLength);
	const float ActualDt = FMath::Max(TimeB - TimeA, UE_SMALL_NUMBER);

	// Same BoneContainer setup as PreviewPropOp
	TArray<FBoneIndexType> BoneIndices;
	BoneIndices.Reserve(NumBones);
	for (FBoneIndexType BoneIdx = 0; BoneIdx < NumBones; ++BoneIdx)
	{
		BoneIndices.Add(BoneIdx);
	}

	FBoneContainer BoneContainer;
	BoneContainer.InitializeTo(BoneIndices, UE::Anim::FCurveFilterSettings(UE::Anim::ECurveFilterMode::DisallowAll), *Skel);
	BoneContainer.SetUseRAWData(false);

	TArray<FTransform> PoseA;
	TArray<FTransform> PoseB;
	SampleCompSpacePose(PoseA, BoneContainer, RefSkel, TimeA);
	SampleCompSpacePose(PoseB, BoneContainer, RefSkel, TimeB);

	// Central-difference speed per node-edge
	for (int32 Idx = 0; Idx < PairBones.Num(); ++Idx)
	{
		const int32 BoneIdx = RefSkel.FindBoneIndex(PairBones[Idx]);
		if (!PoseA.IsValidIndex(BoneIdx))
		{
			continue;
		}
		
		const FVector PosA = PoseA[BoneIdx].GetLocation();
		const FVector PosB = PoseB[BoneIdx].GetLocation();
		
		OutFrameSpeeds[Idx] = (PosB - PosA).Length() / ActualDt;
	}
}

TConstArrayView<FVector3f> FRelativeIKCacheNotifyData::ApplyTemporalSmoothing(float Time, float SampleRate, int32 SmoothRadius, int32 NumSamples, int32 NumBodies, const TArray<FVector3f>& PairLocalVerts, const TArray<double>& PairBoneSpeeds)
{
	if (NumSamples <= 0)
	{
		return {};
	}
	
	int32 SampleIdx = FMath::Clamp(static_cast<int32>(Time * SampleRate), 0, NumSamples-1);
	
	// Adaptive smoothing is enabled
	if (!PairBoneSpeeds.IsEmpty())
	{
		// TODO: Pretty dumb first-pass for adaptive smoothing (tune params, or improve in general)
		// Should at least have pretty wide smoothing kernel on low-end
		SmoothedPoints.SetNumUninitialized(NumBodies);
		for (int BodyIdx = 0; BodyIdx < NumBodies; ++BodyIdx)
		{
			const int32 RadMax = 40;
			const double VScale = 4.0;
			double VRat = PairBoneSpeeds[BodyIdx] / VScale; 
			
			int32 Rad = static_cast<int32>(RadMax / (1.0 + VRat) + 0.5);
			Rad = FMath::Clamp(Rad, 1, RadMax);
			const int32 MinSmoothIdx = FMath::Max(SampleIdx - Rad, 0);
			const int32 MaxSmoothIdx = FMath::Min(SampleIdx + Rad,NumSamples-1) ;
			
			SmoothedPoints[BodyIdx] = FVector3f::Zero();
			float SumWeight = 0.0f;
			for (int32 FrameIdx = MinSmoothIdx; FrameIdx <= MaxSmoothIdx; ++FrameIdx)
			{
				// Finite support Gaussian smoothing (could approximate w/ triangle or bake out smoothed data)
				const float Sigma = 0.25f * static_cast<float>(Rad);
				const float SmoothDist = static_cast<float>(FrameIdx) - Time * SampleRate;
				const float SmoothWeight = FMath::Exp(-0.5f*(SmoothDist*SmoothDist) / (Sigma*Sigma));
				SmoothedPoints[BodyIdx] += SmoothWeight * PairLocalVerts[NumBodies * FrameIdx + BodyIdx];
				SumWeight += SmoothWeight;
			}
			SmoothedPoints[BodyIdx] /= SumWeight;
		}
		return SmoothedPoints;
	}

	// Testing temporal smoothing of local points
	const int32 MinSmoothIdx = FMath::Max(SampleIdx - SmoothRadius, 0);
	const int32 MaxSmoothIdx = FMath::Min(SampleIdx + SmoothRadius,NumSamples-1) ;
	
	if (SmoothRadius <= 0)
	{
		int32 SampleIdx2 = FMath::Clamp(SampleIdx+1, 0, NumSamples-1);
		if (SampleIdx == SampleIdx2)
		{
			return {PairLocalVerts.GetData() + NumBodies * SampleIdx, NumBodies};
		}
		
		float lambda = static_cast<float>(SampleIdx2) - Time * SampleRate;
		SmoothedPoints.SetNumUninitialized(NumBodies);
		for (int BodyIdx = 0; BodyIdx < NumBodies; ++BodyIdx)
		{
			SmoothedPoints[BodyIdx] = lambda * PairLocalVerts[NumBodies * SampleIdx + BodyIdx] + (1.f-lambda) * PairLocalVerts[NumBodies * SampleIdx2 + BodyIdx];
		}
		return SmoothedPoints;
	}
	
	SmoothedPoints.SetNumUninitialized(NumBodies);
	for (int BodyIdx = 0; BodyIdx < NumBodies; ++BodyIdx)
	{
		SmoothedPoints[BodyIdx] = FVector3f::Zero();
		float SumWeight = 0.0f;
		for (int32 FrameIdx = MinSmoothIdx; FrameIdx <= MaxSmoothIdx; ++FrameIdx)
		{
			// Finite support Gaussian smoothing (could approximate w/ triangle or bake out smoothed data)
			const float Sigma = 0.25f * static_cast<float>(SmoothRadius);
			const float SmoothDist = static_cast<float>(FrameIdx) - Time * SampleRate;
			const float SmoothWeight = FMath::Exp(-0.5f*(SmoothDist*SmoothDist) / (Sigma*Sigma));
			SmoothedPoints[BodyIdx] += SmoothWeight * PairLocalVerts[NumBodies * FrameIdx + BodyIdx];
			SumWeight += SmoothWeight;
		}
		SmoothedPoints[BodyIdx] /= SumWeight;
	}
	return SmoothedPoints;
}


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
	ResetCacheNotifyData();
	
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
	LoadAttribsFromNotifyData();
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
	
	// TODO: Remove from processing functions
	FDebugRelativeIKDrawInfo LocalDebugInfo;
	
#if WITH_EDITOR
	LocalDebugInfo.SourcePairVerts.Reserve(AttributeGraphData.Edges.Num());
	LocalDebugInfo.TargetPairVerts.Reserve(AttributeGraphData.Edges.Num());
	LocalDebugInfo.TargetGoals.Reserve(NodeTargetContainer.NumTargets());
	LocalDebugInfo.PairRetargetInfo.SetNumZeroed(AttributeGraphData.EdgeNodes.Num());
#endif //WITH_EDITOR
	
	FIKRigGoalContainer& GoalContainer = InProcessor.GetIKRigGoalContainer();
	TArray<FIKRigGoal>& IKGoals = GoalContainer.GetGoalArray();

	// Setup pinned prop bones in target using pin bone settings
	PreupdateTargetPins(InProcessor, InSourceGlobalPose, TargetPoseOverlay);
	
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
		// TODO: Simplify this conversion (maybe just use uint8 for internal type?)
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
	
	// Update pose overlay from (solved) deltas
	ApplyDeltas(TargetPoseOverlay, SolveDeltas, IKGoals);
	
	if (Settings.bEnableIntersectPushOut)
	{
		// Apply pushout (stores in pose overlay)
		IntersectPushOut(TargetPoseOverlay, InProcessor, LocalDebugInfo);
	}
	
	// Update ik goals from pose overlay data (pure copy)
	if (!Settings.bDryRun || !Settings.bDebugDraw)
	{
		// Set IK Goals from pose overlay
		UpdateIKGoalTargets(IKGoals, TargetPoseOverlay);
		
		// Update delta accumulators for next frame
		UpdateNodeDeltaData(InSourceGlobalPose, SolveDeltas);
		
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
	
	for (const FRelativeIKPinBoneData& PinData : PinBoneData)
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
		
		FRelativeIKPinBoneData PinData;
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
	const FIKRetargetProcessor& Processor,
	const TArray<FTransform>& InSourceGlobalPose,
	FPoseOverlay& OutPoseOverlay)
{
	for (FRelativeIKPinBoneData& PinData : PinBoneData)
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
		FTransform PinTransform = ComputePinBoneTransform(PinData, Processor, InSourceGlobalPose, OutPoseOverlay.GetBasePose());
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

FTransform FIKRetargetRelativeIKOp::ComputePinBoneTransform(
		const FRelativeIKPinBoneData& PinData,
		const FIKRetargetProcessor& Processor,
		const TArray<FTransform>& InSourceGlobalPose,
		const TArray<FTransform>& OutTargetGlobalPose)
{
	int32 SourceBoneIdx = PinData.SourceBoneIndex;
	int32 TargetBoneIdx = PinData.TargetBoneIndex;
	
	const FRetargetSkeleton& SourceSkeleton = Processor.GetSkeleton(ERetargetSourceOrTarget::Source);
	const FRetargetSkeleton& TargetSkeleton = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	const FTransform& SourceTransform = InSourceGlobalPose[SourceBoneIdx]; 
	FTransform TargetTransform = SourceTransform;
	
	// get the current translational offset of BoneToCopyFrom relative to it's parent
	auto GetSourceLocalBoneVector = [SourceSkeleton, SourceBoneIdx, InSourceGlobalPose]()
	{
		const FTransform& SourceTransform = InSourceGlobalPose[SourceBoneIdx];
		const FTransform& ParentTransform = GetParentTransform(SourceSkeleton, SourceBoneIdx, InSourceGlobalPose);
		return SourceTransform.GetTranslation() - ParentTransform.GetTranslation();
	};
	
	// generate translational offset
	switch (PinData.TranslationMode)
	{
	case EPinBoneTranslationMode::CopyGlobalPosition:
		{
			TargetTransform.SetTranslation(SourceTransform.GetTranslation());
			break;
		}
		
	case EPinBoneTranslationMode::CopyGlobalPositionAndMaintainOffset:
		{
			TargetTransform.SetTranslation((PinData.SourceTargetOffsetTfm * SourceTransform).GetTranslation());
			break;
		}
		
	case EPinBoneTranslationMode::CopyLocalPosition:
		{
			const FVector SourceLocalVector = GetSourceLocalBoneVector();
			const FTransform& TargetParentTfm = GetParentTransform(TargetSkeleton, TargetBoneIdx, OutTargetGlobalPose);
			TargetTransform.SetTranslation(TargetParentTfm.GetTranslation() + SourceLocalVector);
			break;
		}
		
	case EPinBoneTranslationMode::CopyLocalPositionRelativeOffset:
		{
			const FVector SourceLocalVector = GetSourceLocalBoneVector();
			double SourceBoneLength;
			FVector SourceTranslationDir;
			SourceLocalVector.ToDirectionAndLength(SourceTranslationDir, SourceBoneLength);
			
			const double RestPoseLengthDifference = PinData.TargetLocalRefTfm.GetTranslation().Size() - PinData.SourceLocalRefTfm.GetTranslation().Size();
			const FVector SourceRelativeOffset = SourceTranslationDir * (SourceBoneLength + RestPoseLengthDifference);
		
			const FTransform& ParentOfBoneToCopyToCurrent = GetParentTransform(TargetSkeleton, TargetBoneIdx, OutTargetGlobalPose);
			TargetTransform.SetTranslation(ParentOfBoneToCopyToCurrent.GetTranslation() + SourceRelativeOffset);
			break;
		}
		
	case EPinBoneTranslationMode::CopyLocalPositionRelativeScaled:
		{
			const FVector SourceLocalVector = GetSourceLocalBoneVector();
			double SourceBoneLength;
			FVector SourceTranslationDir;
			SourceLocalVector.ToDirectionAndLength(SourceTranslationDir, SourceBoneLength);
			
			const double SourceRefBoneLength = PinData.SourceLocalRefTfm.GetTranslation().Size();
			const double TargetRefBoneLength = PinData.TargetLocalRefTfm.GetTranslation().Size();
			const double BoneLengthScaleFactor = (!FMath::IsNearlyZero(SourceRefBoneLength)) ? TargetRefBoneLength / SourceRefBoneLength : 0.0;
			
			const FVector BoneToCopyFromRelativeOffset = SourceTranslationDir * (SourceBoneLength * BoneLengthScaleFactor);
		
			const FTransform& ParentOfBoneToCopyToCurrent = GetParentTransform(TargetSkeleton, TargetBoneIdx, OutTargetGlobalPose);
			TargetTransform.SetTranslation(ParentOfBoneToCopyToCurrent.GetTranslation() + BoneToCopyFromRelativeOffset);
			break;
		}
		
	default:
		ensureAlwaysMsgf(false, TEXT("Missing translation offset mode."));
		break;
	}

	// generate rotational offset
	switch (PinData.RotationMode)
	{
	case EPinBoneRotationMode::CopyGlobalRotation:
		{
			TargetTransform.SetRotation(SourceTransform.GetRotation());
			break;
		}
	case EPinBoneRotationMode::MaintainOffsetFromBoneToCopyFrom:
		{
			// apply "copy from" rotation plus delta
			TargetTransform.SetRotation(PinData.RefRotDelta * SourceTransform.GetRotation());
			break;
		}
		
	default:
		ensureAlwaysMsgf(false, TEXT("Missing rotation offset mode."));
		break;
	}
	
	// scale offset (non-dynamic)
	switch (PinData.ScaleMode)
	{
	case EPinBoneScaleMode::CopySourceScale:
		{
			TargetTransform.SetScale3D(SourceTransform.GetScale3D());
			break;
		}
	case EPinBoneScaleMode::ApplyFixedScale:
		{
			TargetTransform.SetScale3D(FVector(PinData.AttachScale));
			break;
		}
	default:
		ensureAlwaysMsgf(false, TEXT("Missing scale mode."));
		break;
	}
	
	return TargetTransform;
}

const FTransform& FIKRetargetRelativeIKOp::GetParentTransform(const FRetargetSkeleton& Skeleton, const int32 BoneIndex, const TArray<FTransform>& InPose)
{
	int32 ParentIdx = Skeleton.GetParentIndex(BoneIndex);
	if (ParentIdx == INDEX_NONE)
	{
		return FTransform::Identity;
	}
	
	return InPose[ParentIdx];
}

void FIKRetargetRelativeIKOp::SetupNodeFrameData(FIKRetargetProcessor& Processor, const TArray<FTransform>& SourcePose, const FPoseOverlay& PoseOverlay)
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
		if (AttributeGraphData.Nodes[NodeIdx].bAttachBone)
		{
			NodeFrameData[NodeIdx].TargetOffsetTfm = AttributeGraphData.Nodes[NodeIdx].LocalOffsetTfm;
		}
		
		// Set up resolved bone chain info for bone if it exists
		// TODO: Potentially only set this up for actual IKGoal targets
		UpdateNodeChainInfo(PoseOverlay, NodeIdx, TargetBoneName);
	}
}

void FIKRetargetRelativeIKOp::SetupRelativeIKTargets(FIKRetargetProcessor& Processor)
{
	FIKRigGoalContainer& GoalContainer = Processor.GetIKRigGoalContainer();
	TArray<FIKRigGoal>& IKGoals = GoalContainer.GetGoalArray();
	
	const FRetargetSkeleton& TargetSkel = Processor.GetSkeleton(ERetargetSourceOrTarget::Target);
	
	// TODO: Generalize this as base-setup or specialization for relative ops (pelvis as well)
	// Setup node targets (Either an IK goal or a pin bone)
	// TODO: This specifically adds targets sorted by node idx which makes it (theoretically) possible to binsearch targets on node idx (profile)
	for (int32 NodeIdx=0; NodeIdx < AttributeGraphData.Nodes.Num(); ++NodeIdx)
	{
		int32 TargetBoneIdx = NodeFrameData[NodeIdx].TargetSkelIndex;
		FName TargetBoneName = (TargetSkel.BoneNames.IsValidIndex(TargetBoneIdx)) ? TargetSkel.BoneNames[TargetBoneIdx] : NAME_None;
		if (TargetBoneName == NAME_None || AttributeGraphData.Nodes[NodeIdx].bIsFixed)
		{
			continue;
		}
		
		// Check if we should make this an ik goal target
		int32 IKGoalIdx = IKGoals.IndexOfByPredicate([TargetBoneName](const FIKRigGoal& Other){return Other.BoneName == TargetBoneName;});
		if (IKGoalIdx != INDEX_NONE)
		{
			NodeTargetContainer.AddTarget(NodeIdx, TargetBoneName, IKGoalIdx);
			continue;
		}
		
		FRelativeIKPinBoneData* PinBone = PinBoneData.FindByPredicate([TargetBoneName](const FRelativeIKPinBoneData& Other){return Other.TargetBone == TargetBoneName;});
		if (PinBone)
		{
			NodeTargetContainer.AddTarget(NodeIdx, TargetBoneName, INDEX_NONE);
			// Pin bone settings may have non-unit scale factor
			NodeFrameData[NodeIdx].BaseAttachScale = PinBone->AttachScale;
		}
	}
	
	// Link targets to actual edges
	for (int32 EdgeNodeIdx=0; EdgeNodeIdx < AttributeGraphData.EdgeNodes.Num(); ++EdgeNodeIdx)
	{
		int32 NodeIdx = AttributeGraphData.EdgeNodes[EdgeNodeIdx].NodeIndex;
		int32 TargetIdx = NodeTargetContainer.FindTargetIndex(NodeIdx);
		if (TargetIdx == INDEX_NONE)
		{
			continue;
		}
		
		// Effect node for target is it's OWN index (not other index in pair)
		NodeTargetContainer.AddTargetEffectEdgeNode(TargetIdx, EdgeNodeIdx);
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

void FIKRetargetRelativeIKOp::ApplyDeltas(FPoseOverlay& OutPoseOverlay, const TArray<FRelativeConstraintSolveResult>& SolveDeltas, const TArray<FIKRigGoal>& IKGoals)
{
	int32 NumTargets = NodeTargetContainer.NumTargets();
	
	// Setup size of SolveDeltas
	for (int32 TargetIdx = 0; TargetIdx < NumTargets; ++TargetIdx)
	{
		const FVector& BlendWeight = SolveDeltas[TargetIdx].BlendWeight;
		const FVector& PosDelta = SolveDeltas[TargetIdx].PositionDelta;
		const double ScaleDelta = SolveDeltas[TargetIdx].ScaleDelta;
		int32 TargetNodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
		ensure(TargetNodeIdx != INDEX_NONE);

		if (FMath::IsNearlyZero(BlendWeight.GetMax()))
		{
			continue;
		}
		
		int32 TargetSkelIdx = NodeFrameData[TargetNodeIdx].TargetSkelIndex;
		ensure(TargetSkelIdx != INDEX_NONE);
		
		int32 GoalIdx = NodeTargetContainer.GetGoalIndex(TargetIdx);
		
		// TODO: If we enable target poseoverlay update before constraint comp can directly update w/ delta blend
		// For now:
		// We specifically DON'T update IK goals overlay earlier so we can read same base as from pair constraint setup (that's where deltas are from)
		// For Props, delta will be PrevPropDeltaPos + PosDelta. But since OutPoseOverlay is already overwritten with this PrevPropDeltaPos, still correct here
		const FTransform& BoneTfm = OutPoseOverlay[TargetSkelIdx];
		FVector BoneLoc = BoneTfm.GetLocation();
		FVector UpdateLoc = BoneLoc + PosDelta;
		
		FVector StartLoc = BoneLoc;
		if (GoalIdx != INDEX_NONE)
		{
			const FIKRigGoal& IKGoal = IKGoals[GoalIdx];
			// Goals should always be in comp-space now, see: 
			StartLoc = FMath::Lerp(BoneTfm.GetLocation(), IKGoal.Position, IKGoal.PositionAlpha);
		}
		
		FVector GoalLoc = FMath::Lerp(StartLoc, UpdateLoc, BlendWeight);
		
		FTransform& UpdateTfm = OutPoseOverlay.OverlayTransform(TargetSkelIdx);
		UpdateTfm.SetLocation(GoalLoc);
		
		if (!FMath::IsNearlyZero(ScaleDelta))
		{
			// TODO: Verify this is equivalent to previous
			double AttachScale = BoneTfm.GetScale3D().X;
			double UpdateScale = AttachScale + ScaleDelta;
			UpdateTfm.SetScale3D(FVector(UpdateScale));
		}
	}
}

void FIKRetargetRelativeIKOp::UpdateNodeDeltaData(const TArray<FTransform>& SourcePose, const TArray<FRelativeConstraintSolveResult>& SolveDeltas)
{
	int32 NumTargets = NodeTargetContainer.NumTargets();
	
	// Update source node velocities
	for (int32 NodeIdx=0; NodeIdx<NodeFrameData.Num(); ++NodeIdx)
	{
		int32 SourceBoneIdx = NodeFrameData[NodeIdx].SourceSkelIndex;
		if (!SourcePose.IsValidIndex(SourceBoneIdx))
		{
			continue;
		}
		
		const FVector BoneLoc = SourcePose[SourceBoneIdx].GetLocation();
		// Update pos for next frame here
		NodeDeltaData[NodeIdx].PrevSourceLocation = BoneLoc;
	}
	
	// Update target accumulators
	for (int32 TargetIdx = 0; TargetIdx < NumTargets; ++TargetIdx)
	{
		const FVector& BlendWeight = SolveDeltas[TargetIdx].BlendWeight;
		const FVector& PosDelta = SolveDeltas[TargetIdx].PositionDelta;
		const double ScaleDelta = SolveDeltas[TargetIdx].ScaleDelta;
		int32 TargetNodeIdx = NodeTargetContainer.GetNodeIndex(TargetIdx);
		ensure(TargetNodeIdx != INDEX_NONE);

		if (AttributeGraphData.Nodes[TargetNodeIdx].bAttachBone)
		{
			// Damping needs fast accumulation to handle proportion diffs
			// TODO: Find a generalization/better way to estimate fixed offsets for proportion differences
			const FVector AccumWeight = (Settings.bSolveWithPropDamping) ? FVector::OneVector : BlendWeight;
			NodeDeltaData[TargetNodeIdx].AccumDeltaPos += AccumWeight * PosDelta;
			NodeDeltaData[TargetNodeIdx].AccumDeltaScale += ScaleDelta;
		}
	}
}
	
// Apply single/multibody pushout (pose overlay in/out)
void FIKRetargetRelativeIKOp::IntersectPushOut(FPoseOverlay& OutPoseOverlay, FIKRetargetProcessor& Processor, FDebugRelativeIKDrawInfo& DebugInfo)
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
		int32 PinDataIdx = PinBoneData.IndexOfByPredicate([BoneName](const FRelativeIKPinBoneData& Other){return Other.TargetBone == BoneName;});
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

void FIKRetargetRelativeIKOp::ResetCacheNotifyData()
{
	CacheNotifyData.CachedNotifyInfo = nullptr;
	CacheNotifyData.CachedPropNotifyInfo = nullptr;
	
	CacheNotifyData.MontageInstance = nullptr;
	CacheNotifyData.SegmentStartTime = 0.0f;
	CacheNotifyData.SegmentEndTime = 0.0f;
	CacheNotifyData.AnimSeqPlayHead = 0.0;
	
	CacheNotifyData.MeshSampleRate = 30.0;
	CacheNotifyData.PropSampleRate = 30.0;
	
	CacheNotifyData.SmoothedPoints.Reset();
}

void FIKRetargetRelativeIKOp::LoadAttribsFromNotifyData()
{
	AttributeGraphData.UID = CacheNotifyData.CachedUID;
	AttributeGraphData.Nodes.Reset();
	AttributeGraphData.Edges.Reset();
	AttributeGraphData.EdgeNodes.Reset();
	AttributeFrameData.LocalPairPts.Reset();
	
	TObjectPtr<const URelativeBodyBakeAnimNotify> BodyNotify = CacheNotifyData.CachedNotifyInfo;
	TObjectPtr<const URelativePropsBakeAnimNotify> PropNotify = CacheNotifyData.CachedPropNotifyInfo;
	
	// Keep array of node names across both prop/body setup
	TArray<FName> NodeNames;
	if (BodyNotify != nullptr && BodyNotify->NumSamples > 0)
	{
		int32 NumBones = BodyNotify->OffsetTransformsForBones.Num();
		int32 NumEdges = BodyNotify->bBodyPairsIsParentDominates.Num();
		int32 NumEdgeNodes = BodyNotify->BodyPairs.Num();
		
		TArray<double> PairSpeeds;
		int32 NumBodySamples = BodyNotify->NumSamples;
		if (Settings.AdaptiveTemporalSmoothing)
		{
			CacheNotifyData.ComputePairBoneSpeeds(PairSpeeds,
				CacheNotifyData.AnimSeqPlayHead,
				CacheNotifyData.MeshSampleRate,
				NumBodySamples,
				BodyNotify->BodyPairs);
		}
		
		TConstArrayView<FVector3f> FramePointView = CacheNotifyData.ApplyTemporalSmoothing(
			CacheNotifyData.AnimSeqPlayHead,
			CacheNotifyData.MeshSampleRate,
			Settings.TemporalSmoothingRadius,
			NumBodySamples, NumEdgeNodes,
			BodyNotify->BodyPairsLocalReference,
			PairSpeeds);

		// Setup nodes in pair graph
		NodeNames.Reserve(2*NumBones);
		AttributeGraphData.Nodes.Reserve(NumBones);
		for (const TPair<FName, FTransform>& BodyTfmPair : BodyNotify->OffsetTransformsForBones)
		{
			FName BoneName = BodyTfmPair.Key;
			if (NodeNames.Contains(BoneName))
			{
				continue;
			}
			
			NodeNames.Add(BoneName);
			FRelativeBodyNodeData& NewNode = AttributeGraphData.Nodes.AddDefaulted_GetRef();
			NewNode.BoneName = BoneName;
			NewNode.bAttachBone = false;
			NewNode.bAllowScale = false;
			NewNode.bIsFixed = false;
			NewNode.LocalOffsetTfm = BodyTfmPair.Value;
		}
		
		// Set up edge->node data (mapping)
		AttributeGraphData.EdgeNodes.Reserve(NumEdgeNodes);
		for (int32 EdgeNodeIdx=0; EdgeNodeIdx < NumEdgeNodes; ++EdgeNodeIdx)
		{
			FName BodyPairName = BodyNotify->BodyPairs[EdgeNodeIdx];
			int32 NodeIdx = NodeNames.Find(BodyPairName);
			ensure(NodeIdx != INDEX_NONE && NodeIdx < 128);
			
			FRelativeBodyEdgeNodeData& EdgeNode = AttributeGraphData.EdgeNodes.AddDefaulted_GetRef();
			EdgeNode.NodeIndex = static_cast<int8>(NodeIdx);
		}
		
		// Set up pair (edge) data, and per-frame data (from smoothed sampling)
		AttributeGraphData.Edges.Reserve(NumEdges);
		AttributeFrameData.LocalPairPts.Reserve(2*NumEdges);
		for (int32 BodyPairIdx=0; BodyPairIdx < NumEdges; ++BodyPairIdx)
		{
			int32 PairIdx = BodyPairIdx;
			int32 NodeIdxA = AttributeGraphData.EdgeNodes[2*PairIdx+0].NodeIndex;
			if (BodyNotify->bBodyPairsIsParentDominates[BodyPairIdx])
			{
				AttributeGraphData.Nodes[NodeIdxA].bIsFixed = true;
			}
			
			FRelativeBodyPairData& NewEdge = AttributeGraphData.Edges.AddDefaulted_GetRef();
			NewEdge.ConstraintType = ERelativeBodyNodeConstraintType::Full;
			NewEdge.PlaneNormal = FVector3f::ZeroVector;
			NewEdge.bContributeToPelvisMotion = false;
			
			AttributeFrameData.LocalPairPts.Add(FramePointView[2*BodyPairIdx+0]);
			AttributeFrameData.LocalPairPts.Add(FramePointView[2*BodyPairIdx+1]);
		}
	}
	
	if (PropNotify != nullptr && PropNotify->NumSamples > 0)
	{
		int32 NumPropBones = PropNotify->OffsetTransformsForBones.Num();
		int32 NumEdges = PropNotify->bPropsPairsIsParentDominates.Num();
		int32 NumEdgeNodes = PropNotify->PropsPairs.Num();
		
		TArray<double> PairSpeeds;
		int32 NumPropSamples = PropNotify->NumSamples;
		if (Settings.AdaptiveTemporalSmoothing)
		{
			CacheNotifyData.ComputePairBoneSpeeds(PairSpeeds,
				CacheNotifyData.AnimSeqPlayHead,
				CacheNotifyData.PropSampleRate,
				NumPropSamples,
				PropNotify->PropsPairs); 
		}
		
		TConstArrayView<FVector3f> FramePointView = CacheNotifyData.ApplyTemporalSmoothing(
			CacheNotifyData.AnimSeqPlayHead, 
			CacheNotifyData.PropSampleRate,
			Settings.TemporalSmoothingRadius,
			NumPropSamples, NumEdgeNodes,
			PropNotify->PropsPairsLocalReference,
			PairSpeeds);
		
		// Setup nodes in pair graph
		AttributeGraphData.Nodes.Reserve(AttributeGraphData.Nodes.Num()+NumPropBones);
		for (const TPair<FName, FTransform>& BodyTfmPair : PropNotify->OffsetTransformsForBones)
		{
			FName BoneName = BodyTfmPair.Key;
			if (NodeNames.Contains(BoneName))
			{
				continue;
			}
			
			NodeNames.Add(BoneName);
			FRelativeBodyNodeData& NewNode = AttributeGraphData.Nodes.AddDefaulted_GetRef();
			NewNode.BoneName = BoneName;
			NewNode.bAttachBone = false;
			NewNode.bAllowScale = false;
			NewNode.bIsFixed = false;
			NewNode.LocalOffsetTfm = BodyTfmPair.Value;
		}

		// Add node for floor constraint if it doesn't exist (update it otherwise)
		for (int32 EdgeNodeIdx = 0; EdgeNodeIdx < NumEdgeNodes; ++EdgeNodeIdx)
		{
			FName PropPairName = PropNotify->PropsPairs[EdgeNodeIdx];
			if (PropPairName != FName("Floor"))
			{
				continue;
			}

			int32 NodeIdx = NodeNames.Find(PropPairName);
			FRelativeBodyNodeData* FloorNode = nullptr;
			if (NodeIdx != INDEX_NONE)
			{
				FloorNode = &AttributeGraphData.Nodes[NodeIdx];
			}
			else
			{
				NodeNames.Add(PropPairName);
				FloorNode = &AttributeGraphData.Nodes.AddDefaulted_GetRef();
			}

			FloorNode->BoneName = PropPairName;
			FloorNode->bAttachBone = false;
			FloorNode->bAllowScale = false;
			FloorNode->bIsFixed = true;
			FloorNode->LocalOffsetTfm = FTransform::Identity;
		}
		
		// Set up edge->node data (mapping)
		int32 PairOffset = AttributeGraphData.EdgeNodes.Num() / 2;
		AttributeGraphData.EdgeNodes.Reserve(AttributeGraphData.EdgeNodes.Num() + NumEdgeNodes);
		for (int32 EdgeNodeIdx=0; EdgeNodeIdx < NumEdgeNodes; ++EdgeNodeIdx)
		{
			FName PropPairName = PropNotify->PropsPairs[EdgeNodeIdx];
			int32 NodeIdx = NodeNames.Find(PropPairName);
			ensure(NodeIdx != INDEX_NONE && NodeIdx < 128);
			
			FRelativeBodyEdgeNodeData& EdgeNode = AttributeGraphData.EdgeNodes.AddDefaulted_GetRef();
			EdgeNode.NodeIndex = static_cast<int8>(NodeIdx);
		}
		
		// Set up pair (edge) data, and per-frame data (from smoothed sampling)
		AttributeGraphData.Edges.Reserve(AttributeGraphData.Edges.Num() + NumEdges);
		AttributeFrameData.LocalPairPts.Reserve(AttributeFrameData.LocalPairPts.Num() + 2*NumEdges);
		for (int32 PropPairIdx=0; PropPairIdx < NumEdges; ++PropPairIdx)
		{
			int32 PairIdx = PropPairIdx + PairOffset;
			int32 NodeIdxA = AttributeGraphData.EdgeNodes[2*PairIdx+0].NodeIndex;
			int32 NodeIdxB = AttributeGraphData.EdgeNodes[2*PairIdx+1].NodeIndex;
			
			bool bFloorConstraint = (AttributeGraphData.Nodes[NodeIdxB].BoneName == FName("Floor"));
			
			// Set up the prop flags
			AttributeGraphData.Nodes[NodeIdxA].bAttachBone = true;
			AttributeGraphData.Nodes[NodeIdxA].bAllowScale = true;
			// AttributeGraphData.Nodes[NodeIdxA].bIsFixed = false;
			
			if (PropNotify->bPropsPairsIsParentDominates[PropPairIdx])
			{
				AttributeGraphData.Nodes[NodeIdxB].bIsFixed = true;
			}
			
			FRelativeBodyPairData& NewEdge = AttributeGraphData.Edges.AddDefaulted_GetRef();
			NewEdge.ConstraintType = (bFloorConstraint) ? ERelativeBodyNodeConstraintType::Normal : ERelativeBodyNodeConstraintType::Full;
			NewEdge.PlaneNormal = (bFloorConstraint) ? FVector3f::UpVector : FVector3f::ZeroVector;
			NewEdge.bContributeToPelvisMotion = false;
			
			AttributeFrameData.LocalPairPts.Add(FramePointView[2*PropPairIdx+0]);
			AttributeFrameData.LocalPairPts.Add(FramePointView[2*PropPairIdx+1]);
		}
	}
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
		if(AttributeGraphData.Nodes[NodeIdx].bIsFixed && !AttributeGraphData.Nodes[NodeIdx].bAttachBone)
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
