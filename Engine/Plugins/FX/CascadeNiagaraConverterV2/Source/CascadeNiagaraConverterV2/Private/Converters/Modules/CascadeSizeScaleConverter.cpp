// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeSizeShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Size/ParticleModuleSizeScale.h"

class FCascadeSizeScaleConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleSizeScale::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeParticleSizeScaleConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleSizeScale* Module = CastChecked<UParticleModuleSizeScale>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		UDistribution* SizeScale = Module->SizeScale.Distribution;

		if (CascadeConvSize::SkipIfSizeOverridden(Args))
		{
			return;
		}

		// Size Scale and Size By Life share one chain ("SizeChain") of scale module instances that multiply their factors.
		// Size modules ahead of this one skip themselves, so it always starts the chain; later Size By Life modules follow it.
		[[maybe_unused]] const int32 SizeChainIndex = Emitter->NextModuleInstanceIndex(TEXT("SizeChain"));

		FDistributionConversionOptions Options;
		Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_ParticlesNormalizedAge); // Size Scale is an over-life scale, sampled by particle age
		if (Emitter->FindRenderer(TEXT("RibbonRenderer")) != nullptr)
		{
			Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
			UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
				TEXT("ScaleRibbonWidth"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleRibbonWidth), FCascadeConvScriptVersion(1, 1)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			Script->SetParameter(TEXT("Ribbon Width Scale"), CreateScriptInputForDistribution(SizeScale, Options));
		}
		else if (Emitter->FindRenderer(TEXT("MeshRenderer")) != nullptr)
		{
			Options.TargetTypeWidth = ECascadeConvScriptInputType::Vec3;
			UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
				TEXT("ScaleMeshSize"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleMeshSize), FCascadeConvScriptVersion(1, 0)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			Script->SetParameter(TEXT("Scale Factor"), CreateScriptInputForDistribution(SizeScale, Options));
		}
		else
		{
			Options.TargetTypeWidth = ECascadeConvScriptInputType::Vec2;
			UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
				TEXT("ScaleSpriteSize"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleSpriteSize), FCascadeConvScriptVersion(1, 1)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			Script->SetParameter(TEXT("Scale Sprite Size Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_ScaleSpriteSize, TEXT("Non-Uniform")));
			Script->SetParameter(TEXT("Scale Factor"), CreateScriptInputForDistribution(SizeScale, Options));
		}

		Emitter->FindOrAddModuleScript(
			TEXT("ParticleState"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ParticleState), FCascadeConvScriptVersion(1, 2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeSizeScaleConverter()
{
	return MakeUnique<FCascadeSizeScaleConverter>();
}
