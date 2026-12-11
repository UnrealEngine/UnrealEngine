// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Cadence/CadenceInputSubsystem.h"

/** Pure input merge rules (Cadence.Input.Merge): how a step's frames fold into one entry and when an earlier one holds forward. */

/** The input action names in NameList, a comma-separated list; spaces around names and empty entries are ignored. */
inline TSet<FName> CadenceParseActionNames(const FString& NameList)
{
	TArray<FString> Names;
	NameList.ParseIntoArray(Names, TEXT(","));
	TSet<FName> Parsed;
	for (const FString& Name : Names)
	{
		const FString Trimmed = Name.TrimStartAndEnd();
		if (!Trimmed.IsEmpty())
		{
			Parsed.Add(FName(*Trimmed));
		}
	}
	return Parsed;
}

/** A later frame of the step folds in: edges summed, a press kept over a release (a same-tick tap) while the release still brings how long the activation lasted; cumulative values add. */
inline void CadenceMergeInputEntry(FCadenceInputEntry& Into, const FCadenceInputEntry& Next, bool bCumulative)
{
	if (bCumulative)
	{
		Into.TriggerEventMask |= Next.TriggerEventMask;
		/** The wider type: a frame without events records a default (Boolean) entry, which would keep only X of the sum. */
		const EInputActionValueType SumType = FMath::Max(Into.Value.GetValueType(), Next.Value.GetValueType());
		Into.Value = FInputActionValue(SumType, Into.Value.Get<FVector>() + Next.Value.Get<FVector>());
		Into.ElapsedProcessedTime = Next.ElapsedProcessedTime;
		Into.ElapsedTriggeredTime = Next.ElapsedTriggeredTime;
		return;
	}
	const bool bHasPressValue = EnumHasAnyFlags(Into.TriggerEventMask, ETriggerEvent::Started | ETriggerEvent::Triggered);
	const bool bIsPress = EnumHasAnyFlags(Next.TriggerEventMask, ETriggerEvent::Started | ETriggerEvent::Triggered);
	const bool bHadEnd = EnumHasAnyFlags(Into.TriggerEventMask, ETriggerEvent::Completed | ETriggerEvent::Canceled);
	const bool bIsEnd = EnumHasAnyFlags(Next.TriggerEventMask, ETriggerEvent::Completed | ETriggerEvent::Canceled);
	/** A frame without events after a release only records that the input stayed released: the release keeps its value. */
	const bool bIdleAfterEnd = Next.TriggerEventMask == ETriggerEvent::None && bHadEnd;
	Into.TriggerEventMask |= Next.TriggerEventMask;
	if (bIsPress || (!bHasPressValue && !bIdleAfterEnd))
	{
		Into.Value = Next.Value;
	}
	/** The times are the newest activation's. A press brings its own; an end brings how long its activation lasted, whichever value the step keeps, and the frames after it in the step bring none. */
	if (bIsPress || (!bHasPressValue && !bHadEnd && !bIsEnd))
	{
		Into.ElapsedProcessedTime = Next.ElapsedProcessedTime;
		Into.ElapsedTriggeredTime = Next.ElapsedTriggeredTime;
	}
	else if (bIsEnd)
	{
		Into.ElapsedProcessedTime = FMath::Max(Into.ElapsedProcessedTime, Next.ElapsedProcessedTime);
		Into.ElapsedTriggeredTime = FMath::Max(Into.ElapsedTriggeredTime, Next.ElapsedTriggeredTime);
	}
}

/** Whether a frame without its own entry holds an earlier level; a cumulative amount happened once and must not apply again. */
inline bool CadenceCanHoldInputForward(ECadenceInputExtrapolation Extrapolation, bool bCumulative)
{
	return Extrapolation != ECadenceInputExtrapolation::None && !bCumulative;
}
