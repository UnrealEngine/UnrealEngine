// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityTraceUtils.h"

#include "AnimParityFrameCache.h"
#include "Common/ProviderLock.h"
#include "Engine/SkeletalMesh.h"
#include "IAnimationProvider.h"
#include "IGameplayProvider.h"
#include "Math/NumericLimits.h"
#include "ReferenceSkeleton.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Frames.h"
#include "UObject/UObjectGlobals.h"

namespace UE::AnimParity::Editor
{

const IAnimationProvider* FindAnimationProvider(const TraceServices::IAnalysisSession& InSession)
{
	static const FName AnimationProviderName("AnimationProvider");
	return InSession.ReadProvider<IAnimationProvider>(AnimationProviderName);
}

const IGameplayProvider* FindGameplayProvider(const TraceServices::IAnalysisSession& InSession)
{
	static const FName GameplayProviderName("GameplayProvider");
	return InSession.ReadProvider<IGameplayProvider>(GameplayProviderName);
}

bool FindGameFrame(const TraceServices::IAnalysisSession& InSession, double InTraceTime, TraceServices::FFrame& OutFrame)
{
	TraceServices::FAnalysisSessionReadScope SessionReadScope(InSession);
	return TraceServices::ReadFrameProvider(InSession).GetFrameFromTime(TraceFrameType_Game, InTraceTime, OutFrame);
}

bool FindFramePose(const IAnimationProvider& InAnimationProvider, uint64 InComponentId, const FAnimParityFrameMarker& InMarker, FSkeletalMeshPoseMessage& OutMessage)
{
	bool bFound = false;
	double LatestTime = TNumericLimits<double>::Lowest();
	InAnimationProvider.ReadSkeletalMeshPoseTimeline(InComponentId, [&InMarker, &OutMessage, &bFound, &LatestTime](const IAnimationProvider::SkeletalMeshPoseTimeline& InTimeline, bool bInHasCurves)
	{
		InTimeline.EnumerateEvents(InMarker.ProfileTime - PoseSearchWindowSeconds, InMarker.ProfileTime + PoseSearchWindowSeconds,
			[&InMarker, &OutMessage, &bFound, &LatestTime](double InStartTime, double InEndTime, uint32 InDepth, const FSkeletalMeshPoseMessage& InMessage)
			{
				// An interval that opened before the window belongs to a mesh that stopped tracing, so its counter can be from an earlier wrap.
				const bool bStartsInWindow = InStartTime >= InMarker.ProfileTime - PoseSearchWindowSeconds;
				if (bStartsInWindow && InMessage.FrameCounter == InMarker.FrameCounter && InStartTime > LatestTime)
				{
					LatestTime = InStartTime;
					OutMessage = InMessage;
					bFound = true;
				}
				return TraceServices::EEventEnumerate::Continue;
			});
	});
	return bFound;
}

double GetAnalyzedDuration(const TraceServices::IAnalysisSession& InSession)
{
	TraceServices::FAnalysisSessionReadScope SessionReadScope(InSession);
	return InSession.GetDurationSeconds();
}

bool ReadPose(const IAnimationProvider& InAnimationProvider, const FSkeletalMeshPoseMessage& InMessage, FTransform& OutComponentToWorld, TArray<FTransform>& OutPose)
{
	OutPose.Reset();
	const FSkeletalMeshInfo* const MeshInfo = InAnimationProvider.FindSkeletalMeshInfo(InMessage.MeshId);
	if (MeshInfo == nullptr || MeshInfo->BoneCount != InMessage.NumTransforms || InMessage.NumTransforms == 0)
	{
		return false;
	}

	InAnimationProvider.GetSkeletalMeshComponentSpacePose(InMessage, *MeshInfo, OutComponentToWorld, OutPose);
	return OutPose.Num() == InMessage.NumTransforms;
}

TArray<FName> GetTracedBoneNames(const TraceServices::IAnalysisSession& InSession, uint64 InMeshId)
{
	FString MeshPath;
	if (const IGameplayProvider* const GameplayProvider = FindGameplayProvider(InSession))
	{
		TraceServices::FProviderReadScopeLock GameplayReadScope(*GameplayProvider);
		if (const FObjectInfo* const MeshInfo = GameplayProvider->FindObjectInfo(InMeshId))
		{
			MeshPath = MeshInfo->PathName;
		}
	}

	TArray<FName> Names;
	if (const USkeletalMesh* const Mesh = MeshPath.IsEmpty() ? nullptr : LoadObject<USkeletalMesh>(nullptr, *MeshPath))
	{
		const FReferenceSkeleton& RefSkeleton = Mesh->GetRefSkeleton();
		Names.Reserve(RefSkeleton.GetNum());
		for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
		{
			Names.Add(RefSkeleton.GetBoneName(BoneIndex));
		}
	}
	return Names;
}

} // namespace UE::AnimParity::Editor
