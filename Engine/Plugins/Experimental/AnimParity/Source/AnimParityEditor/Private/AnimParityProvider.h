// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParityFrameCache.h"
#include "Common/ProviderLock.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "Templates/Function.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace TraceServices
{
	extern thread_local FProviderLock::FThreadLocalState GAnimParityProviderLockState;
}

/** Holds the AnimParity frame markers and measures each frame from the animation pose timelines when it is read. */
class FAnimParityProvider : public TraceServices::IProvider, public TraceServices::IEditableProvider
{
public:
	static FName ProviderName;

	static const FAnimParityProvider* Find(const TraceServices::IAnalysisSession& InSession);

	explicit FAnimParityProvider(TraceServices::IAnalysisSession& InSession);

	//~ Begin IProvider interface
	virtual void BeginRead() const override;
	virtual void EndRead() const override;
	virtual void ReadAccessCheck() const override;
	//~ End IProvider interface

	//~ Begin IEditableProvider interface
	virtual void BeginEdit() const override;
	virtual void EndEdit() const override;
	virtual void EditAccessCheck() const override;
	//~ End IEditableProvider interface

	void AppendFrameMarker(uint64 InSubjectId, const FAnimParityFrameMarker& InMarker);
	void AppendMeshParentIndices(uint64 InMeshId, TConstArrayView<int32> InParentIndices);

	bool HasSubject(uint64 InSubjectId) const;
	void EnumerateSubjects(TFunctionRef<void(uint64 InSubjectId)> InCallback) const;

	/** The mesh's bone parents, INDEX_NONE for the root, or an empty view for a mesh the trace has yet to describe. */
	TConstArrayView<int32> FindMeshParentIndices(uint64 InMeshId) const;

	/** Calls back with every measured frame whose trace time falls in the range, in time order. Takes the animation provider's read lock. */
	void EnumerateFrameResults(uint64 InSubjectId, double InStartProfileTime, double InEndProfileTime, TFunctionRef<void(const FAnimParityFrameResult&)> InCallback) const;

	/** The subject's last measured frame in a game frame's time range, which holds the marker of that frame. */
	bool FindFrameResult(uint64 InSubjectId, double InFrameStartTime, double InFrameEndTime, FAnimParityFrameResult& OutResult) const;

private:
	struct FSubject
	{
		TArray<FAnimParityFrameMarker> Markers;
		mutable UE::AnimParity::Editor::FAnimParityFrameCache Cache;
	};

	TraceServices::IAnalysisSession& Session;
	mutable TraceServices::FProviderLock Lock;

	// Readers share the provider's read lock, so the frame caches have their own.
	mutable FCriticalSection CacheLock;

	TMap<uint64, FSubject> Subjects;
	TMap<uint64, TArray<int32>> MeshParentIndices;
};
