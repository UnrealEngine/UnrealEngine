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
#include "Particles/RotationRate/ParticleModuleMeshRotationRateOverLife.h"

class FCascadeMeshRotationRateOverLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleMeshRotationRateOverLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeMeshRotationRateOverLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		if (CascadeConvMeshRotation::SkipForMeshFacing(Args))
		{
			return;
		}
		UParticleModuleMeshRotationRateOverLife* Module = CastChecked<UParticleModuleMeshRotationRateOverLife>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		if (Args.FindEnabledModule(UParticleModuleMeshRotationRate::StaticClass()) == nullptr)
		{
			CascadeConvMeshRotation::EnsureMeshOrientationModules(Args, nullptr);
		}

		UCascadeConvScriptInput* ResultInput = nullptr;
		if (Module->bScaleRotRate)
		{
			UCascadeConvScriptContext* InnerMultiply = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			InnerMultiply->SetParameter(TEXT("A"), CreateScriptInputForDistribution(Module->RotRate.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
			InnerMultiply->SetParameter(TEXT("B"), CreateScriptInputVector(FVector(360.0, 360.0, 360.0)));

			UCascadeConvScriptContext* OuterMultiply = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			OuterMultiply->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.MeshRotationRate"), ECascadeConvScriptInputType::Vec3));
			OuterMultiply->SetParameter(TEXT("B"), CreateScriptInputDynamic(InnerMultiply, ECascadeConvScriptInputType::Vec3));
			ResultInput = CreateScriptInputDynamic(OuterMultiply, ECascadeConvScriptInputType::Vec3);
		}
		else
		{
			// Additive path adds the raw rate to Particles.MeshRotationRate (no *360 — matches the shipping converter and
			// what the euler orientation integrates; only the scaling branch above applies *360).
			UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
			AddScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.MeshRotationRate"), ECascadeConvScriptInputType::Vec3));
			AddScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(Module->RotRate.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
			ResultInput = CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Vec3);
		}

		Emitter->SetParameterDirectly(TEXT("Particles.MeshRotationRate"), ResultInput, ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeMeshRotationRateOverLifeConverter()
{
	return MakeUnique<FCascadeMeshRotationRateOverLifeConverter>();
}
