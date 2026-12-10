// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityProvider.h"

#include "AnimParityTraceUtils.h"
#include "IAnimationProvider.h"
#include "Math/NumericLimits.h"
#include "Misc/ScopeLock.h"

namespace TraceServices
{
	thread_local FProviderLock::FThreadLocalState GAnimParityProviderLockState;
}

FName FAnimParityProvider::ProviderName("AnimParityProvider");

const FAnimParityProvider* FAnimParityProvider::Find(const TraceServices::IAnalysisSession& InSession)
{
	return InSession.ReadProvider<FAnimParityProvider>(ProviderName);
}

FAnimParityProvider::FAnimParityProvider(TraceServices::IAnalysisSession& InSession)
	: Session(InSession)
{
}

void FAnimParityProvider::BeginRead() const
{
	Lock.BeginRead(TraceServices::GAnimParityProviderLockState);
}

void FAnimParityProvider::EndRead() const
{
	Lock.EndRead(TraceServices::GAnimParityProviderLockState);
}

void FAnimParityProvider::ReadAccessCheck() const
{
	Lock.ReadAccessCheck(TraceServices::GAnimParityProviderLockState);
}

void FAnimParityProvider::BeginEdit() const
{
	Lock.BeginWrite(TraceServices::GAnimParityProviderLockState);
}

void FAnimParityProvider::EndEdit() const
{
	Lock.EndWrite(TraceServices::GAnimParityProviderLockState);
}

void FAnimParityProvider::EditAccessCheck() const
{
	Lock.WriteAccessCheck(TraceServices::GAnimParityProviderLockState);
}

void FAnimParityProvider::AppendFrameMarker(uint64 InSubjectId, const FAnimParityFrameMarker& InMarker)
{
	EditAccessCheck();

	Subjects.FindOrAdd(InSubjectId).Markers.Add(InMarker);
}

void FAnimParityProvider::AppendMeshParentIndices(uint64 InMeshId, TConstArrayView<int32> InParentIndices)
{
	EditAccessCheck();

	MeshParentIndices.Add(InMeshId, TArray<int32>(InParentIndices));
}

bool FAnimParityProvider::HasSubject(uint64 InSubjectId) const
{
	ReadAccessCheck();

	return Subjects.Contains(InSubjectId);
}

void FAnimParityProvider::EnumerateSubjects(TFunctionRef<void(uint64 InSubjectId)> InCallback) const
{
	ReadAccessCheck();

	for (const TPair<uint64, FSubject>& Entry : Subjects)
	{
		InCallback(Entry.Key);
	}
}

TConstArrayView<int32> FAnimParityProvider::FindMeshParentIndices(uint64 InMeshId) const
{
	ReadAccessCheck();

	const TArray<int32>* const ParentIndices = MeshParentIndices.Find(InMeshId);
	return ParentIndices ? TConstArrayView<int32>(*ParentIndices) : TConstArrayView<int32>();
}

void FAnimParityProvider::EnumerateFrameResults(uint64 InSubjectId, double InStartProfileTime, double InEndProfileTime, TFunctionRef<void(const FAnimParityFrameResult&)> InCallback) const
{
	using namespace UE::AnimParity::Editor;

	ReadAccessCheck();

	const FSubject* const Subject = Subjects.Find(InSubjectId);
	const IAnimationProvider* const AnimationProvider = FindAnimationProvider(Session);
	if (Subject == nullptr || AnimationProvider == nullptr)
	{
		return;
	}

	FScopeLock CacheScopeLock(&CacheLock);

	// A frame's poses can still be on their way until a marker arrives a full search window later, unless analysis is done.
	const TArray<FAnimParityFrameMarker>& Markers = Subject->Markers;
	const double LatestMarkerTime = Markers.IsEmpty() ? 0.0 : Markers.Last().ProfileTime;
	const double SettledTime = Session.IsAnalysisComplete() ? TNumericLimits<double>::Max() : LatestMarkerTime - PoseSearchWindowSeconds;

	TraceServices::FProviderReadScopeLock AnimationReadScope(*AnimationProvider);
	auto ReadMarkerPose = [AnimationProvider](uint64 InComponentId, const FAnimParityFrameMarker& InMarker, uint64& OutMeshId, TArray<FTransform>& OutPose)
	{
		FSkeletalMeshPoseMessage Message;
		FTransform ComponentToWorld;
		if (!FindFramePose(*AnimationProvider, InComponentId, InMarker, Message) || !ReadPose(*AnimationProvider, Message, ComponentToWorld, OutPose))
		{
			return false;
		}
		OutMeshId = Message.MeshId;
		return true;
	};
	auto FindParents = [this](uint64 InMeshId) { return FindMeshParentIndices(InMeshId); };

	Subject->Cache.Enumerate(Markers, InStartProfileTime, InEndProfileTime, SettledTime, ReadMarkerPose, FindParents, InCallback);
}

bool FAnimParityProvider::FindFrameResult(uint64 InSubjectId, double InFrameStartTime, double InFrameEndTime, FAnimParityFrameResult& OutResult) const
{
	bool bFound = false;
	EnumerateFrameResults(InSubjectId, InFrameStartTime, InFrameEndTime, [&OutResult, &bFound](const FAnimParityFrameResult& InResult)
	{
		OutResult = InResult;
		bFound = true;
	});
	return bFound;
}
