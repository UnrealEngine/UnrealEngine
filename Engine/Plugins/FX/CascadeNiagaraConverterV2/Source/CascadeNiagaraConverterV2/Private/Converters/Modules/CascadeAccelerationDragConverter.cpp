// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Acceleration/ParticleModuleAccelerationDrag.h"

class FCascadeAccelerationDragConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAccelerationDrag::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeAccelerationDragConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAccelerationDrag* Module = CastChecked<UParticleModuleAccelerationDrag>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* DragScript = Emitter->FindOrAddModuleScript(
			TEXT("Drag"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_Drag), FCascadeConvScriptVersion(1, 1)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
		DragScript->SetParameter(TEXT("Drag"), CreateScriptInputForDistribution(Module->DragCoefficientRaw.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));

		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAccelerationDragConverter()
{
	return MakeUnique<FCascadeAccelerationDragConverter>();
}
