// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"

/** Server: the slack one stream of a source's input arrives with (an action's re-sent window, or its events), in physics steps against the newest frame the source's input was applied at (0 = for the first frame not applied yet, negative = for one already applied). FCadenceTickOffsetBuffer is sized from it. */
struct FCadenceInputArrivalSlack
{
	/** LastAppliedFrame while no input was applied yet: an arrival is noted, with nothing to measure it against. */
	static constexpr uint64 NoFrame = TNumericLimits<uint64>::Max();

	/** An entry of a re-sent window arrived for Frame. A sample as that frame's first arrival, which is one ahead of every frame that arrived before it, and only while it carries input: the idle frames in the window a client sends when its input resumes were never due. */
	CADENCE_API void NoteWindowEntry(uint64 Frame, bool bActive, uint64 LastAppliedFrame);

	/** The newest entry of a window arrived for Frame, the frame the client sent the window from. A sample each time it arrives, idle or not, unless a newer frame arrived before it: several client frames can share a physics step. */
	CADENCE_API void NoteWindowHead(uint64 Frame, uint64 LastAppliedFrame);

	/** An input event that is sent until it arrived once arrived for Frame: always a sample. */
	CADENCE_API void NoteEvent(uint64 Frame, uint64 LastAppliedFrame);

	/** An input event arrived for an instant of Frame the server had not reached, though it had applied the step: a sample of 0, in time with no whole step spare. */
	CADENCE_API void NoteEventInAppliedStep(uint64 Frame);

	/** The least slack sampled since the last call; false when there was none. */
	CADENCE_API bool Consume(int32& OutSlackSteps);

private:
	void Sample(uint64 Frame, uint64 LastAppliedFrame);

	/** The newest frame anything arrived for (NoFrame = none). It only rises, by design: a window's frame that first arrives behind it (packets out of order past a window's re-sends, a client clock set back) is not sampled until the stamps reach it again, which the lead the server accepts bounds. That misses samples and never reads a re-send as late input. */
	uint64 NewestArrivedFrame = NoFrame;
	TOptional<int32> PendingSlack;
};

/** One connection's tick offset buffer in milliseconds, sized from how early its input reaches the server (cadence.TickOffset.DynamicBuffer): a late arrival adds part of a physics step, a step every arrival had to spare for a while is given back, and the tick offset handshakes round it up to whole steps. */
struct FCadenceTickOffsetBuffer
{
	struct FSettings
	{
		/** The physics step the handshakes round the buffer up to. */
		float StepSeconds = 0.0f;
		/** The floor and the ceiling in milliseconds. */
		float MinMs = 0.0f;
		float MaxMs = 0.0f;
		/** The buffer the connection had before it was sized. Below it every late arrival grows the buffer back, so the sizing is never worse than none; from it up only one the ceiling could have saved does. */
		float StaticMs = 0.0f;
		/** Steps a server frame with a late arrival adds, so it takes several of them to grow a whole step. */
		float GrowSteps = 0.2f;
		/** Seconds in which every arrival had a step of slack or more before the buffer gives a step back; what a late arrival added is forgiven at a step per this long. */
		float ShrinkSeconds = 30.0f;
	};

	/** One server frame: SlackSteps is the least slack of the input that arrived for the connection this frame (0 = just in time, negative = late by that many steps), unset when none arrived. Returns the change in whole steps. */
	CADENCE_API int32 Update(TOptional<int32> SlackSteps, float DeltaSeconds, const FSettings& Settings);

	/** Another system sizes the buffer: take its value and start measuring afresh, so this one continues from there when that system leaves. */
	CADENCE_API void Follow(float InBufferMs);

	/** Back to unset: the next update starts at the ceiling. */
	CADENCE_API void Reset();

	/** The buffer in milliseconds; the ceiling until the first update. */
	float GetMilliseconds(const FSettings& Settings) const
	{
		return (BufferMs < 0.0f) ? FMath::Max(Settings.MaxMs, 0.0f) : BufferMs;
	}

	/** The buffer in whole steps, as the handshakes round it. */
	int32 GetSteps(const FSettings& Settings) const
	{
		return StepsFor(GetMilliseconds(Settings), Settings.StepSeconds);
	}

	/** The steps of slack every recent arrival had at the current whole steps; the buffer gives a step back once this reaches one. */
	float GetSpareSteps() const
	{
		return SpareSteps;
	}

	/** The steps a buffer of InBufferMs is at a step of StepSeconds, as the tick offset handshakes round it: up. */
	CADENCE_API static int32 StepsFor(float InBufferMs, float StepSeconds);

private:
	/** Negative until the first update. */
	float BufferMs = -1.0f;
	float SpareSteps = 0.0f;
	/** Since the last arrival, so the time an idle player sends nothing counts for nothing. */
	float SecondsSinceArrival = 0.0f;
};
