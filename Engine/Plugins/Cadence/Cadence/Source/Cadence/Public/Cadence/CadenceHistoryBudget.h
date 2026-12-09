// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// How much history Cadence keeps, sized by time: the latency it supports plus a pipeline margin, turned into ring capacities when a world engages.

#pragma once

#include "CoreTypes.h"

#define UE_API CADENCE_API

namespace UE::Cadence
{
	/** The most frames any Cadence ring may hold, the ceiling the budget clamps to; engage validates the solver's rewind history against the budget, not this. */
	inline constexpr int32 HistoryFrames = 256;

	/** The capacities one engaged world's histories take, from cadence.History.* and the frame model; latched at engage, read through UCadenceSubsystem::GetHistoryBudget. */
	struct FCadenceHistoryBudget
	{
		/** Seconds of history every ring covers: cadence.History.MaxResimDepthTime. */
		double DepthSeconds = 1.0;
		/** The physics step the world runs: the fixed dt under the sub-tick model, the async step under the variable frame. */
		double StepSeconds = 1.0 / 30.0;
		/** The frame rate the frame-keyed rings are sized for under the variable frame (cadence.History.MaxFrameRate); the step rate under the sub-tick model. */
		int32 MaxFrameRate = 240;
		/** State captures per physics step: 1 under the fixed tick, cadence.VariableFrame.CacheFractionsPerFixedStep under the variable frame. */
		int32 CaptureFractionsPerStep = 1;
		/** State captures a source keeps: the step depth times the captures per step, at most MaxStateCaptures. */
		int32 StateSlots = 31;
		/** The cap on the state captures (cadence.History.MaxStateCaptures), under the HistoryFrames ceiling: the variable frame spreads its captures to keep the depth under it, the fixed tick shortens its state history to it. */
		int32 MaxStateCaptures = 128;
		/** Seconds two committed captures keep between them under the variable frame, the depth over the state slots; 0 under the fixed tick, where every step is a capture. */
		double CaptureSpacingSeconds = 0.0;
		/** Slots of every ring keyed by the local frame: frame metas, the local player's input, Verse input records, observed input frames, wire stamps; the ceiling of the state slots too, which hold one capture per frame at most. */
		int32 FrameRecords = 241;
		/** Physics steps the depth spans: the fixed-tick state depth and the solver's rewind capture. */
		int32 StepRecords = 31;
		/** Slots of every input ring keyed by the server step: twice the step depth, so a stamp accepted at the lead and one at the lag never share a slot. */
		int32 RemoteInputRecords = 62;
		/** How far a received input stamp may lead or lag the server's step, exclusive: the step depth. */
		int64 MaxInputFrameLead = 31;

		/** The budget for a world stepping at StepSeconds, from the cvars; bVariableFrame sizes the frame-keyed rings for MaxFrameRate instead of the step rate. */
		static UE_API FCadenceHistoryBudget Compute(double StepSeconds, bool bVariableFrame);
		/** The budget for DepthSeconds of history instead of the cvar's: a client's, from the depth the server announced. */
		static UE_API FCadenceHistoryBudget Compute(double StepSeconds, bool bVariableFrame, double DepthSeconds);

		/** Seconds Records of RecordSeconds each cover. */
		static double SecondsCovered(int32 Records, double RecordSeconds)
		{
			return static_cast<double>(Records) * RecordSeconds;
		}
	};
}

#undef UE_API
