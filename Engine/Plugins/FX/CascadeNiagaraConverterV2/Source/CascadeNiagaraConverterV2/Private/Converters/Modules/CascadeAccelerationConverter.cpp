// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Acceleration/ParticleModuleAcceleration.h"

class FCascadeAccelerationConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAcceleration::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeAccelerationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAcceleration* Module = CastChecked<UParticleModuleAcceleration>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* AccelScript = Emitter->FindOrAddModuleScript(
			TEXT("Acceleration"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AccelerationForce)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		if (Module->bApplyOwnerScale)
		{
			AccelScript->Log(TEXT("Skipped converting b_apply_owner_scale of cascade acceleration module; niagara equivalent module does not support this mode!"), ENiagaraMessageSeverity::Warning);
		}

		UCascadeConvScriptInput* AccelInput = CreateScriptInputForDistribution(Module->Acceleration.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);

		Emitter->SetParameterDirectly(TEXT("Particles.Acceleration"), AccelInput, ECascadeConvScriptExecutionCategory::ParticleSpawn);
		AccelScript->SetParameter(TEXT("Acceleration"), CreateScriptInputLinkedParameter(TEXT("Particles.Acceleration"), ECascadeConvScriptInputType::Vec3));

		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAccelerationConverter()
{
	return MakeUnique<FCascadeAccelerationConverter>();
}
