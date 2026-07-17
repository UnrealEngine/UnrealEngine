// Copyright Epic Games, Inc. All Rights Reserved.
// TODO: Delete when notify-based data loading is replaced by direct anim attribute loading.

#include "RelativeBodyNotifyDataHelper.h"

#include "BonePose.h"
#include "RelativeBodyAnimNotifies.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "UObject/Package.h"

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
	TMap<FName, FAnimGroupInstance> SyncGroupTickRecords = SourceAnimInstance->GetSyncGroupMapRead();
	TArray<FAnimTickRecord> UngroupedTickRecords = SourceAnimInstance->GetUngroupedActivePlayersRead();

	float MaxBlend = -1.0f;
	const FAnimTickRecord* MaxNotifyRecord = nullptr;
	auto ProcessTickRecords = [&MaxBlend, &MaxNotifyRecord](const TArray<FAnimTickRecord>& ActivePlayers)
		{
			for (const FAnimTickRecord& ActivePlayer : ActivePlayers)
			{
				if (ActivePlayer.EffectiveBlendWeight <= MaxBlend)
				{
					continue;
				}
				if (UAnimSequence* Sequence = Cast<UAnimSequence>(ActivePlayer.SourceAsset))
				{
					// TODO: This loop only really works w/ at most one of each notify
					for (const FAnimNotifyEvent& NotifyEvent : Sequence->Notifies)
					{
						if (Cast<URelativeBodyBakeAnimNotify>(NotifyEvent.Notify)
							|| Cast<URelativePropsBakeAnimNotify>(NotifyEvent.Notify))
						{
							MaxBlend = ActivePlayer.EffectiveBlendWeight;
							MaxNotifyRecord = &ActivePlayer;
						}
					}
				}
			}
		};

	for (const TTuple<FName, FAnimGroupInstance>& SyncGroupPair : SyncGroupTickRecords)
	{
		ProcessTickRecords(SyncGroupPair.Value.ActivePlayers);
	}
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
	if (NotifyInfo->OffsetTransformsForBones.IsEmpty() || CachedNotifyInfo)
	{
		return;
	}

	CachedNotifyInfo = NotifyInfo;
	MeshSampleRate = 30.0f;
	if (CachedNotifyInfo->BodyPairsSampleTime.Num() >= 2)
	{
		const float DeltaT = CachedNotifyInfo->BodyPairsSampleTime[1] - CachedNotifyInfo->BodyPairsSampleTime[0];
		MeshSampleRate = FMath::RoundToFloat(1.0f / DeltaT);
	}
}

void FRelativeIKCacheNotifyData::UpdateCachePropNotifyInfo(URelativePropsBakeAnimNotify* NotifyInfo)
{
	if (NotifyInfo->bPropsPairsIsParentDominates.IsEmpty() || CachedPropNotifyInfo)
	{
		return;
	}

	CachedPropNotifyInfo = NotifyInfo;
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

	int32 SampleIdx = FMath::Clamp(static_cast<int32>(Time * SampleRate), 0, NumSamples - 1);

	if (!PairBoneSpeeds.IsEmpty())
	{
		SmoothedPoints.SetNumUninitialized(NumBodies);
		for (int BodyIdx = 0; BodyIdx < NumBodies; ++BodyIdx)
		{
			const int32 RadMax = 40;
			const double VScale = 4.0;
			double VRat = PairBoneSpeeds[BodyIdx] / VScale;

			int32 Rad = static_cast<int32>(RadMax / (1.0 + VRat) + 0.5);
			Rad = FMath::Clamp(Rad, 1, RadMax);
			const int32 MinSmoothIdx = FMath::Max(SampleIdx - Rad, 0);
			const int32 MaxSmoothIdx = FMath::Min(SampleIdx + Rad, NumSamples - 1);

			SmoothedPoints[BodyIdx] = FVector3f::Zero();
			float SumWeight = 0.0f;
			for (int32 FrameIdx = MinSmoothIdx; FrameIdx <= MaxSmoothIdx; ++FrameIdx)
			{
				const float Sigma = 0.25f * static_cast<float>(Rad);
				const float SmoothDist = static_cast<float>(FrameIdx) - Time * SampleRate;
				const float SmoothWeight = FMath::Exp(-0.5f * (SmoothDist * SmoothDist) / (Sigma * Sigma));
				SmoothedPoints[BodyIdx] += SmoothWeight * PairLocalVerts[NumBodies * FrameIdx + BodyIdx];
				SumWeight += SmoothWeight;
			}
			SmoothedPoints[BodyIdx] /= SumWeight;
		}
		return SmoothedPoints;
	}

	const int32 MinSmoothIdx = FMath::Max(SampleIdx - SmoothRadius, 0);
	const int32 MaxSmoothIdx = FMath::Min(SampleIdx + SmoothRadius, NumSamples - 1);

	if (SmoothRadius <= 0)
	{
		int32 SampleIdx2 = FMath::Clamp(SampleIdx + 1, 0, NumSamples - 1);
		if (SampleIdx == SampleIdx2)
		{
			return {PairLocalVerts.GetData() + NumBodies * SampleIdx, NumBodies};
		}

		float Lambda = static_cast<float>(SampleIdx2) - Time * SampleRate;
		SmoothedPoints.SetNumUninitialized(NumBodies);
		for (int BodyIdx = 0; BodyIdx < NumBodies; ++BodyIdx)
		{
			SmoothedPoints[BodyIdx] = Lambda * PairLocalVerts[NumBodies * SampleIdx + BodyIdx]
				+ (1.f - Lambda) * PairLocalVerts[NumBodies * SampleIdx2 + BodyIdx];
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
			const float Sigma = 0.25f * static_cast<float>(SmoothRadius);
			const float SmoothDist = static_cast<float>(FrameIdx) - Time * SampleRate;
			const float SmoothWeight = FMath::Exp(-0.5f * (SmoothDist * SmoothDist) / (Sigma * Sigma));
			SmoothedPoints[BodyIdx] += SmoothWeight * PairLocalVerts[NumBodies * FrameIdx + BodyIdx];
			SumWeight += SmoothWeight;
		}
		SmoothedPoints[BodyIdx] /= SumWeight;
	}
	return SmoothedPoints;
}



