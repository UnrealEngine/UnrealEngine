// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/VectorField/ParticleModuleVectorFieldLocal.h"
#include "Particles/VectorField/ParticleModuleVectorFieldScaleOverLife.h"

// VF Scale/Life is applied inline by CascadeVectorFieldLocalConverter, which multiplies the field intensity by this
// over-life curve as it reads it (avoids an update-stack ordering dependency). This converter only reports the cases
// where the curve has no effect, so the module doesn't look silently dropped.
class FCascadeVectorFieldScaleOverLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVectorFieldScaleOverLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeVectorFieldScaleOverLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Cascade only scales vector fields on GPU emitters; a CPU emitter ignores the module, so match that.
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (!bGpuEmitter)
		{
			Emitter->Log(TEXT("VF Scale/Life is GPU-only in Cascade; ignored on this CPU emitter."), ENiagaraMessageSeverity::Info, true);
			return;
		}

		if (Args.FindEnabledModule(UParticleModuleVectorFieldLocal::StaticClass()) == nullptr)
		{
			Emitter->Log(TEXT("VF Scale/Life has no vector field module to scale; nothing to convert."), ENiagaraMessageSeverity::Info, true);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeVectorFieldScaleOverLifeConverter()
{
	return MakeUnique<FCascadeVectorFieldScaleOverLifeConverter>();
}
