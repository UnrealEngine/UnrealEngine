// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleModuleRequired.h"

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
			// Cascade adds stacked Lifetime modules, so a zero one beside another adds nothing.
			const bool bOtherLifetime = Args.AllModules.ContainsByPredicate([Module](const UParticleModule* Other)
			{
				const UParticleModuleLifetime* OtherLifetime = Cast<UParticleModuleLifetime>(Other);
				return OtherLifetime != nullptr && OtherLifetime != Module && OtherLifetime->bEnabled && !DistributionAlwaysEqualsFloat(OtherLifetime->Lifetime.Distribution, 0.0f);
			});
			if (bOtherLifetime)
			{
				return;
			}

			// A Cascade lifetime of 0 means immortal: the particles outlive the emitter's loops, and only a component
			// deactivation kills them when bKillOnDeactivate is set (the system's Inactive Response becomes Kill).
			const bool bKillOnDeactivate = Args.RequiredModule != nullptr && Args.RequiredModule->bKillOnDeactivate && Args.RequiredModule->EmitterLoops == 0;
			ParticleStateScript->SetParameter(TEXT("Kill Particles When Lifetime Has Elapsed"), CreateScriptInputBool(false));
			ParticleStateScript->SetParameter(TEXT("Let Infinitely Lived Particles Die When Emitter Deactivates"), CreateScriptInputBool(bKillOnDeactivate));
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
