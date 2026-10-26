// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/CascadeNiagaraConversionTypes.h"

class UCascadeConvScriptInput;
class UParticleModuleRequired;

namespace CascadeConv::Utils
{
	UCascadeConvScriptInput* TransformLocalToSimulation(UCascadeConvScriptInput* Input);

	/** True when the Required module's EmitterRotation is not identity. */
	bool HasEmitterRotation(const UParticleModuleRequired* Required);

	/**
	 * Rotate an emitter-frame vector into the component frame by the Required module's EmitterRotation, matching
	 * Cascade's EmitterToSimulation.TransformVector. Returns Input unchanged when there is no emitter rotation.
	 */
	UCascadeConvScriptInput* RotateByEmitterRotation(UCascadeConvScriptInput* Input, const UParticleModuleRequired* Required);
}
