// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Distributions/DistributionFloatParticleParameter.h"
#include "Distributions/DistributionVectorParticleParameter.h"
#include "Math/RandomStream.h"
#include "Particles/Color/ParticleModuleColor.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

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

		UCascadeConvScriptInput* InitialColorInput = nullptr;
		UCascadeConvScriptInput* InitialAlphaInput = nullptr;
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		const bool bParameterDriven = Cast<UDistributionVectorParticleParameter>(Module->StartColor.Distribution) != nullptr || Cast<UDistributionFloatParticleParameter>(Module->StartAlpha.Distribution) != nullptr;
		if (bGpuEmitter && !bParameterDriven)
		{
			// Cascade's GPU sim gives every particle one start color, drawn at compile time from a stream seeded by the module
			// name (UParticleModuleColor::CompileModule); the same draw reproduces it exactly.
			FRandomStream RandomStream(GetTypeHash(Module->GetName()));
			const FVector InitialColor = Module->StartColor.GetValue(0.0f, nullptr, 0, &RandomStream);
			const float InitialAlpha = Module->StartAlpha.GetValue(0.0f, nullptr, &RandomStream);
			InitialColorInput = CreateScriptInputVector(InitialColor);
			InitialAlphaInput = CreateScriptInputFloat(InitialAlpha);
		}
		else
		{
			InitialColorInput = CreateScriptInputForDistribution(Module->StartColor.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
			InitialAlphaInput = CreateScriptInputForDistribution(Module->StartAlpha.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		}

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
