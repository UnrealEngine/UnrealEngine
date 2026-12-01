// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/CascadeNiagaraConversionTypes.h"

class UCascadeConvScriptInput;
class UParticleModuleRequired;
struct FNiagaraEmitterScalabilityOverrides;

namespace CascadeConv::Utils
{
	/** Adds per-quality-level spawn count overrides matching Cascade's QualityLevelSpawnRateScale; returns the number added. */
	int32 AddQualityLevelSpawnCountScale(FNiagaraEmitterScalabilityOverrides& Overrides, float QualityLevelSpawnRateScale);

	/** fx.QualityLevelSpawnRateScaleReferenceLevel at conversion time; the value is baked into the overrides. */
	int32 GetQualityLevelSpawnRateScaleReferenceLevel();

	UCascadeConvScriptInput* TransformLocalToSimulation(UCascadeConvScriptInput* Input);
	UCascadeConvScriptInput* TransformSimulationToLocal(UCascadeConvScriptInput* Input);

	/** True when the Required module's EmitterRotation is not identity. */
	bool HasEmitterRotation(const UParticleModuleRequired* Required);

	/**
	 * Rotate an emitter-frame vector into the component frame by the Required module's EmitterRotation, matching
	 * Cascade's EmitterToSimulation.TransformVector. Returns Input unchanged when there is no emitter rotation.
	 */
	UCascadeConvScriptInput* RotateByEmitterRotation(UCascadeConvScriptInput* Input, const UParticleModuleRequired* Required);
}
