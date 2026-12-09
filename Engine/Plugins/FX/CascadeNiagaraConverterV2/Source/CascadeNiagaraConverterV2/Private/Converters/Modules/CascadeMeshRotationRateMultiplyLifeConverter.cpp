// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/RotationRate/ParticleModuleMeshRotationRate.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRateMultiplyLife.h"

class FCascadeMeshRotationRateMultiplyLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleMeshRotationRateMultiplyLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeMeshRotationRateMultiplyLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		if (CascadeConvMeshRotation::SkipForMeshFacing(Args))
		{
			return;
		}
		UParticleModuleMeshRotationRateMultiplyLife* Module = CastChecked<UParticleModuleMeshRotationRateMultiplyLife>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptInput* LifeMultiplierInput = CreateScriptInputForDistribution(Module->LifeMultiplier.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge);

		if (Args.FindEnabledModule(UParticleModuleMeshRotationRate::StaticClass()) == nullptr)
		{
			CascadeConvMeshRotation::EnsureMeshOrientationModules(Args, nullptr);
		}

		UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
		MultiplyScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.MeshRotationRate"), ECascadeConvScriptInputType::Vec3));
		MultiplyScript->SetParameter(TEXT("B"), LifeMultiplierInput);
		UCascadeConvScriptInput* ResultInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Vec3);

		Emitter->SetParameterDirectly(TEXT("Particles.MeshRotationRate"), ResultInput, ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeMeshRotationRateMultiplyLifeConverter()
{
	return MakeUnique<FCascadeMeshRotationRateMultiplyLifeConverter>();
}
