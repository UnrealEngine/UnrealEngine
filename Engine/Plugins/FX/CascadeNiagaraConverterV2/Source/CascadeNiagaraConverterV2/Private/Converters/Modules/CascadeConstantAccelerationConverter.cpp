// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Acceleration/ParticleModuleAccelerationConstant.h"
#include "Particles/ParticleModuleRequired.h"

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

		// Cascade only applies the emitter frame to acceleration on local-space emitters.
		UCascadeConvScriptInput* AccelInput = CreateScriptInputVector(Module->Acceleration);
		const bool bApplyEmitterFrame = Args.RequiredModule != nullptr && Args.RequiredModule->bUseLocalSpace && !Module->bAlwaysInWorldSpace;
		AccelScript->SetParameter(TEXT("Acceleration"), bApplyEmitterFrame ? Utils::RotateByEmitterRotation(AccelInput, Args.RequiredModule) : AccelInput);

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
