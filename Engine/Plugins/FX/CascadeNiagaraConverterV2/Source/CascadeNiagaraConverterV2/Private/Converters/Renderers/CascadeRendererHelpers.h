// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UParticleModuleRequired;
class UCascadeConvEmitterContext;

namespace CascadeConvRenderers
{
	/** Build a Niagara sprite renderer from the Cascade required module and add it to the emitter. */
	void BuildSpriteRenderer(UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext);
}
