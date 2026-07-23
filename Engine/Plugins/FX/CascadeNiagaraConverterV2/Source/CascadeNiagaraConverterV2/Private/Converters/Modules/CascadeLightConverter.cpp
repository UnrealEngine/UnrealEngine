// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Components/PointLightComponent.h"
#include "NiagaraComponentRendererProperties.h"
#include "NiagaraLightRendererProperties.h"
#include "Particles/Light/ParticleModuleLight.h"

class FCascadeLightConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLight::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLightConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleLight* Module = CastChecked<UParticleModuleLight>(Args.CascadeModule);

		if (Module->bHighQualityLights)
		{
			ConvertHighQualityLight(Module, Args.EmitterContext);
		}
		else
		{
			ConvertLowQualityLight(Module, Args.EmitterContext);
		}
	}

private:
	void WarnSpawnFraction(UParticleModuleLight* Module, UCascadeConvEmitterContext* Emitter)
	{
		const bool bVerbose = (Module->SpawnFraction == 1.0f);
		Emitter->Log(TEXT("Cascade light specified a spawn fraction but this mode is not supported by the asset converter."), ENiagaraMessageSeverity::Warning, bVerbose);
	}

	void ApplyLightExponent(UParticleModuleLight* Module, UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;
		if (!Module->bUseInverseSquaredFalloff && !DistributionAlwaysEqualsFloat(Module->LightExponent.Distribution, 1.0f))
		{
			Emitter->SetParameterDirectly(TEXT("Particles.LightExponent"), CreateScriptInputForDistribution(Module->LightExponent.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge), ECascadeConvScriptExecutionCategory::ParticleUpdate);
		}
	}

	void ConvertLowQualityLight(UParticleModuleLight* Module, UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;

		UNiagaraLightRendererProperties* LightProps = NewObject<UNiagaraLightRendererProperties>();
		LightProps->bUseInverseSquaredFalloff = Module->bUseInverseSquaredFalloff;
		LightProps->bAlphaScalesBrightness = true;
		LightProps->bAffectsTranslucency = Module->bAffectsTranslucency;

		WarnSpawnFraction(Module, Emitter);
		ApplyLightExponent(Module, Emitter);

		// Use the conversion script to replicate Cascade's light scaling behaviour.
		UCascadeConvScriptContext* LightPropsScript = Emitter->FindOrAddModuleScript(
			TEXT("Light Properties"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_LightProperties)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		LightPropsScript->SetParameter(TEXT("LightColorScale"), CreateScriptInputForDistribution(Module->ColorScaleOverLife.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
		LightPropsScript->SetParameter(TEXT("LightBrightnessScale"), CreateScriptInputForDistribution(Module->BrightnessOverLife.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
		LightPropsScript->SetParameter(TEXT("LightRadiusScale"), CreateScriptInputForDistribution(Module->RadiusScale.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));

		// Light color defaults to Particles.Color; bind it to the converted Particles.LightColor instead.
		Emitter->SetRendererBinding(LightProps, TEXT("ColorBinding"), TEXT("Particles.LightColor"), ENiagaraRendererSourceDataMode::Particles);

		Emitter->AddRenderer(TEXT("LightRenderer"), LightProps);
	}

	void ConvertHighQualityLight(UParticleModuleLight* Module, UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;

		UNiagaraComponentRendererProperties* ComponentProps = NewObject<UNiagaraComponentRendererProperties>();
		ComponentProps->ComponentType = UPointLightComponent::StaticClass();

		WarnSpawnFraction(Module, Emitter);
		ApplyLightExponent(Module, Emitter);

		Emitter->SetParameterDirectly(TEXT("Particles.LightColor"), CreateScriptInputForDistribution(Module->ColorScaleOverLife.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge), ECascadeConvScriptExecutionCategory::ParticleUpdate);
		Emitter->SetRendererBinding(ComponentProps, TEXT("ColorBinding"), TEXT("Particles.LightColor"), ENiagaraRendererSourceDataMode::Particles);

		Emitter->SetParameterDirectly(TEXT("Particles.LightRadius"), CreateScriptInputForDistribution(Module->RadiusScale.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge), ECascadeConvScriptExecutionCategory::ParticleUpdate);

		// NOTE: high-quality light brightness, shadow casting and lighting channels are not converted (matches the original).
		Emitter->AddRenderer(TEXT("LightComponentRenderer"), ComponentProps);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLightConverter()
{
	return MakeUnique<FCascadeLightConverter>();
}
