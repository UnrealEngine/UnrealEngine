// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace Chaos { class FPBDRigidsSolver; }

/** The solver's per-frame step allowance under p.AsyncPhysicsBlockMode 2 and the delta the predicted handlers integrate under it: what the variable frame's stamps, input spans and handler steps stop at. */
namespace UE::Cadence::Pacing
{
	/** The steps the solver dispatches in a frame under p.AsyncPhysicsBlockMode 2: MaxStepsPerFrame less the advance tasks in flight, never below 0. */
	CADENCE_API int32 DispatchStepCapFor(int32 MaxStepsPerFrame, int32 PendingStepTasks);

	/** The steps the frame asks the solver for, rounded in the solver's own single precision (its accumulator and step are floats), so a step boundary falls the same way on both sides; 0 without a fixed step. */
	CADENCE_API int32 RequestedSteps(double CarrySeconds, double FrameDelta, double StepSeconds);

	/** The delta the predicted handlers integrate under a dispatch cap: FrameDelta less the steps the frame asks for past StepCap, never below 0; FrameDelta itself under no cap (INDEX_NONE). */
	CADENCE_API double ForwardDeltaUnderCap(double FrameDelta, double CarrySeconds, double StepSeconds, int32 StepCap);

	/** Where the frame ends, in steps past the step its carry belongs to: the start's fraction plus the capped delta, so a frame whose steps were all dropped ends where it started rather than at the accumulator's wrapped fraction; 0 without a fixed step. */
	CADENCE_API double CappedEndPosition(double CarrySeconds, double FrameDelta, double StepSeconds, int32 StepCap);

	/** ReadPendingStepTasks' state: the two counters' offset measured on a frame with nothing in flight (INDEX_NONE until then), the count last read outside a resimulation, which stands in while one rewinds the completed count, the dispatched count that read saw, and the highest completed count seen, below which the solver is resimulating. */
	/** The solver's advance tasks in flight: steps dispatched less steps completed, with the two counters' offset calibrated on a frame that has nothing pending; the cap less one in flight before that frame, the conservative side. A completed count below the highest seen, or a count past MaxStepsPerFrame, is a resimulation's rewind, so the last count read outside one stands, plus what was dispatched since. */
	/** The solver's cap this frame: DispatchStepCapFor with the solver's own count of advance tasks in flight under p.AsyncPhysicsBlockMode 2, INDEX_NONE under the blocking modes, which run every step; no solver counts nothing in flight. */
	CADENCE_API int32 ReadDispatchStepCap(Chaos::FPBDRigidsSolver* Solver);
}
