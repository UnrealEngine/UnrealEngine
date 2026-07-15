// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Color/ParticleModuleColorScaleOverLife.h"

class FCascadeColorScaleOverLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleColorScaleOverLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeColorScaleConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleColorScaleOverLife* Module = CastChecked<UParticleModuleColorScaleOverLife>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// A Cascade emitter can stack several Color Scale Over Life modules, each multiplying the colour. Give each its
		// own ScaleColor instance so they chain: the first scales the initial colour, later ones scale the running
		// Particles.Color the previous instance wrote.
		const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("ColorScaleOverLife"));
		const FString ModuleName = InstanceIndex == 0 ? TEXT("ColorScaleOverLife") : FString::Printf(TEXT("ColorScaleOverLife_%d"), InstanceIndex);
		UCascadeConvScriptContext* ColorScaleScript = Emitter->FindOrAddModuleScript(
			ModuleName,
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleColor)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		// A script input instance can't be shared across scripts (SetParameter takes ownership and mutates it), so the
		// curve indexer must be built fresh for each distribution rather than reused via a shared Options.
		auto MakeOptions = [&]() -> FDistributionConversionOptions
		{
			FDistributionConversionOptions Options;
			if (Module->bEmitterTime)
			{
				Options.CustomIndexer = CreateScriptInputLinkedParameter(TEXT("Emitter.NormalizedLoopAge"), ECascadeConvScriptInputType::Float);
			}
			return Options;
		};

		UCascadeConvScriptInput* ColorScaleInput = CreateScriptInputForDistribution(Module->ColorScaleOverLife.Distribution, MakeOptions());
		UCascadeConvScriptInput* AlphaScaleInput = CreateScriptInputForDistribution(Module->AlphaScaleOverLife.Distribution, MakeOptions());

		// Chained instances scale the running colour. The first scales the initial colour, unless a ColorOverLife
		// module is present (then it scales the live colour).
		UCascadeConvScriptInput* ColorValueInput;
		if (InstanceIndex > 0)
		{
			ColorValueInput = CreateScriptInputLinkedParameter(TEXT("Particles.Color"), ECascadeConvScriptInputType::LinearColor);
			ColorScaleScript->SetPreserveStackOrder(true);
		}
		else
		{
			ColorValueInput = CreateScriptInputLinkedParameter(TEXT("Particles.Initial.Color"), ECascadeConvScriptInputType::LinearColor);
			UCascadeConvScriptContext* ColorOverLifeModule = Emitter->FindModuleScript(TEXT("ColorOverLife"));
			if (ColorOverLifeModule != nullptr && ColorOverLifeModule->GetModuleEnabled())
			{
				ColorValueInput = CreateScriptInputLinkedParameter(TEXT("Particles.Color"), ECascadeConvScriptInputType::LinearColor);
			}
		}

		ColorScaleScript->SetParameter(TEXT("Scale RGB"), ColorScaleInput);
		ColorScaleScript->SetParameter(TEXT("Scale Alpha"), AlphaScaleInput);
		ColorScaleScript->SetParameter(TEXT("Color Value To Scale"), ColorValueInput);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeColorScaleOverLifeConverter()
{
	return MakeUnique<FCascadeColorScaleOverLifeConverter>();
}
