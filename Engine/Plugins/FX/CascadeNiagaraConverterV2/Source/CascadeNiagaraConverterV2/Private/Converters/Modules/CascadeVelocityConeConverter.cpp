// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Velocity/ParticleModuleVelocityCone.h"

class FCascadeVelocityConeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleVelocityCone::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeVelocityConeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleVelocityCone* Module = CastChecked<UParticleModuleVelocityCone>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptInput* AngleInput = CreateScriptInputForDistribution(Module->Angle.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		UCascadeConvScriptInput* VelocityInput = CreateScriptInputForDistribution(Module->Velocity.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);

		UCascadeConvScriptContext* AddVelocityScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AddVelocity)));
		Emitter->AddModuleScript(TEXT("AddVelocityInCone"), AddVelocityScript, ECascadeConvScriptExecutionCategory::ParticleSpawn);

		AddVelocityScript->SetParameter(TEXT("Velocity Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_VelocityMode, TEXT("In Cone")));
		AddVelocityScript->SetParameter(TEXT("Velocity Speed"), VelocityInput);
		AddVelocityScript->SetParameter(TEXT("Cone Angle"), AngleInput);
		AddVelocityScript->SetParameter(TEXT("Cone Axis"), CreateScriptInputVector(Module->Direction));
		AddVelocityScript->SetParameter(TEXT("Cone Angle Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Normalized Angle (0-1)")));

		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeVelocityConeConverter()
{
	return MakeUnique<FCascadeVelocityConeConverter>();
}
