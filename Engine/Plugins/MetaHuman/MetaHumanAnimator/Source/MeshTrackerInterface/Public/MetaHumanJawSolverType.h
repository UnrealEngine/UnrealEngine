// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * Selects which jaw/teeth global solver an Identity is trained with and which one the Performance pipeline uses at
 * solve time. The value stored on an Identity governs the runtime solve (stored-type-wins); the
 * mh.Identity.JawSolverTrainingType console variable only selects which type to train at Prepare for Performance.
 *
 * This is deliberately a plain (non-reflected) enum living in the lightweight tracker interface module, so that
 * module does not need to depend on MetaHumanCore. The numeric values are persisted in the Identity's stored solver
 * envelope, so they must never be renumbered.
 */
enum class EJawSolverType : uint8
{
	/** Pose-based neural predictive solver; the only type that also trains the preview solvers (default). */
	PoseBased = 0,
	/** Direct jaw predictor solver; no preview solvers trained. */
	DirectPredictor = 1,
};
