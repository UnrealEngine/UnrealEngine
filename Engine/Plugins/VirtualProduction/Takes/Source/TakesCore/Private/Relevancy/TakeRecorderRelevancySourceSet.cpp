// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancySourceSet.h"

#include "Logging/LogMacros.h"
#include "TakeRecorderSource.h"
#include "TakeRecorderSources.h"
#include "TakesCoreLog.h"
#include "Templates/Tuple.h"
#include "UObject/UObjectBaseUtility.h"

namespace UE::TakesCore
{

FTakeRecorderRelevancySourceSet::FTakeRecorderRelevancySourceSet() = default;

FTakeRecorderRelevancySourceSet::~FTakeRecorderRelevancySourceSet()
{
	Reset();
}

void FTakeRecorderRelevancySourceSet::Add(FObjectKey InCandidateKey, UTakeRecorderSource& InSource)
{
	const FObjectKey SourceKey(&InSource);

	// A source records one candidate at a time, so recording it against a new candidate drops the one it recorded before.
	if (const FObjectKey* PreviousCandidateKey = CandidateBySource.Find(SourceKey))
	{
		if (*PreviousCandidateKey != InCandidateKey)
		{
			SourcesByCandidate.Remove(*PreviousCandidateKey);
		}
	}

	if (const FCreatedSource* PreviousSource = SourcesByCandidate.Find(InCandidateKey))
	{
		CandidateBySource.Remove(PreviousSource->SourceKey);
		SourcesReportedFailed.Remove(PreviousSource->SourceKey);
	}

	SourcesByCandidate.Add(InCandidateKey, FCreatedSource{ .Source = &InSource, .SourceKey = SourceKey });
	CandidateBySource.Add(SourceKey, InCandidateKey);

	if (!SourceRemovedHandle.IsValid())
	{
		SourceRemovedHandle = UTakeRecorderSources::OnSourceRemoved().AddRaw(this, &FTakeRecorderRelevancySourceSet::HandleSourceRemoved);
	}
}

UTakeRecorderSource* FTakeRecorderRelevancySourceSet::Find(FObjectKey InCandidateKey) const
{
	const FCreatedSource* CreatedSource = SourcesByCandidate.Find(InCandidateKey);
	if (!CreatedSource)
	{
		return nullptr;
	}

	UTakeRecorderSource* Source = CreatedSource->Source.Get();
	return ::IsValid(Source) ? Source : nullptr;
}

ETakeRecorderRelevancyApplyResult FTakeRecorderRelevancySourceSet::ApplyRelevancyChange(FObjectKey InCandidateKey, ITakeRecorderRelevancyMonitor::ERelevancyChangeType InChangeType)
{
	UTakeRecorderSource* Source = Find(InCandidateKey);
	if (!Source)
	{
		return ETakeRecorderRelevancyApplyResult::NoSource;
	}

	const bool bPause = InChangeType == ITakeRecorderRelevancyMonitor::ERelevancyChangeType::BecameIrrelevant;
	const bool bSucceeded = bPause ? Source->PauseRecording() : Source->ResumeRecording();
	if (bSucceeded)
	{
		return ETakeRecorderRelevancyApplyResult::Applied;
	}

	bool bAlreadyReported = false;
	SourcesReportedFailed.Add(FObjectKey(Source), &bAlreadyReported);
	if (!bAlreadyReported)
	{
		UE_LOGF(LogTakesCore, Warning, "Relevancy: could not %ls %ls. It keeps its current state until its relevancy changes again.",
			bPause ? TEXT("pause") : TEXT("resume"), *Source->GetPathName());
	}

	return ETakeRecorderRelevancyApplyResult::Failed;
}

TArray<UTakeRecorderSource*> FTakeRecorderRelevancySourceSet::GetValidSources() const
{
	TArray<UTakeRecorderSource*> ValidSources;
	ValidSources.Reserve(SourcesByCandidate.Num());
	for (const TPair<FObjectKey, FCreatedSource>& CreatedSource : SourcesByCandidate)
	{
		UTakeRecorderSource* Source = CreatedSource.Value.Source.Get();
		if (::IsValid(Source))
		{
			ValidSources.Add(Source);
		}
	}

	return ValidSources;
}

int32 FTakeRecorderRelevancySourceSet::Num() const
{
	return SourcesByCandidate.Num();
}

void FTakeRecorderRelevancySourceSet::Reset()
{
	if (SourceRemovedHandle.IsValid())
	{
		UTakeRecorderSources::OnSourceRemoved().Remove(SourceRemovedHandle);
		SourceRemovedHandle.Reset();
	}

	SourcesByCandidate.Reset();
	CandidateBySource.Reset();
	SourcesReportedFailed.Reset();
}

void FTakeRecorderRelevancySourceSet::HandleSourceRemoved(UTakeRecorderSource* InSource)
{
	const FObjectKey SourceKey(InSource);
	if (const FObjectKey* CandidateKey = CandidateBySource.Find(SourceKey))
	{
		SourcesByCandidate.Remove(*CandidateKey);
		CandidateBySource.Remove(SourceKey);
		SourcesReportedFailed.Remove(SourceKey);
	}
}

} // namespace UE::TakesCore
