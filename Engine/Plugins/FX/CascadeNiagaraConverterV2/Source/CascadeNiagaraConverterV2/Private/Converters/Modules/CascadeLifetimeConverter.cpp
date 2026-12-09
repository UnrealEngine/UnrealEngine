// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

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
		// The emitter properties converter sets a one-trail ribbon's lifetime, from the first Lifetime module even when it's disabled.
		if (Utils::SharesCascadeTrailLifetimeAndSize(Args.TypeDataModule))
		{
			return;
		}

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
			const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
			Utils::MakeParticlesImmortal(Emitter, ParticleStateScript, bKillOnDeactivate, bGpuEmitter);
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
