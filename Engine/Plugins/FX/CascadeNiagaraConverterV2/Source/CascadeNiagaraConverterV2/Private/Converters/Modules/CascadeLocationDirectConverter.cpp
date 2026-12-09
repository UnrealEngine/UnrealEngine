// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationDirect.h"

class FCascadeLocationDirectConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationDirect::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeDirectLocationConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleLocationDirect* Module = CastChecked<UParticleModuleLocationDirect>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Cascade samples Location and ScaleFactor by particle relative time, but LocationOffset by emitter time.
		UCascadeConvScriptInput* LocationInput = CreateScriptInputForDistribution(Module->Location.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge);

		if (!DistributionAlwaysEqualsFloat(Module->LocationOffset.Distribution, 0.0f))
		{
			UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
			AddScript->SetParameter(TEXT("A"), LocationInput);
			AddScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(Module->LocationOffset.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
			LocationInput = CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Vec3);
		}

		if (!DistributionAlwaysEqualsFloat(Module->ScaleFactor.Distribution, 1.0f))
		{
			UCascadeConvScriptContext* MultiplyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
			MultiplyScript->SetParameter(TEXT("A"), LocationInput);
			MultiplyScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(Module->ScaleFactor.Distribution, CascadeConvPaths::Attr_ParticlesNormalizedAge));
			LocationInput = CreateScriptInputDynamic(MultiplyScript, ECascadeConvScriptInputType::Vec3);
		}

		UCascadeConvScriptContext* VecToPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VecToPos)));
		VecToPosScript->SetParameter(TEXT("Input Position"), LocationInput);
		UCascadeConvScriptInput* PositionInput = CreateScriptInputDynamic(VecToPosScript, ECascadeConvScriptInputType::Position);

		UCascadeConvScriptContext* TransformPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformPosition)));
		TransformPosScript->SetParameter(TEXT("Position"), PositionInput);
		PositionInput = CreateScriptInputDynamic(TransformPosScript, ECascadeConvScriptInputType::Position);

		// Direct location overwrites particle position each frame.
		Emitter->SetParameterDirectly(TEXT("Particles.Position"), PositionInput, ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationDirectConverter()
{
	return MakeUnique<FCascadeLocationDirectConverter>();
}
