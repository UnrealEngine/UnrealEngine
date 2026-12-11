// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Cadence/CadenceInputSubsystem.h"

/** Sub-step input (cadence.VariableFrame.SubStepInput): pure rules for when within its step an entry's input happened. */

/** cadence.VariableFrame.SubStepInput: whether sub-step input is on; the server's value in place of the cvar while a client world of this process follows a server's config. */
CADENCE_API bool CadenceIsSubStepInputEnabled();

/** The cvar alone, whatever a client world follows: a world follows a server whose switch differs from this. */
CADENCE_API bool CadenceIsSubStepInputCVarOn();

/** A client world that engages under a config naming another value than its cvar has the process read the server's until it disengages; one process follows one server, as it latches one stamp precision. */
CADENCE_API void CadenceFollowServerSubStepInput(bool bServerValue);
CADENCE_API void CadenceStopFollowingServerSubStepInput();

/** The part the wire brought for the client frame at Fraction, which has no events, or null: the frame's own part takes its place, so the step holds the frame once. */
inline FCadenceInputEntry::FSubStepPart* CadenceSubStepFindWirePart(FCadenceInputEntry& Merged, float Fraction)
{
	return Merged.SubStepParts.FindByPredicate([Fraction](const FCadenceInputEntry::FSubStepPart& Part) { return Part.Events == ETriggerEvent::None && Part.Fraction == Fraction; });
}

/** Folds a frame at Fraction of its step into the merged entry: a level its last change, a cumulative action a part. */
inline void CadenceSubStepAddFrame(FCadenceInputEntry& Merged, const FCadenceInputEntry* PreviousFrame, const FCadenceInputEntry& Frame, float Fraction, bool bCumulative)
{
	if (bCumulative)
	{
		if (Frame.Value.IsNonZero())
		{
			if (FCadenceInputEntry::FSubStepPart* WirePart = CadenceSubStepFindWirePart(Merged, Fraction))
			{
				*WirePart = { Fraction, Frame.Value.Get<FVector>(), Frame.TriggerEventMask, Frame.ElapsedProcessedTime, Frame.ElapsedTriggeredTime };
			}
			/** Past the wire's cap, a frame's amount joins the last part: still applied, only a little early. */
			else if (Merged.SubStepParts.Num() >= UE::Cadence::MaxSubStepPartsPerEntry)
			{
				Merged.SubStepParts.Last().Value += Frame.Value.Get<FVector>();
				Merged.SubStepParts.Last().Events |= Frame.TriggerEventMask;
				Merged.SubStepParts.Last().ElapsedProcessedTime = Frame.ElapsedProcessedTime;
				Merged.SubStepParts.Last().ElapsedTriggeredTime = Frame.ElapsedTriggeredTime;
			}
			else
			{
				Merged.SubStepParts.Add({ Fraction, Frame.Value.Get<FVector>(), Frame.TriggerEventMask, Frame.ElapsedProcessedTime, Frame.ElapsedTriggeredTime });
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
