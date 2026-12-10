// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/RotationRate/ParticleModuleRotationRate.h"
#include "Particles/RotationRate/ParticleModuleRotationRateMultiplyLife.h"

class FCascadeRotationRateConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleRotationRate::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeRotationRateConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		CascadeConvMeshRotation::ApplyLockedAxisSpin(Args);
		UParticleModuleRotationRate* Module = CastChecked<UParticleModuleRotationRate>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		FDistributionConversionOptions Options;
		Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
		Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_EmitterLoopedAge); // initial rotation rate is sampled at spawn by emitter time

		UCascadeConvScriptInput* RotationInput = CreateScriptInputForDistribution(Module->StartRotationRate.Distribution, Options);
		Emitter->SetParameterDirectly(TEXT("Particles.SpriteRotationRate"), RotationInput, ECascadeConvScriptExecutionCategory::ParticleSpawn);

		UCascadeConvScriptContext* RotationRateScript = Emitter->FindOrAddModuleScript(
			TEXT("SpriteRotationRate"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpriteRotationRate)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UCascadeConvScriptInput* RotationFromSpawn = CreateScriptInputLinkedParameter(TEXT("Particles.SpriteRotationRate"), ECascadeConvScriptInputType::Float);

		// Fold in every enabled RotationRateMultiplyLife multiplier; each scales the rate Cascade carries.
		for (UParticleModule* SiblingModule : Args.AllModules)
		{
			UParticleModuleRotationRateMultiplyLife* MultiplyLife = Cast<UParticleModuleRotationRateMultiplyLife>(SiblingModule);
			if (MultiplyLife == nullptr || !MultiplyLife->bEnabled)
			{
				continue;
			}
			// The MultiplyLife curve is an over-life multiplier, sampled by particle age (not the spawn emitter time above).
			FDistributionConversionOptions MultiplyOptions;
			MultiplyOptions.TargetTypeWidth = ECascadeConvScriptInputType::Float;
			MultiplyOptions.CurveIndex.Set<FName>(CascadeConvPaths::Attr_ParticlesNormalizedAge);
			UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			MultiplyScript->SetParameter(TEXT("A"), CreateScriptInputForDistribution(MultiplyLife->LifeMultiplier.Distribution, MultiplyOptions));
			MultiplyScript->SetParameter(TEXT("B"), RotationFromSpawn);
			RotationFromSpawn = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Float);
		}

		// Convert the rotation rate to degrees.
		UCascadeConvScriptContext* AngleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AngleConversion)));
		AngleScript->SetParameter(TEXT("Angle Input"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Normalized Angle (0-1)")));
		AngleScript->SetParameter(TEXT("Angle Output"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Degrees")));
		AngleScript->SetParameter(TEXT("Angle"), RotationFromSpawn);
		RotationFromSpawn = CreateScriptInputDynamic(AngleScript, ECascadeConvScriptInputType::Float);

		RotationRateScript->SetParameter(TEXT("Rotation Rate"), RotationFromSpawn);

		Emitter->FindOrAddModuleScript(
			TEXT("ParticleState"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ParticleState), FCascadeConvScriptVersion(1, 2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeRotationRateConverter()
{
	return MakeUnique<FCascadeRotationRateConverter>();
}
