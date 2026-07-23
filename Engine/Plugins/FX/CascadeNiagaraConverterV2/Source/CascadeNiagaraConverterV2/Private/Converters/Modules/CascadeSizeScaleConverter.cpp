// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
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

		// Size Scale and Size By Life both multiply the same size attribute, so they share one chain ("SizeChain"):
		// the first scaling module reads the initial size, each later one scales the running value the previous wrote.
		const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("SizeChain"));
		const bool bChained = InstanceIndex > 0;

		FDistributionConversionOptions Options;
		Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_ParticlesNormalizedAge); // Size Scale is an over-life scale, sampled by particle age
		if (Emitter->FindRenderer(TEXT("RibbonRenderer")) != nullptr)
		{
			Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
			const FString ModuleName = bChained ? FString::Printf(TEXT("ScaleRibbonWidth_%d"), InstanceIndex) : TEXT("ScaleRibbonWidth");
			UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
				ModuleName,
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleRibbonWidth), FCascadeConvScriptVersion(1, 1)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			if (bChained) { Script->SetPreserveStackOrder(true); }
			Script->SetParameter(TEXT("Ribbon Width Scale"), CreateScriptInputForDistribution(SizeScale, Options));
		}
		else if (Emitter->FindRenderer(TEXT("MeshRenderer")) != nullptr)
		{
			Options.TargetTypeWidth = ECascadeConvScriptInputType::Vec3;
			const FString ModuleName = bChained ? FString::Printf(TEXT("ScaleMeshSize_%d"), InstanceIndex) : TEXT("ScaleMeshSize");
			UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
				ModuleName,
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleMeshSize), FCascadeConvScriptVersion(1, 0)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			if (bChained)
			{
				Script->SetParameter(TEXT("Initial Mesh Scale"), CreateScriptInputLinkedParameter(TEXT("Particles.Scale"), ECascadeConvScriptInputType::Vec3));
				Script->SetPreserveStackOrder(true);
			}
			Script->SetParameter(TEXT("Scale Factor"), CreateScriptInputForDistribution(SizeScale, Options));
		}
		else
		{
			Options.TargetTypeWidth = ECascadeConvScriptInputType::Vec2;
			const FString ModuleName = bChained ? FString::Printf(TEXT("ScaleSpriteSize_%d"), InstanceIndex) : TEXT("ScaleSpriteSize");
			UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
				ModuleName,
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleSpriteSize), FCascadeConvScriptVersion(1, 1)),
				ECascadeConvScriptExecutionCategory::ParticleUpdate);
			if (bChained)
			{
				Script->SetParameter(TEXT("Initial Sprite Size"), CreateScriptInputLinkedParameter(TEXT("Particles.SpriteSize"), ECascadeConvScriptInputType::Vec2));
				Script->SetPreserveStackOrder(true);
			}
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
