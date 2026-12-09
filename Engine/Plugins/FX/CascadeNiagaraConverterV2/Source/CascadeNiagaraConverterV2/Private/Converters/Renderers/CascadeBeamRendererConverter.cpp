// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraRibbonRendererProperties.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"

class FCascadeBeamRendererConverter : public IFXRendererConverter
{
public:
	virtual UClass* GetInputTypeDataClass() const override { return UParticleModuleTypeDataBeam2::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeBeamTypeDataConverter"); }

	virtual void Convert(UParticleModuleTypeDataBase* /*TypeDataModule*/, UParticleModuleRequired* Required, UCascadeConvEmitterContext* EmitterContext) override
	{
		using namespace CascadeConv;

		UNiagaraRibbonRendererProperties* Props = NewObject<UNiagaraRibbonRendererProperties>();
		Props->Material = Required->Material;
		Props->FacingMode = ENiagaraRibbonFacingMode::Custom;
		Props->DrawDirection = ENiagaraRibbonDrawDirection::FrontToBack;
		Props->TessellationMode = ENiagaraRibbonTessellationMode::Custom;
		Props->bScreenSpaceTessellation = false;
		EmitterContext->AddRenderer(TEXT("RibbonRenderer"), Props);

		EmitterContext->FindOrAddModuleScript(
			TEXT("BeamEmitterSetup"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_BeamEmitterSetup)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		EmitterContext->FindOrAddModuleScript(
			TEXT("InitializeParticle"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_InitializeParticle)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		EmitterContext->FindOrAddModuleScript(
			TEXT("SpawnBeam"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpawnBeam)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);
	}
};

TUniquePtr<IFXRendererConverter> CascadeConvFactories::MakeBeamRendererConverter()
{
	return MakeUnique<FCascadeBeamRendererConverter>();
}
