// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/CoreMiscDefines.h"
#include "Relevancy/ITakeRecorderRelevancyMonitor.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API TAKESCORE_API

class UTakeRecorderSource;

namespace UE::TakesCore
{

/** Result of applying a relevancy transition to a created source. */
enum class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ETakeRecorderRelevancyApplyResult : uint8
{
	/** No source was created for the candidate, or it no longer exists. */
	NoSource,

	/** The source was suspended or resumed, or already was. */
	Applied,

	/** The source could not be suspended or resumed. It is not retried, so it stays as it is until the next transition. */
	Failed
};

/**
 * The set of sources a relevancy consumer created for its candidates, and the means to suspend or resume them as their
 * candidates change relevancy. Relevancy only suspends or resumes these. Each candidate maps to one source: a pooled object
 * that is spawned again, or a streamed object that is reloaded as a new object, is not tracked as the same candidate. A
 * source removed from its sources list is dropped.
 */
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancySourceSet
{
public:
	UE_API FTakeRecorderRelevancySourceSet();

	/** Stops tracking source removals. */
	UE_API ~FTakeRecorderRelevancySourceSet();

	UE_NONCOPYABLE(FTakeRecorderRelevancySourceSet);

	/**
	 * Records that InSource was created to record a candidate. Replaces any source already recorded for that candidate, and
	 * drops whichever candidate InSource was recorded against before, as a source records only one candidate at a time.
	 *
	 * @param InCandidateKey	Key of the candidate.
	 * @param InSource			The source created for it.
	 */
	UE_API void Add(FObjectKey InCandidateKey, UTakeRecorderSource& InSource);

	/** @return The source created for the candidate with InCandidateKey, or null if there is none or it is destroyed or about to be. */
	UE_API UTakeRecorderSource* Find(FObjectKey InCandidateKey) const;

	/**
	 * Suspends the candidate's source when it became irrelevant, or resumes it when it became relevant. A failure is logged
	 * once per source.
	 *
	 * @param InCandidateKey	Key of the candidate.
	 * @param InChangeType		The candidate's transition.
	 * @return Whether there was a source and whether it could be suspended or resumed.
	 */
	UE_API ETakeRecorderRelevancyApplyResult ApplyRelevancyChange(FObjectKey InCandidateKey, ITakeRecorderRelevancyMonitor::ERelevancyChangeType InChangeType);

	/** @return Every created source that still exists and has not been removed from its sources list. */
	UE_API TArray<UTakeRecorderSource*> GetValidSources() const;

	/** @return The number of candidates with a created source. */
	UE_API int32 Num() const;

	/** Forgets every created source and stops tracking source removals. */
	UE_API void Reset();

private:
	/** A source created for a candidate. */
	struct FCreatedSource
	{
		/** The source. */
		TWeakObjectPtr<UTakeRecorderSource> Source;

		/** Key of the source, kept so its entry in CandidateBySource can be removed after it is destroyed. */
		FObjectKey SourceKey;
	};

	/** Drops InSource when it is removed from its sources list. */
	void HandleSourceRemoved(UTakeRecorderSource* InSource);

	/** Created source per candidate. */
	TMap<FObjectKey, FCreatedSource> SourcesByCandidate;

	/** Candidate per created source, to drop a source by identity when it is removed or recorded against another candidate. */
	TMap<FObjectKey, FObjectKey> CandidateBySource;

	/** Sources whose failure to suspend or resume has been logged. Entries are dropped with their source. */
	TSet<FObjectKey> SourcesReportedFailed;

	/** Handle for the source-removed binding, valid while any source is tracked. */
	FDelegateHandle SourceRemovedHandle;
};

} // namespace UE::TakesCore

#undef UE_API
