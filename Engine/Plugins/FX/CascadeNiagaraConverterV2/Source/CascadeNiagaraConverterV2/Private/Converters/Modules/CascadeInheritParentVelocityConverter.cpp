// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Velocity/ParticleModuleVelocityInheritParent.h"

class FCascadeInheritParentVelocityConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVelocityInheritParent::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeInheritParentVelocityConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleVelocityInheritParent* Module = CastChecked<UParticleModuleVelocityInheritParent>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// AddModuleScript (not FindOrAdd) so stacked Inherit Parent Velocity modules each add and compose.
		UCascadeConvScriptContext* InheritVelScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_InheritParentVelocity), FCascadeConvScriptVersion(1, 3)));
		Emitter->AddModuleScript(TEXT("InheritVelocity"), InheritVelScript, ECascadeConvScriptExecutionCategory::ParticleSpawn);

		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		FDistributionConversionOptions Options;
		Options.CustomIndexer = CreateScriptInputLinkedParameter(TEXT("Emitter.LoopedAge"), ECascadeConvScriptInputType::Float);
		UCascadeConvScriptInput* ScaleVelInput = CreateScriptInputForDistribution(Module->Scale.Distribution, Options);

		if (Module->bApplyOwnerScale)
		{
			UCascadeConvScriptContext* MulScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			MulScript->SetParameter(TEXT("A"), ScaleVelInput);
			MulScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Scale"), ECascadeConvScriptInputType::Vec3));
			ScaleVelInput = CreateScriptInputDynamic(MulScript, ECascadeConvScriptInputType::Vec3);
		}

		InheritVelScript->SetParameter(TEXT("Inherited Velocity Amount Scale"), ScaleVelInput);
		InheritVelScript->SetParameter(TEXT("Inherited Velocity Speed Limit"), CreateScriptInputFloat(0.0f), true, false);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeInheritParentVelocityConverter()
{
	return MakeUnique<FCascadeInheritParentVelocityConverter>();
}
