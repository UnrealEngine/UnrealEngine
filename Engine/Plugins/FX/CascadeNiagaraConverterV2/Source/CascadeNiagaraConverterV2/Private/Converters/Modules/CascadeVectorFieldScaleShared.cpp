// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/Modules/CascadeVectorFieldScaleShared.h"

#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

namespace CascadeConvVectorFieldScale
{
	const TCHAR* const AttributeName = TEXT("Particles.VectorFieldScale");

	void EnsureVectorFieldScaleBase(UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;

		if (Emitter->NextModuleInstanceIndex(TEXT("VectorFieldScaleBase")) == 0)
		{
			Emitter->SetParameterDirectly(AttributeName, CreateScriptInputFloat(1.0f), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		}
	}
}
