// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		const FName DistributionIndexer = Module->bEmitterTime ? CascadeConvPaths::Attr_EmitterLoopedAge : CascadeConvPaths::Attr_ParticlesNormalizedAge;
		UCascadeConvScriptInput* ColorScaleInput = CreateScriptInputForDistribution(Module->ColorScaleOverLife.Distribution, DistributionIndexer);
		UCascadeConvScriptInput* AlphaScaleInput = CreateScriptInputForDistribution(Module->AlphaScaleOverLife.Distribution, DistributionIndexer);

		// Cascade resets colour to BaseColor each frame; scales then multiply it in stack order and ColorOverLife assigns it.
		const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("ColorScaleOverLife"));
		if (InstanceIndex > 0)
		{
			// Not ScaleColor: its accumulated factor would keep scales that a ColorOverLife has since overwritten.
			UCascadeConvScriptContext* FactorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeVector4FromVectorAndFloat)));
			FactorScript->SetParameter(TEXT("Vector (RGB)"), ColorScaleInput);
			FactorScript->SetParameter(TEXT("Float (Alpha)"), AlphaScaleInput);

			UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyLinearColor)));
			MultiplyScript->SetParameter(TEXT("Linear Color"), CreateScriptInputLinkedParameter(TEXT("Particles.Color"), ECascadeConvScriptInputType::LinearColor));
			MultiplyScript->SetParameter(TEXT("Scale Factor"), CreateScriptInputDynamic(FactorScript, ECascadeConvScriptInputType::Vec4));
			Emitter->SetParameterDirectly(TEXT("Particles.Color"), CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::LinearColor), ECascadeConvScriptExecutionCategory::ParticleUpdate);
			return;
		}

		// The first scale starts from the initial colour, or from the live colour when a ColorOverLife ran before it.
		UCascadeConvScriptContext* ColorOverLifeModule = Emitter->FindModuleScript(TEXT("ColorOverLife"));
		const bool bScaleLiveColor = ColorOverLifeModule != nullptr && ColorOverLifeModule->GetModuleEnabled();
		UCascadeConvScriptContext* ColorScaleScript = Emitter->FindOrAddModuleScript(
			TEXT("ColorScaleOverLife"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ScaleColor)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		ColorScaleScript->SetParameter(TEXT("Scale RGB"), ColorScaleInput);
		ColorScaleScript->SetParameter(TEXT("Scale Alpha"), AlphaScaleInput);
		ColorScaleScript->SetParameter(TEXT("Color Value To Scale"), CreateScriptInputLinkedParameter(bScaleLiveColor ? TEXT("Particles.Color") : TEXT("Particles.Initial.Color"), ECascadeConvScriptInputType::LinearColor));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeColorScaleOverLifeConverter()
{
	return MakeUnique<FCascadeColorScaleOverLifeConverter>();
}
