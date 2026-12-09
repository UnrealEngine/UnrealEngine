// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Components/PointLightComponent.h"
#include "NiagaraComponentRendererProperties.h"
#include "NiagaraLightRendererProperties.h"
#include "Particles/Light/ParticleModuleLight.h"
#include "Particles/ParticleModuleRequired.h"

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
			ConvertLowQualityLight(Module, Args.RequiredModule, Args.EmitterContext);
		}
	}

private:
	void ApplySpawnFraction(UParticleModuleLight* Module, UCascadeConvEmitterContext* Emitter, UNiagaraRendererProperties* RendererProps)
	{
		using namespace CascadeConv;
		if (Module->SpawnFraction >= 1.0f)
		{
			return;
		}

		// Cascade lights a particle when rand < SpawnFraction; floor(rand + 1 - SpawnFraction) is 0 for exactly those particles.
		const float SpawnFraction = FMath::Max(Module->SpawnFraction, 0.0f);
		UCascadeConvScriptContext* IntFromFloatScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_IntFromFloat)));
		IntFromFloatScript->SetParameter(TEXT("Float"), CreateScriptInputRandomRangeFloat(1.0f - SpawnFraction, 2.0f - SpawnFraction));
		IntFromFloatScript->SetParameter(TEXT("Conversion Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_IntegerConversionMode, TEXT("Floor")));

		// Own attribute rather than Particles.VisibilityTag so a sprite renderer on the same emitter is unaffected.
		Emitter->SetParameterDirectly(TEXT("Particles.LightVisibilityTag"), CreateScriptInputDynamic(IntFromFloatScript, ECascadeConvScriptInputType::Int), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		Emitter->SetRendererBinding(RendererProps, TEXT("RendererVisibilityTagBinding"), TEXT("Particles.LightVisibilityTag"), ENiagaraRendererSourceDataMode::Particles);
	}

	void ApplyLightExponent(UParticleModuleLight* Module, UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;
		if (!Module->bUseInverseSquaredFalloff && !DistributionAlwaysEqualsFloat(Module->LightExponent.Distribution, 1.0f))
		{
			Emitter->SetParameterDirectly(TEXT("Particles.LightExponent"), CreateScriptInputForDistribution(Module->LightExponent.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge), ECascadeConvScriptExecutionCategory::ParticleUpdate);
		}
	}

	void ConvertLowQualityLight(UParticleModuleLight* Module, UParticleModuleRequired* Required, UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;

		UNiagaraLightRendererProperties* LightProps = NewObject<UNiagaraLightRendererProperties>();
		LightProps->bUseInverseSquaredFalloff = Module->bUseInverseSquaredFalloff;
		LightProps->bAlphaScalesBrightness = true;
		LightProps->bAffectsTranslucency = Module->bAffectsTranslucency;

		// Cascade scales light radius by component scale at render time, square alignments by X only (GetParticleSize).
		if (Utils::EmulatesCascadeOwnerScale())
		{
			const EParticleScreenAlignment Alignment = Required->ScreenAlignment;
			const bool bSquare = Alignment == PSA_Square || Alignment == PSA_FacingCameraPosition || Alignment == PSA_FacingCameraDistanceBlend;
			LightProps->RadiusOwnerScaleMode = bSquare ? ENiagaraLightRadiusOwnerScaleMode::XAxis : ENiagaraLightRadiusOwnerScaleMode::AverageXY;
		}

		ApplySpawnFraction(Module, Emitter, LightProps);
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

		ApplySpawnFraction(Module, Emitter, ComponentProps);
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
