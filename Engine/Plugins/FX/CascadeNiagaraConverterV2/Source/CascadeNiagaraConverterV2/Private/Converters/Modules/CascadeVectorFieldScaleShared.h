// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UCascadeConvEmitterContext;

namespace CascadeConvVectorFieldScale
{
	// Particle attribute carrying the per-particle vector field spawn scale (Vector Field Scale modules compose into it).
	// Apply Vector Field multiplies its intensity by this. Defaults to 1.0.
	extern const TCHAR* const AttributeName;

	/** Add a one-time spawn initialization of Particles.VectorFieldScale to 1.0 so the scale modules compose onto a
	 *  known base. Idempotent. */
	void EnsureVectorFieldScaleBase(UCascadeConvEmitterContext* Emitter);
}
