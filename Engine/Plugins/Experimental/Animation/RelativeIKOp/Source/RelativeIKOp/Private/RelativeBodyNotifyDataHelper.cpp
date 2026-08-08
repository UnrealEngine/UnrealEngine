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
				if (Cast<URelativeGraphBakeAnimNotify>(Notify))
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
						if (Cast<URelativeGraphBakeAnimNotify>(NotifyEvent.Notify))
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

	// TODO: This loop only really works w/ at most one notify
	for (const FAnimNotifyEvent& NotifyEvent : CacheSourceAnimSequence->Notifies)
	{
		if (URelativeGraphBakeAnimNotify* BakedNotifyInfo = Cast<URelativeGraphBakeAnimNotify>(NotifyEvent.Notify))
		{
			UpdateCacheNotifyInfo(BakedNotifyInfo);
			break;
		}
	}

	// CachedUID = HashCombine(GetTypeHash(Sequence->GetPackage()->GetFName()), GetTypeHash(Sequence->GetFName()));
}

void FRelativeIKCacheNotifyData::ResetCacheNotifyInfo()
{
	CachedUID = 0;
	SegmentStartTime = -1.0f;
	SegmentEndTime = -1.0f;
	AnimSampleRate = 30.0f;
	CachedNotifyInfo = nullptr;
}

