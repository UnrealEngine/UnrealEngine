// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Converters/Modules/CascadeMeshRotationRateShared.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Rotation/ParticleModuleRotationOverLifetime.h"

namespace
{
	// Wrap an angle input (normalized 0-1) in a normalized-angle-to-degrees conversion dynamic input.
	UCascadeConvScriptInput* NormalizedAngleToDegrees(UCascadeConvScriptInput* AngleInput)
	{
		using namespace CascadeConv;
		UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AngleConversion)));
		Script->SetParameter(TEXT("Angle Input"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Normalized Angle (0-1)")));
		Script->SetParameter(TEXT("Angle Output"), CreateScriptInputEnum(CascadeConvPaths::Enum_AngleInput, TEXT("Degrees")));
		Script->SetParameter(TEXT("Angle"), AngleInput);
		return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Float);
	}
}

class FCascadeRotationByLifeConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleRotationOverLifetime::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeRotationByLifeConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		CascadeConvMeshRotation::ApplyLockedAxisSpin(Args);
		UParticleModuleRotationOverLifetime* Module = CastChecked<UParticleModuleRotationOverLifetime>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptInput* RotationInput = CreateScriptInputForDistribution(Module->RotationOverLife.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge);
		UCascadeConvScriptInput* CurRotationInput = CreateScriptInputLinkedParameter(TEXT("Particles.SpriteRotation"), ECascadeConvScriptInputType::Float);

		// SpriteRotation is in degrees; the distribution value is a normalized angle (0-1). Convert only the distribution
		// to the correct units before combining — wrapping the whole combined result in the conversion would re-scale the
		// already-degrees current rotation every frame. See UParticleModuleRotationOverLifetime::Update.
		UCascadeConvScriptInput* FinalRotationInput;
		if (Module->Scale)
		{
			// Cascade: Rotation *= RotationOverLife * 2*PI (a unitless factor applied to the running rotation).
			UCascadeConvScriptContext* FactorScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			FactorScript->SetParameter(TEXT("A"), RotationInput);
			FactorScript->SetParameter(TEXT("B"), CreateScriptInputFloat(static_cast<float>(2.0 * PI)));

			UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyFloat)));
			MultiplyScript->SetParameter(TEXT("A"), CurRotationInput);
			MultiplyScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(FactorScript, ECascadeConvScriptInputType::Float));
			FinalRotationInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Float);
		}
		else
		{
			// Cascade: Rotation += RotationOverLife * 360 degrees. Convert the normalized value to degrees, then add.
			UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddFloats)));
			AddScript->SetParameter(TEXT("A"), CurRotationInput);
			AddScript->SetParameter(TEXT("B"), NormalizedAngleToDegrees(RotationInput));
			FinalRotationInput = CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Float);
		}

		Emitter->SetParameterDirectly(TEXT("Particles.SpriteRotation"), FinalRotationInput, ECascadeConvScriptExecutionCategory::ParticleUpdate);

		Emitter->FindOrAddModuleScript(
			TEXT("ParticleState"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ParticleState), FCascadeConvScriptVersion(1, 2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeRotationByLifeConverter()
{
	return MakeUnique<FCascadeRotationByLifeConverter>();
}
