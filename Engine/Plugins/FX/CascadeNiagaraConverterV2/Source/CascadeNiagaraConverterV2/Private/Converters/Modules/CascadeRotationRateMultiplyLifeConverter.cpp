// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/RotationRate/ParticleModuleRotationRate.h"
#include "Particles/RotationRate/ParticleModuleRotationRateMultiplyLife.h"

class FCascadeRotationRateMultiplyLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleRotationRateMultiplyLife::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeRotationRateMultiplyLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		// When a base RotationRate module is present, it owns the multiply-life term; nothing to do here.
		if (Args.FindModule(UParticleModuleRotationRate::StaticClass()) != nullptr)
		{
			return;
		}

		UParticleModuleRotationRateMultiplyLife* Module = CastChecked<UParticleModuleRotationRateMultiplyLife>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* RotationRateScript = Emitter->FindOrAddModuleScript(
			TEXT("SpriteRotationRate"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SpriteRotationRate)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		FDistributionConversionOptions Options;
		Options.TargetTypeWidth = ECascadeConvScriptInputType::Float;
		Options.CurveIndex.Set<FName>(CascadeConvPaths::Attr_ParticlesNormalizedAge);
		UCascadeConvScriptInput* LifeMultiplierInput = CreateScriptInputForDistribution(Module->LifeMultiplier.Distribution, Options);

		// Cascade multiplies the rotation rate by each RotationRateMultiplyLife curve. SpriteRotationRate integrates
		// its rate additively, so stacking module instances would add rather than multiply — instead fold a second
		// curve into the shared module's existing Rotation Rate as a further multiplier.
		if (const UNiagaraClipboardFunctionInput* Existing = RotationRateScript->ExtractFunctionInput(TEXT("Rotation Rate")))
		{
			UCascadeConvScriptContext* CombineScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			CombineScript->SetParameter(TEXT("A"), CreateScriptInputFromExisting(Existing, ECascadeConvScriptInputType::Float));
			CombineScript->SetParameter(TEXT("B"), LifeMultiplierInput);
			RotationRateScript->SetParameter(TEXT("Rotation Rate"), CreateScriptInputDynamic(CombineScript, ECascadeConvScriptInputType::Float));
			return;
		}

		UCascadeConvScriptContext* AngleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AngleConversion)));
		AngleScript->SetParameter(TEXT("Angle Input"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Normalized Angle (0-1)")));
		AngleScript->SetParameter(TEXT("Angle Output"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Degrees")));
		AngleScript->SetParameter(TEXT("Angle"), LifeMultiplierInput);

		RotationRateScript->SetParameter(TEXT("Rotation Rate"), CreateScriptInputDynamic(AngleScript, ECascadeConvScriptInputType::Float));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeRotationRateMultiplyLifeConverter()
{
	return MakeUnique<FCascadeRotationRateMultiplyLifeConverter>();
}
