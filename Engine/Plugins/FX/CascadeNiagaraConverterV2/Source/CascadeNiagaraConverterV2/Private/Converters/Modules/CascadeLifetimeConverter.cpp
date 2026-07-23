// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Lifetime/ParticleModuleLifetime.h"

class FCascadeLifetimeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLifetime::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeParticleLifetimeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLifetime* Module = CastChecked<UParticleModuleLifetime>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* ParticleStateScript = Emitter->FindOrAddModuleScript(
			TEXT("ParticleState"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ParticleState), FCascadeConvScriptVersion(1, 2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UDistribution* LifetimeDistribution = Module->Lifetime.Distribution;
		if (DistributionAlwaysEqualsFloat(LifetimeDistribution, 0.0f))
		{
			// Special case: a lifetime of 0 means infinite lifetime.
			ParticleStateScript->SetParameter(TEXT("Kill Particles When Lifetime Has Elapsed"), CreateScriptInputBool(false));
			ParticleStateScript->SetParameter(TEXT("Let Infinitely Lived Particles Die When Emitter Deactivates"), CreateScriptInputBool(true));
			return;
		}

		UCascadeConvScriptContext* InitializeScript = Emitter->FindOrAddModuleScript(
			TEXT("InitializeParticle"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_InitializeParticle), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		UCascadeConvScriptInput* LifetimeInput = CreateScriptInputForDistribution(LifetimeDistribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		InitializeScript->SetParameter(TEXT("Lifetime"), LifetimeInput);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLifetimeConverter()
{
	return MakeUnique<FCascadeLifetimeConverter>();
}
