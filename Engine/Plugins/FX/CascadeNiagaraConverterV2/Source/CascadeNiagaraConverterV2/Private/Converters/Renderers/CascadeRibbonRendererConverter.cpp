// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraRibbonRendererProperties.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/TypeData/ParticleModuleTypeDataRibbon.h"

class FCascadeRibbonRendererConverter : public IFXRendererConverter
{
public:
	virtual UClass* GetInputTypeDataClass() const override { return UParticleModuleTypeDataRibbon::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeRibbonTypeDataConverter"); }

	virtual void Convert(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext) override
	{
		UParticleModuleTypeDataRibbon* Ribbon = CastChecked<UParticleModuleTypeDataRibbon>(TypeDataModule);
		UNiagaraRibbonRendererProperties* Props = NewObject<UNiagaraRibbonRendererProperties>();

		Props->Material = Required->Material;
		Props->FacingMode = ENiagaraRibbonFacingMode::Custom;
		Props->DrawDirection = ENiagaraRibbonDrawDirection::FrontToBack;
		Props->TessellationMode = ENiagaraRibbonTessellationMode::Custom;

		const float TangentTessellationScalar = Ribbon->TangentTessellationScalar;
		Props->TessellationAngle = TangentTessellationScalar != 0.0f ? 180.0f / TangentTessellationScalar : 0.0f;
		Props->bScreenSpaceTessellation = false;

		EmitterContext->AddRenderer(TEXT("RibbonRenderer"), Props);
	}
};

TUniquePtr<IFXRendererConverter> CascadeConvFactories::MakeRibbonRendererConverter()
{
	return MakeUnique<FCascadeRibbonRendererConverter>();
}
