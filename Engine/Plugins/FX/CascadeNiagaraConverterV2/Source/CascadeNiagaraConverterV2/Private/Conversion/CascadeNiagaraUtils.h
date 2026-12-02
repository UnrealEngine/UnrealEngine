// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Core/CascadeNiagaraConversionTypes.h"

class UCascadeConvEmitterContext;
class UCascadeConvScriptInput;
class UParticleModuleRequired;
struct FNiagaraEmitterScalabilityOverrides;

namespace CascadeConv::Utils
{
	/** Adds per-quality-level spawn count overrides matching Cascade's QualityLevelSpawnRateScale; returns the number added. */
	int32 AddQualityLevelSpawnCountScale(FNiagaraEmitterScalabilityOverrides& Overrides, float QualityLevelSpawnRateScale);

	/** fx.QualityLevelSpawnRateScaleReferenceLevel at conversion time; the value is baked into the overrides. */
	int32 GetQualityLevelSpawnRateScaleReferenceLevel();

	/** True unless the running conversion chose to ignore the owner scale. */
	bool EmulatesCascadeOwnerScale();

	/**
	 * Cascade multiplies drawn sprite sizes, world-space mesh scales and ribbon widths by the owner scale. Binds each
	 * renderer to an attribute holding that product, written at the end of particle spawn, update and every event handler.
	 * Call once the emitter's renderers and event handlers are all added.
	 */
	void ApplyCascadeOwnerScaleToRenderers(UCascadeConvEmitterContext* Emitter, const UParticleModuleRequired* Required);

	/** Vector transforms between local and simulation space; without the owner scale when emulating Cascade. */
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
