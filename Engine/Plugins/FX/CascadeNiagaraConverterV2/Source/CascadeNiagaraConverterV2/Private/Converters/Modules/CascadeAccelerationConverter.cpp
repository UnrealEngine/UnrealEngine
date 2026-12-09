// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Acceleration/ParticleModuleAcceleration.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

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

		// A CPU emitter applies each Acceleration module, so they add up: each gets its own force module and spawn-time attribute,
		// named without an "_N" suffix, which FName splits off. A GPU emitter compiles one constant that each module overwrites
		// (CompileModule), so the last one wins there.
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		const int32 InstanceIndex = bGpuEmitter ? 0 : Emitter->NextModuleInstanceIndex(TEXT("CascadeAccelerationCount"));
		const FString ScriptName = InstanceIndex == 0 ? FString(TEXT("Acceleration")) : FString::Printf(TEXT("Acceleration%d"), InstanceIndex + 1);
		const FString AttributeName = InstanceIndex == 0 ? FString(TEXT("Particles.Acceleration")) : FString::Printf(TEXT("Particles.CascadeAcceleration%d"), InstanceIndex + 1);
		UCascadeConvScriptContext* AccelScript = Emitter->FindOrAddModuleScript(ScriptName, FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_AccelerationForce)), ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UCascadeConvScriptInput* AccelInput = CreateScriptInputForDistribution(Module->Acceleration.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		// Cascade scales the spawn-time acceleration by the component scale before the emitter frame; GPU emitters use the
		// unscaled compiled constant (CompileModule).
		const bool bLocalSpace = Args.RequiredModule != nullptr && Args.RequiredModule->bUseLocalSpace;
		if (Module->bApplyOwnerScale && !bGpuEmitter)
		{
			UCascadeConvScriptContext* MulScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			MulScript->SetParameter(TEXT("A"), AccelInput);
			MulScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(TEXT("Engine.Owner.Scale"), ECascadeConvScriptInputType::Vec3));
			AccelInput = CreateScriptInputDynamic(MulScript, ECascadeConvScriptInputType::Vec3);
		}
		// Cascade only applies the emitter frame to acceleration on local-space emitters.
		if (bLocalSpace && !Module->bAlwaysInWorldSpace)
		{
			AccelInput = Utils::RotateByEmitterRotation(AccelInput, Args.RequiredModule);
		}

		Emitter->SetParameterDirectly(AttributeName, AccelInput, ECascadeConvScriptExecutionCategory::ParticleSpawn);
		UCascadeConvScriptInput* AppliedInput = CreateScriptInputLinkedParameter(AttributeName, ECascadeConvScriptInputType::Vec3);
		// A local-space emitter's Always In World Space acceleration goes through the scaled component's
		// InverseTransformVector every update (UParticleModuleAcceleration::Update), which world-to-local with scale matches.
		if (bLocalSpace && Module->bAlwaysInWorldSpace)
		{
			UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
			TransformScript->SetParameter(TEXT("Vector"), AppliedInput);
			TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("World")));
			TransformScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Simulation")));
			TransformScript->SetParameter(TEXT("Apply Scale"), CreateScriptInputBool(true));
			AppliedInput = CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Vec3);
		}
		AccelScript->SetParameter(TEXT("Acceleration"), AppliedInput);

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
