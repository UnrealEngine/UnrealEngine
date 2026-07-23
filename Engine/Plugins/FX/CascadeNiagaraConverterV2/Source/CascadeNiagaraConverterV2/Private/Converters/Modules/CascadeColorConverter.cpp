// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Color/ParticleModuleColor.h"

class FCascadeColorConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleColor::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeColorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleColor* Module = CastChecked<UParticleModuleColor>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Initial color module script.
		UCascadeConvScriptContext* ColorScript = Emitter->FindOrAddModuleScript(
			TEXT("InitialColor"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_Color)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		UCascadeConvScriptInput* InitialColorInput = CreateScriptInputForDistribution(Module->StartColor.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		UCascadeConvScriptInput* InitialAlphaInput = CreateScriptInputForDistribution(Module->StartAlpha.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);

		// Cascade's bClampAlpha only affects graph editing, so it is intentionally not carried over.

		// Combine initial color and alpha into a linear color.
		UCascadeConvScriptContext* BreakColorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ColorFromVecAndFloat)));
		BreakColorScript->SetParameter(TEXT("Vector (RGB)"), InitialColorInput);
		BreakColorScript->SetParameter(TEXT("Float (Alpha)"), InitialAlphaInput);

		UCascadeConvScriptInput* BreakColorScriptInput = CreateScriptInputDynamic(BreakColorScript, ECascadeConvScriptInputType::LinearColor);
		ColorScript->SetParameter(TEXT("Color"), BreakColorScriptInput);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeColorConverter()
{
	return MakeUnique<FCascadeColorConverter>();
}
