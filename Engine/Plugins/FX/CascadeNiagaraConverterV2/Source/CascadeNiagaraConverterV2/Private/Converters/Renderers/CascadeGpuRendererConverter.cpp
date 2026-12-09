// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Renderers/CascadeRendererHelpers.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraCommon.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

class FCascadeGpuRendererConverter : public IFXRendererConverter
{
public:
	virtual UClass* GetInputTypeDataClass() const override { return UParticleModuleTypeDataGpu::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeGPUTypeDataConverter"); }

	virtual void Convert(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext) override
	{
		EmitterContext->SetSimTarget(ENiagaraSimTarget::GPUComputeSim);
		CascadeConvRenderers::BuildSpriteRenderer(TypeDataModule, Required, EmitterContext);
	}
};

TUniquePtr<IFXRendererConverter> CascadeConvFactories::MakeGpuRendererConverter()
{
	return MakeUnique<FCascadeGpuRendererConverter>();
}
