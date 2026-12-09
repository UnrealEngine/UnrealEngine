// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Acceleration/ParticleModuleAccelerationOverLifetime.h"

class FCascadeAccelerationOverLifetimeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAccelerationOverLifetime::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeAccelerationOverLifetimeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAccelerationOverLifetime* Module = CastChecked<UParticleModuleAccelerationOverLifetime>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Distinct key from CascadeAccelerationConverter's "Acceleration" — Cascade treats base Acceleration and
		// AccelerationOverLifetime as independent additive forces, so they must not collapse onto one shared script.
		UCascadeConvScriptContext* AccelScript = Emitter->FindOrAddModuleScript(
			TEXT("AccelerationOverLifetime"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AccelerationForce), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
		AccelScript->SetParameter(TEXT("Acceleration"), CreateScriptInputForDistribution(Module->AccelOverLife.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));

		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAccelerationOverLifetimeConverter()
{
	return MakeUnique<FCascadeAccelerationOverLifetimeConverter>();
}
