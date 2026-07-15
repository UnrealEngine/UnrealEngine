// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Acceleration/ParticleModuleAccelerationConstant.h"

class FCascadeConstantAccelerationConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAccelerationConstant::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeConstantAccelerationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAccelerationConstant* Module = CastChecked<UParticleModuleAccelerationConstant>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// AddModuleScript (not FindOrAdd) so stacked Constant Acceleration modules each add and compose via the solver.
		UCascadeConvScriptContext* AccelScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AccelerationForce)));
		Emitter->AddModuleScript(TEXT("ConstantAccelerationForce"), AccelScript, ECascadeConvScriptExecutionCategory::ParticleUpdate);

		AccelScript->SetParameter(TEXT("Acceleration"), CreateScriptInputVector(Module->Acceleration));

		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeConstantAccelerationConverter()
{
	return MakeUnique<FCascadeConstantAccelerationConverter>();
}
