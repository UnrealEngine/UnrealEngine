// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Velocity/ParticleModuleVelocityOverLifetime.h"

class FCascadeVelocityByLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVelocityOverLifetime::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeVelocityByLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleVelocityOverLifetime* Module = CastChecked<UParticleModuleVelocityOverLifetime>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UCascadeConvScriptInput* VelInput = CreateScriptInputForDistribution(Module->VelOverLife.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge);

		if (Module->bApplyOwnerScale)
		{
			UCascadeConvScriptContext* MulScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			MulScript->SetParameter(TEXT("A"), VelInput);
			MulScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Scale"), ECascadeConvScriptInputType::Vec3));
			VelInput = CreateScriptInputDynamic(MulScript, ECascadeConvScriptInputType::Vec3);
		}

		if (Module->Absolute)
		{
			Emitter->SetParameterDirectly(TEXT("Particles.Velocity"), VelInput, ECascadeConvScriptExecutionCategory::ParticleUpdate);
		}
		else
		{
			UCascadeConvScriptContext* ScaleVelocityScript = Emitter->FindOrAddModuleScript(
				TEXT("ScaleVelocity"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleVelocity)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			ScaleVelocityScript->SetParameter(TEXT("Velocity Scale"), VelInput);
			ScaleVelocityScript->SetParameter(TEXT("Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, Module->bInWorldSpace ? TEXT("World") : TEXT("Local")));
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeVelocityByLifeConverter()
{
	return MakeUnique<FCascadeVelocityByLifeConverter>();
}
