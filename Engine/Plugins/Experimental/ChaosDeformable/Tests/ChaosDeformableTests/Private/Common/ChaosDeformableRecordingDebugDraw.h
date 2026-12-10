// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Common/ChaosDeformableDebugDrawRecorder.h"

#if CHAOS_DEBUG_DRAW
#include "Common/ChaosDeformableSolverTestFixture.h"
#include "Chaos/Framework/PhysicsSolverBase.h"

namespace ChaosDeformableTests
{
	/** Runs the solver debug draw with only the given mode enabled and returns what it drew. */
	inline FRecordingDebugDraw RecordDebugDraw(FDeformableSolverTestScene& Scene, EDeformableDebugDraw Mode, const FUnifiedDeformableDebugDrawParams& Params = FUnifiedDeformableDebugDrawParams())
	{
		return RecordSolverDebugDraw(Scene.GameThreadAccess(), Mode, Params);
	}

	/** What a deformable's particles and the solver debug draw looked like right before the solver step, and the particles after it. */
	struct FDebugDrawStepRecord
	{
		FRecordingDebugDraw Draw;
		TArray<Chaos::Softs::FSolverVec3> PositionsBeforeUpdate;
		TArray<Chaos::Softs::FSolverVec3> PositionsBeforeStep;
		TArray<Chaos::Softs::FSolverVec3> VelocitiesBeforeStep;
		TArray<Chaos::Softs::FSolverVec3> PositionsAfterStep;
		TArray<Chaos::Softs::FSolverVec3> VelocitiesAfterStep;
	};

	/**
	 * Simulates one frame and records the debug draw from the solver pre-solve event: after the reference frame update and
	 * pre-simulation transforms, before the time step, so the draw sees the same state the step starts from.
	 */
	inline FDebugDrawStepRecord RecordDebugDrawBeforeStep(FDeformableSolverTestScene& Scene, const Chaos::FDeformableSimulationBase& Deformable, EDeformableDebugDraw Mode, const FUnifiedDeformableDebugDrawParams& Params = FUnifiedDeformableDebugDrawParams())
	{
		FDebugDrawStepRecord Record;
		Record.PositionsBeforeUpdate = CopyPositions(Deformable.GetParticlePositions());
		const FDelegateHandle Handle = Scene.GetSolver().AddPreAdvanceCallback(FSolverPreAdvance::FDelegate::CreateLambda(
			[&Scene, &Deformable, &Record, Mode, &Params](Chaos::FReal)
			{
				Record.PositionsBeforeStep = CopyPositions(Deformable.GetParticlePositions());
				Record.VelocitiesBeforeStep = CopyPositions(Deformable.GetParticleVelocities());
				Scene.GameThreadAccess().DebugDraw(MakeDebugDrawModes(Mode), Chaos::FDebugDrawHandle(Record.Draw), Params);
			}));
		Scene.Simulate(1);
		Scene.GetSolver().RemovePreAdvanceCallback(Handle);
		Record.PositionsAfterStep = CopyPositions(Deformable.GetParticlePositions());
		Record.VelocitiesAfterStep = CopyPositions(Deformable.GetParticleVelocities());
		return Record;
	}
}
#endif // CHAOS_DEBUG_DRAW
