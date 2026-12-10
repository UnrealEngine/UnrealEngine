// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE::ChaosMover
{
	/**
	 * Returns the mover time (FMoverTimeStep::BaseSimTimeMs) at the start of a physics step.
	 *
	 * @param SolverTimeMs	The solver's own time at the start of the step. This time is local to the machine.
	 * @param StepMs		Duration of the step itself.
	 * @param ServerFrame	The server frame the step is named by: the solver's frame plus the network physics tick offset.
	 * @param FixedStepMs	Duration of the solver's fixed step, 0 when the solver does not use one.
	 *
	 * With a fixed step, the time is computed from the server frame count multiplied by the fixed step duration, so the same
	 * frame has the same time on every machine, and a time replicated from the server compares directly with this one.
	 * Before a client knows its tick offset, its server frame is its local frame and this is its local time.
	 *
	 * A server frame always lasts one fixed step, but a step does not always cover exactly one frame. StepMs is normally equal
	 * to FixedStepMs, and the time is then simply ServerFrame * FixedStepMs. The exception is resimulation with adaptive
	 * coalescing (p.Resim.EnableAdaptiveCoalescing): a coalesced step merges several frames into one, lasts as long as all of
	 * them together, and is named by the last frame it merges. StepMs is then expected to be a multiple of FixedStepMs, but
	 * nothing here relies on that. Whatever its duration, the step ends where the frame after its server frame starts, so its
	 * start is that end minus its own duration.
	 *
	 * Without a fixed step there are no frames shared between machines, and the time is the solver's own.
	 */
	inline double GetStepBaseSimTimeMs(double SolverTimeMs, double StepMs, int32 ServerFrame, double FixedStepMs)
	{
		if (FixedStepMs > 0.0)
		{
			return (static_cast<double>(ServerFrame) + 1.0) * FixedStepMs - StepMs;
		}
		return SolverTimeMs;
	}
}
