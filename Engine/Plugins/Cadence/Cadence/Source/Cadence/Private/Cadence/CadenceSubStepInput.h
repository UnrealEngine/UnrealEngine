// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Cadence/CadenceInputSubsystem.h"

/** Sub-step input (cadence.VariableFrame.SubStepInput): pure rules for when within its step an entry's input happened. */

/** cadence.VariableFrame.SubStepInput: whether sub-step input is on. */
CADENCE_API bool CadenceIsSubStepInputEnabled();

/** Folds a frame at Fraction of its step into the merged entry: a level its last change, a cumulative action a part. */
inline void CadenceSubStepAddFrame(FCadenceInputEntry& Merged, const FCadenceInputEntry* PreviousFrame, const FCadenceInputEntry& Frame, float Fraction, bool bCumulative)
{
	if (bCumulative)
	{
		if (Frame.Value.IsNonZero())
		{
			/** Past the wire's cap, a frame's amount joins the last part: still applied, only a little early. */
			if (Merged.SubStepParts.Num() >= UE::Cadence::MaxSubStepPartsPerEntry)
			{
				Merged.SubStepParts.Last().Value += Frame.Value.Get<FVector>();
			}
			else
			{
				Merged.SubStepParts.Add({ Fraction, Frame.Value.Get<FVector>() });
			}
		}
		return;
	}
	/** A level changes with its value, held events or any edge; an unchanged frame keeps the step's earlier instant. */
	const ETriggerEvent HeldEvents = ETriggerEvent::Triggered | ETriggerEvent::Ongoing;
	const bool bEdge = EnumHasAnyFlags(Frame.TriggerEventMask, ETriggerEvent::Started | ETriggerEvent::Completed | ETriggerEvent::Canceled);
	const bool bChanged = PreviousFrame == nullptr || bEdge
		|| PreviousFrame->Value.Get<FVector>() != Frame.Value.Get<FVector>()
		|| (PreviousFrame->TriggerEventMask & HeldEvents) != (Frame.TriggerEventMask & HeldEvents);
	if (bChanged)
	{
		Merged.SubStepFraction = Fraction;
	}
}

/** Whether input at (Step, Fraction) is due in a frame ending at (EndStep, EndFraction): it lies before the end. */
inline bool CadenceSubStepIsDue(int64 Step, float Fraction, int64 EndStep, double EndFraction)
{
	return Step < EndStep || (Step == EndStep && static_cast<double>(Fraction) < EndFraction);
}

/** A fraction of a step in a byte, floored so a decoded instant never lands after its frame; clamped to [0, 1). */
inline uint8 CadenceSubStepEncodeFraction(float Fraction)
{
	return static_cast<uint8>(FMath::Clamp(FMath::FloorToInt32(Fraction * 256.0f), 0, 255));
}

inline float CadenceSubStepDecodeFraction(uint8 Encoded)
{
	return static_cast<float>(Encoded) / 256.0f;
}
