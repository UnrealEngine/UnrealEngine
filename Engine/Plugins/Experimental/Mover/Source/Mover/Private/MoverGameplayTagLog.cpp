// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverGameplayTagLog.h"
#include "MoverLog.h"

void LogGameplayTagDriftDetect(
	const FString& ActorName,
	const TCHAR* RoleStr,
	const FMoverTimeStep& TimeStep,
	const FGameplayTag& Tag,
	bool bWasAdded,
	const TArray<TSharedPtr<FMoverSimulationEventData>>& Events,
	const FGameplayTagContainer& PreviousTags,
	const FGameplayTagContainer& NewTags)
{
	if (!MoverCVars::EnableGameplayTagLog)
	{
		return;
	}

	UE_LOG(LogMover, Log, TEXT("[GameplayTagLog][GT:DriftDetect] Actor=%s Role=%s Frame=%d TimeMs=%.3f IsResim=%d IsFirstResim=%d Tag=%s Change=%s Status=MissingEvent EventQueueSize=%d PreviousTags=[%s] NewTags=[%s]"),
		*ActorName, RoleStr,
		TimeStep.ServerFrame, TimeStep.BaseSimTimeMs,
		(int32)TimeStep.bIsResimulating, (int32)TimeStep.bIsFirstResimFrame,
		*Tag.ToString(), bWasAdded ? TEXT("Added") : TEXT("Removed"),
		Events.Num(),
		*PreviousTags.ToStringSimple(), *NewTags.ToStringSimple());

	for (const TSharedPtr<FMoverSimulationEventData>& E : Events)
	{
		if (!E.IsValid())
		{
			continue;
		}

		const FMoverGameplayTagChangeEventData* TagEvent = E->CastTo<FMoverGameplayTagChangeEventData>();
		if (TagEvent)
		{
			UE_LOG(LogMover, Log, TEXT("[GameplayTagLog][GT:DriftDetect:Event] Actor=%s Role=%s Frame=%d TimeMs=%.3f IsResim=%d IsRollback=%d Tag=%s Change=%s"),
				*ActorName, RoleStr, E->Context.ServerFrame, E->Context.EventTimeMs,
				(int32)E->Context.bIsDuringResimulation, (int32)E->Context.bIsCausedByRollback,
				*TagEvent->Tag.ToString(), TagEvent->bWasAdded ? TEXT("Added") : TEXT("Removed"));
		}
		else
		{
			UE_LOG(LogMover, Log, TEXT("[GameplayTagLog][GT:DriftDetect:Event] Actor=%s Role=%s Frame=%d TimeMs=%.3f IsResim=%d IsRollback=%d"),
				*ActorName, RoleStr, E->Context.ServerFrame, E->Context.EventTimeMs,
				(int32)E->Context.bIsDuringResimulation, (int32)E->Context.bIsCausedByRollback);
		}
	}
}
