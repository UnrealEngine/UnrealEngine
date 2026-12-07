// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/MathFwd.h"

struct FParticleEmitterInstance;

/** Engine internal access to Cascade internals for tests and tools, kept off the public API. */
struct FCascadeInternalUtils
{
	/**
	 * Reads back a GPU emitter's live particles from its last simulation: positions in simulation space with the relative time in W, and
	 * velocities. Blocks on the GPU. Returns false for an emitter that isn't simulated on the GPU or whose particles can't be read back.
	 */
	CASCADERUNTIME_API static bool ReadbackGPUParticles(const FParticleEmitterInstance& Instance, TArray<FVector4>& OutPositions, TArray<FVector3f>& OutVelocities);
};
