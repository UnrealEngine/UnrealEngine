// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Color/ParticleModuleColorOverLife.h"

class FCascadeColorOverLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleColorOverLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeColorOverLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleColorOverLife* Module = CastChecked<UParticleModuleColorOverLife>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* ColorScript = Emitter->FindOrAddModuleScript(
			TEXT("ColorOverLife"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_Color)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		UCascadeConvScriptInput* ColorInput = CreateScriptInputForDistribution(Module->ColorOverLife.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge);
		UCascadeConvScriptInput* AlphaInput = CreateScriptInputForDistribution(Module->AlphaOverLife.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge);

		if (Module->bClampAlpha)
		{
			UCascadeConvScriptContext* ClampScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ClampFloat)));
			ClampScript->SetParameter(TEXT("Min"), CreateScriptInputFloat(0.0f));
			ClampScript->SetParameter(TEXT("Max"), CreateScriptInputFloat(1.0f));
			ClampScript->SetParameter(TEXT("Float"), AlphaInput);
			AlphaInput = CreateScriptInputDynamic(ClampScript, ECascadeConvScriptInputType::Float);
		}

		UCascadeConvScriptContext* BreakColorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ColorFromVecAndFloat)));
		BreakColorScript->SetParameter(TEXT("Vector (RGB)"), ColorInput);
		BreakColorScript->SetParameter(TEXT("Float (Alpha)"), AlphaInput);
		ColorScript->SetParameter(TEXT("Color"), CreateScriptInputDynamic(BreakColorScript, ECascadeConvScriptInputType::LinearColor));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeColorOverLifeConverter()
{
	return MakeUnique<FCascadeColorOverLifeConverter>();
}