void FRelativeIKCacheNotifyData::UpdateCacheNotifyInfo(URelativeGraphBakeAnimNotify* NotifyInfo)
{
	if (NotifyInfo->GraphData.Nodes.IsEmpty() || CachedNotifyInfo)
	{
		return;
	}

	CachedNotifyInfo = NotifyInfo;
	if (CachedNotifyInfo->SampleTimes.Num() >= 2)
	{
		const float DeltaT = CachedNotifyInfo->SampleTimes[1] - CachedNotifyInfo->SampleTimes[0];
		AnimSampleRate = FMath::RoundToFloat(1.0f / DeltaT);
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

void FRelativeIKCacheNotifyData::ComputePairBoneSpeeds(TArray<double>& OutFrameSpeeds, float Time, float SampleRate, int32 NumSamples, const FRelativeBodyGraphData& GraphData)
{
	const TArray<FRelativeBodyNodeData>& Nodes = GraphData.Nodes;
	const TArray<FRelativeBodyEdgeNodeData>& EdgeNodes = GraphData.EdgeNodes;
	int32 NumEdgeNodes = EdgeNodes.Num();
	OutFrameSpeeds.Init(0, NumEdgeNodes);

	if (!CacheSourceAnimSequence || Nodes.IsEmpty() || NumSamples <= 0)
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

	for (int32 Idx = 0; Idx < NumEdgeNodes; ++Idx)
	{
		const int32 NodeIdx = EdgeNodes[Idx].NodeIndex;
		const int32 BoneIdx = RefSkel.FindBoneIndex(Nodes[NodeIdx].BoneName);
		if (!PoseA.IsValidIndex(BoneIdx))
		{
			continue;
		}

		const FVector PosA = PoseA[BoneIdx].GetLocation();
		const FVector PosB = PoseB[BoneIdx].GetLocation();

		OutFrameSpeeds[Idx] = (PosB - PosA).Length() / ActualDt;
	}
}

TConstArrayView<FVector3f> FRelativeIKCacheNotifyData::ApplyTemporalSmoothing(float Time, float SampleRate, int32 SmoothRadius, int32 NumSamples, int32 NumBodies, const TArray<FRelativeBodyFrameData>& FrameData, const TArray<double>& PairBoneSpeeds)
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
				const TArray<FVector3f>& Points = FrameData[FrameIdx].LocalPairPts;
				const float Sigma = 0.25f * static_cast<float>(Rad);
				const float SmoothDist = static_cast<float>(FrameIdx) - Time * SampleRate;
				const float SmoothWeight = FMath::Exp(-0.5f * (SmoothDist * SmoothDist) / (Sigma * Sigma));
				SmoothedPoints[BodyIdx] += SmoothWeight * Points[BodyIdx];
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
			return {FrameData[SampleIdx].LocalPairPts.GetData(), NumBodies};
		}

		float Lambda = static_cast<float>(SampleIdx2) - Time * SampleRate;
		SmoothedPoints.SetNumUninitialized(NumBodies);
		for (int BodyIdx = 0; BodyIdx < NumBodies; ++BodyIdx)
		{
			SmoothedPoints[BodyIdx] = Lambda * FrameData[SampleIdx].LocalPairPts[BodyIdx]
				+ (1.f - Lambda) * FrameData[SampleIdx2].LocalPairPts[BodyIdx];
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
			const TArray<FVector3f>& Points = FrameData[FrameIdx].LocalPairPts;
			const float Sigma = 0.25f * static_cast<float>(SmoothRadius);
			const float SmoothDist = static_cast<float>(FrameIdx) - Time * SampleRate;
			const float SmoothWeight = FMath::Exp(-0.5f * (SmoothDist * SmoothDist) / (Sigma * Sigma));
			SmoothedPoints[BodyIdx] += SmoothWeight * Points[BodyIdx];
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
	TObjectPtr<const URelativeGraphBakeAnimNotify> GraphNotify = CacheData.CachedNotifyInfo;
	
	OutGraphData.UID = 0;
	OutGraphData.Nodes.Reset();
	OutGraphData.Edges.Reset();
	OutGraphData.EdgeNodes.Reset();
	OutFrameData.LocalPairPts.Reset();
	
	if (!GraphNotify || GraphNotify->SampleTimes.IsEmpty())
	{
		return;
	}
	
	OutGraphData = GraphNotify->GraphData;
	OutGraphData.UID = GraphNotify->GraphData.UID;
	
	OutFrameData.LocalPairPts.Reset(GraphNotify->SamplePairs[0].LocalPairPts.Num());
	
	TArray<double> PairSpeeds;
	const int32 NumSamples = GraphNotify->SampleTimes.Num();
	const int32 NumEdgeNodes = GraphNotify->GraphData.EdgeNodes.Num();
	// if (bAdaptiveTemporalSmoothing)
	// {
	// 	// TODO: A more accurate pair-based sampler, along w/ smoothing needs to be in bake
	// 	CacheData.ComputePairBoneSpeeds(PairSpeeds,
	// 		CacheData.AnimSeqPlayHead,
	// 		CacheData.AnimSampleRate,
	// 		NumSamples,
	// 		GraphNotify->GraphData);
	// }
	//
	// OutFrameData.LocalPairPts = CacheData.ApplyTemporalSmoothing(
	// 	CacheData.AnimSeqPlayHead,
	// 	CacheData.AnimSampleRate,
	// 	0,
	// 	NumSamples, NumEdgeNodes,
	// 	GraphNotify->SamplePairs,
	// 	PairSpeeds);
	
	{
		const float Time = CacheData.AnimSeqPlayHead;
		const float SampleRate = CacheData.AnimSampleRate;
		const TArray<FRelativeBodyFrameData>& FrameData = GraphNotify->SamplePairs;
		TArray<FVector3f>& SmoothedPoints = OutFrameData.LocalPairPts;
		
		int32 SampleIdx = FMath::Clamp(static_cast<int32>(Time * SampleRate), 0, NumSamples - 1);
		int32 SampleIdx2 = FMath::Clamp(SampleIdx + 1, 0, NumSamples - 1);
		if (SampleIdx == SampleIdx2)
		{
			SmoothedPoints = FrameData[SampleIdx].LocalPairPts;
		}

		float Lambda = Time * SampleRate - static_cast<float>(SampleIdx);
		SmoothedPoints.SetNumUninitialized(NumEdgeNodes);
		for (int BodyIdx = 0; BodyIdx < NumEdgeNodes; ++BodyIdx)
		{
			SmoothedPoints[BodyIdx] = FMath::Lerp(FrameData[SampleIdx].LocalPairPts[BodyIdx], FrameData[SampleIdx2].LocalPairPts[BodyIdx], Lambda);
		}
	}
}

void ResetCacheNotifyData(FRelativeIKCacheNotifyData& CacheData)
{
	CacheData = FRelativeIKCacheNotifyData{};
}
