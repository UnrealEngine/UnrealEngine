// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceTickOffsetBuffer.h"

namespace UE::Cadence::Private::TickOffsetBuffer
{
	/** The longest gap between two arrivals that still counts as time in which input arrived. */
	static constexpr float MaxArrivalGapSeconds = 0.25f;

	/** How far inside its current step the buffer rests while no step is spare, as a part of a step: clear of the float error at the step's boundary. */
	static constexpr float RestMarginSteps = 0.05f;
}

void FCadenceInputArrivalSlack::NoteWindowEntry(uint64 Frame, bool bActive, uint64 LastAppliedFrame)
{
	/** At or behind the newest arrived frame a first arrival cannot be told from a re-send, which would read as late: neither is sampled. */
	if (NewestArrivedFrame != NoFrame && Frame <= NewestArrivedFrame)
	{
		return;
	}
	NewestArrivedFrame = Frame;
	if (bActive)
	{
		Sample(Frame, LastAppliedFrame);
	}
}

void FCadenceInputArrivalSlack::NoteWindowHead(uint64 Frame, uint64 LastAppliedFrame)
{
	/** An older head is a batch that arrived out of order, whose input a later one already delivered. */
	if (NewestArrivedFrame == Frame)
	{
		Sample(Frame, LastAppliedFrame);
	}
}

void FCadenceInputArrivalSlack::NoteEvent(uint64 Frame, uint64 LastAppliedFrame)
{
	NewestArrivedFrame = (NewestArrivedFrame == NoFrame) ? Frame : FMath::Max(NewestArrivedFrame, Frame);
	Sample(Frame, LastAppliedFrame);
}

void FCadenceInputArrivalSlack::NoteEventInAppliedStep(uint64 Frame)
{
	NewestArrivedFrame = (NewestArrivedFrame == NoFrame) ? Frame : FMath::Max(NewestArrivedFrame, Frame);
	PendingSlack = PendingSlack.IsSet() ? FMath::Min(PendingSlack.GetValue(), 0) : 0;
}

bool FCadenceInputArrivalSlack::Consume(int32& OutSlackSteps)
{
	if (!PendingSlack.IsSet())
	{
		return false;
	}
	OutSlackSteps = PendingSlack.GetValue();
	PendingSlack.Reset();
	return true;
}

void FCadenceInputArrivalSlack::Sample(uint64 Frame, uint64 LastAppliedFrame)
{
	if (LastAppliedFrame == NoFrame)
	{
		return;
	}
	/** Widened so a stamp at either bound cannot overflow. */
	const int64 WideSlack = static_cast<int64>(Frame) - static_cast<int64>(LastAppliedFrame) - 1;
	const int32 Slack = static_cast<int32>(FMath::Clamp<int64>(WideSlack, MIN_int32, MAX_int32));
	PendingSlack = PendingSlack.IsSet() ? FMath::Min(PendingSlack.GetValue(), Slack) : Slack;
}

int32 FCadenceTickOffsetBuffer::Update(TOptional<int32> SlackSteps, float DeltaSeconds, const FSettings& Settings)
{
	using namespace UE::Cadence::Private::TickOffsetBuffer;
	const float MaxMs = FMath::Max(Settings.MaxMs, 0.0f);
	const float MinMs = FMath::Clamp(Settings.MinMs, 0.0f, MaxMs);
	const int32 StepsBefore = GetSteps(Settings);
	BufferMs = FMath::Clamp(GetMilliseconds(Settings), MinMs, MaxMs);
	SecondsSinceArrival += DeltaSeconds;

	const float StepMs = Settings.StepSeconds * 1000.0f;
	if (SlackSteps.IsSet() && StepMs > 0.0f)
	{
		const float ArrivalSeconds = FMath::Min(SecondsSinceArrival, MaxArrivalGapSeconds);
		SecondsSinceArrival = 0.0f;
		if (SlackSteps.GetValue() < 0)
		{
			/** Late input always stops the shrinking. Below the static buffer it always grows the buffer back; from there up only if the ceiling could have saved it: a hitch's arrivals, or those of a client the tick offset has not moved yet, say nothing about its size. */
			SpareSteps = FMath::Min(SpareSteps, -1.0f);
			const int32 Steps = StepsFor(BufferMs, Settings.StepSeconds);
			const int64 LateSteps = -static_cast<int64>(SlackSteps.GetValue());
			const int64 HeadroomSteps = static_cast<int64>(StepsFor(MaxMs, Settings.StepSeconds)) - static_cast<int64>(Steps);
			if (Steps < StepsFor(Settings.StaticMs, Settings.StepSeconds) || LateSteps <= HeadroomSteps)
			{
				BufferMs = FMath::Min(BufferMs + FMath::Max(Settings.GrowSteps, 0.0f) * StepMs, MaxMs);
			}
		}
		else
		{
			const float RecoveredSteps = (Settings.ShrinkSeconds > 0.0f) ? ArrivalSeconds / Settings.ShrinkSeconds : 1.0f;
			SpareSteps = FMath::Min(static_cast<float>(SlackSteps.GetValue()), SpareSteps + RecoveredSteps);

			/** What late arrivals added is forgiven down to where the buffer rests, just inside its current step: from there it takes several of them to grow one. */
			const float RestSteps = static_cast<float>(StepsFor(BufferMs, Settings.StepSeconds) - 1) + RestMarginSteps;
			BufferMs = FMath::Max(BufferMs - RecoveredSteps * StepMs, FMath::Min(FMath::Max(RestSteps * StepMs, MinMs), BufferMs));

			/** A spare step is given back whole, to where the buffer rests in the step below: just under the boundary one late arrival would take it straight back. */
			const float LowerRestMs = FMath::Max((RestSteps - 1.0f) * StepMs, MinMs);
			if (SpareSteps >= 1.0f && LowerRestMs < BufferMs)
			{
				BufferMs = LowerRestMs;
			}
		}
	}

	/** Every arrival's slack moves with the buffer's whole steps, so what was spare moves with them. */
	const int32 StepsChanged = GetSteps(Settings) - StepsBefore;
	SpareSteps = FMath::Max(SpareSteps + static_cast<float>(StepsChanged), -1.0f);
	return StepsChanged;
}

void FCadenceTickOffsetBuffer::Follow(float InBufferMs)
{
	BufferMs = FMath::Max(InBufferMs, 0.0f);
	SpareSteps = 0.0f;
	SecondsSinceArrival = 0.0f;
}

void FCadenceTickOffsetBuffer::Reset()
{
	*this = FCadenceTickOffsetBuffer();
}

int32 FCadenceTickOffsetBuffer::StepsFor(float InBufferMs, float StepSeconds)
{
	return (StepSeconds > 0.0f) ? FMath::Max(FMath::CeilToInt((InBufferMs * 0.001f) / StepSeconds), 0) : 0;
}
