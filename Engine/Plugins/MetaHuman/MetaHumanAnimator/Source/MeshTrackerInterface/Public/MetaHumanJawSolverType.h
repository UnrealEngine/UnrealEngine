// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/**
 * Identifies the kind of jaw/teeth global solver stored in an Identity's solver envelope.
 *
 * The Performance pipeline always uses the direct jaw predictor, so DirectPredictor is the only value that is ever
 * written. The enum remains only so that the persisted envelope byte keeps its meaning; a stored model that does not
 * carry a DirectPredictor envelope was produced by the removed pose-based predictive solver and must be re-trained
 * by running Prepare for Performance again.
 *
 * This is deliberately a plain (non-reflected) enum living in the lightweight tracker interface module, so that
 * module does not need to depend on MetaHumanCore. The numeric values are persisted, so they must never be renumbered.
 */
enum class EJawSolverType : uint8
{
	/** Direct jaw predictor solver. */
	DirectPredictor = 1,
};