void LoadAttribsFromNotifyData(
	FRelativeBodyGraphData& OutGraphData,
	FRelativeBodyFrameData& OutFrameData,
	FRelativeIKCacheNotifyData& CacheData,
	bool bAdaptiveTemporalSmoothing,
	int32 TemporalSmoothingRadius)
{
	OutGraphData.UID = CacheData.CachedUID;
	OutGraphData.Nodes.Reset();
	OutGraphData.Edges.Reset();
	OutGraphData.EdgeNodes.Reset();
	OutFrameData.LocalPairPts.Reset();

	TObjectPtr<const URelativeBodyBakeAnimNotify> BodyNotify = CacheData.CachedNotifyInfo;
	TObjectPtr<const URelativePropsBakeAnimNotify> PropNotify = CacheData.CachedPropNotifyInfo;

	TArray<FName> NodeNames;
	if (BodyNotify != nullptr && BodyNotify->NumSamples > 0)
	{
		int32 NumBones = BodyNotify->OffsetTransformsForBones.Num();
		int32 NumEdges = BodyNotify->bBodyPairsIsParentDominates.Num();
		int32 NumEdgeNodes = BodyNotify->BodyPairs.Num();

		TArray<double> PairSpeeds;
		int32 NumBodySamples = BodyNotify->NumSamples;
		if (bAdaptiveTemporalSmoothing)
		{
			CacheData.ComputePairBoneSpeeds(PairSpeeds,
				CacheData.AnimSeqPlayHead,
				CacheData.MeshSampleRate,
				NumBodySamples,
				BodyNotify->BodyPairs);
		}

		TConstArrayView<FVector3f> FramePointView = CacheData.ApplyTemporalSmoothing(
			CacheData.AnimSeqPlayHead,
			CacheData.MeshSampleRate,
			TemporalSmoothingRadius,
			NumBodySamples, NumEdgeNodes,
			BodyNotify->BodyPairsLocalReference,
			PairSpeeds);

		NodeNames.Reserve(2 * NumBones);
		OutGraphData.Nodes.Reserve(NumBones);
		for (const TPair<FName, FTransform>& BodyTfmPair : BodyNotify->OffsetTransformsForBones)
		{
			FName BoneName = BodyTfmPair.Key;
			if (NodeNames.Contains(BoneName))
			{
				continue;
			}

			NodeNames.Add(BoneName);
			FRelativeBodyNodeData& NewNode = OutGraphData.Nodes.AddDefaulted_GetRef();
			NewNode.BoneName = BoneName;
			NewNode.bAttachBone = false;
			NewNode.bAllowScale = false;
			NewNode.bForceFixed = false;
			NewNode.LocalOffsetTfm = BodyTfmPair.Value;
		}

		OutGraphData.EdgeNodes.Reserve(NumEdgeNodes);
		for (int32 EdgeNodeIdx = 0; EdgeNodeIdx < NumEdgeNodes; ++EdgeNodeIdx)
		{
			FName BodyPairName = BodyNotify->BodyPairs[EdgeNodeIdx];
			int32 NodeIdx = NodeNames.Find(BodyPairName);
			ensure(NodeIdx != INDEX_NONE && NodeIdx < 128);

			FRelativeBodyEdgeNodeData& EdgeNode = OutGraphData.EdgeNodes.AddDefaulted_GetRef();
			EdgeNode.NodeIndex = static_cast<int8>(NodeIdx);
			EdgeNode.bPelvisOffsetAnchor = false;
		}

		OutGraphData.Edges.Reserve(NumEdges);
		OutFrameData.LocalPairPts.Reserve(2 * NumEdges);
		for (int32 BodyPairIdx = 0; BodyPairIdx < NumEdges; ++BodyPairIdx)
		{
			FRelativeBodyPairData& NewEdge = OutGraphData.Edges.AddDefaulted_GetRef();
			NewEdge.ConstraintType = ERelativeBodyNodeConstraintType::Full;
			NewEdge.PlaneNormal = FVector3f::ZeroVector;

			OutFrameData.LocalPairPts.Add(FramePointView[2 * BodyPairIdx + 0]);
			OutFrameData.LocalPairPts.Add(FramePointView[2 * BodyPairIdx + 1]);
		}
	}

	if (PropNotify != nullptr && PropNotify->NumSamples > 0)
	{
		int32 NumPropBones = PropNotify->OffsetTransformsForBones.Num();
		int32 NumEdges = PropNotify->bPropsPairsIsParentDominates.Num();
		int32 NumEdgeNodes = PropNotify->PropsPairs.Num();

		TArray<double> PairSpeeds;
		int32 NumPropSamples = PropNotify->NumSamples;
		if (bAdaptiveTemporalSmoothing)
		{
			CacheData.ComputePairBoneSpeeds(PairSpeeds,
				CacheData.AnimSeqPlayHead,
				CacheData.PropSampleRate,
				NumPropSamples,
				PropNotify->PropsPairs);
		}

		TConstArrayView<FVector3f> FramePointView = CacheData.ApplyTemporalSmoothing(
			CacheData.AnimSeqPlayHead,
			CacheData.PropSampleRate,
			TemporalSmoothingRadius,
			NumPropSamples, NumEdgeNodes,
			PropNotify->PropsPairsLocalReference,
			PairSpeeds);

		OutGraphData.Nodes.Reserve(OutGraphData.Nodes.Num() + NumPropBones);
		for (const TPair<FName, FTransform>& BodyTfmPair : PropNotify->OffsetTransformsForBones)
		{
			FName BoneName = BodyTfmPair.Key;
			if (NodeNames.Contains(BoneName))
			{
				continue;
			}

			NodeNames.Add(BoneName);
			FRelativeBodyNodeData& NewNode = OutGraphData.Nodes.AddDefaulted_GetRef();
			NewNode.BoneName = BoneName;
			NewNode.bAttachBone = false;
			NewNode.bAllowScale = false;
			NewNode.bForceFixed = false;
			NewNode.LocalOffsetTfm = BodyTfmPair.Value;
		}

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
				FloorNode = &OutGraphData.Nodes[NodeIdx];
			}
			else
			{
				NodeNames.Add(PropPairName);
				FloorNode = &OutGraphData.Nodes.AddDefaulted_GetRef();
			}

			FloorNode->BoneName = PropPairName;
			FloorNode->bAttachBone = false;
			FloorNode->bAllowScale = false;
			FloorNode->bForceFixed = true;
			FloorNode->LocalOffsetTfm = FTransform::Identity;
		}

		int32 PairOffset = OutGraphData.EdgeNodes.Num() / 2;
		OutGraphData.EdgeNodes.Reserve(OutGraphData.EdgeNodes.Num() + NumEdgeNodes);
		for (int32 EdgeNodeIdx = 0; EdgeNodeIdx < NumEdgeNodes; ++EdgeNodeIdx)
		{
			FName PropPairName = PropNotify->PropsPairs[EdgeNodeIdx];
			int32 NodeIdx = NodeNames.Find(PropPairName);
			ensure(NodeIdx != INDEX_NONE && NodeIdx < 128);

			FRelativeBodyEdgeNodeData& EdgeNode = OutGraphData.EdgeNodes.AddDefaulted_GetRef();
			EdgeNode.NodeIndex = static_cast<int8>(NodeIdx);
			EdgeNode.bPelvisOffsetAnchor = false;
		}

		OutGraphData.Edges.Reserve(OutGraphData.Edges.Num() + NumEdges);
		OutFrameData.LocalPairPts.Reserve(OutFrameData.LocalPairPts.Num() + 2 * NumEdges);
		for (int32 PropPairIdx = 0; PropPairIdx < NumEdges; ++PropPairIdx)
		{
			int32 PairIdx = PropPairIdx + PairOffset;
			int32 NodeIdxA = OutGraphData.EdgeNodes[2 * PairIdx + 0].NodeIndex;
			int32 NodeIdxB = OutGraphData.EdgeNodes[2 * PairIdx + 1].NodeIndex;

			bool bFloorConstraint = (OutGraphData.Nodes[NodeIdxB].BoneName == FName("Floor"));

			OutGraphData.Nodes[NodeIdxA].bAttachBone = true;
			OutGraphData.Nodes[NodeIdxA].bAllowScale = true;

			FRelativeBodyPairData& NewEdge = OutGraphData.Edges.AddDefaulted_GetRef();
			NewEdge.ConstraintType = bFloorConstraint ? ERelativeBodyNodeConstraintType::Normal : ERelativeBodyNodeConstraintType::Full;
			NewEdge.PlaneNormal = bFloorConstraint ? FVector3f::UpVector : FVector3f::ZeroVector;

			OutFrameData.LocalPairPts.Add(FramePointView[2 * PropPairIdx + 0]);
			OutFrameData.LocalPairPts.Add(FramePointView[2 * PropPairIdx + 1]);
		}
	}
}

void ResetCacheNotifyData(FRelativeIKCacheNotifyData& CacheData)
{
	CacheData = FRelativeIKCacheNotifyData{};
}
