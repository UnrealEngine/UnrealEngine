// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Beam/ParticleModuleBeamNoise.h"
#include "Particles/Beam/ParticleModuleBeamSource.h"
#include "Particles/Beam/ParticleModuleBeamTarget.h"

namespace
{
	// Convert a vector distribution to a position input and set it (plus its absolute flag) on the BeamEmitterSetup script.
	void SetBeamEndpoint(UCascadeConvEmitterContext* Emitter, UDistribution* Distribution, bool bAbsolute, const TCHAR* PositionParam, const TCHAR* AbsoluteParam)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* BeamSetupScript = Emitter->FindOrAddModuleScript(
			TEXT("BeamEmitterSetup"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_BeamEmitterSetup)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		UCascadeConvScriptContext* VecToPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VecToPos)));
		VecToPosScript->SetParameter(TEXT("Input Position"), CreateScriptInputForDistribution(Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));

		BeamSetupScript->SetParameter(PositionParam, CreateScriptInputDynamic(VecToPosScript, ECascadeConvScriptInputType::Position));
		BeamSetupScript->SetParameter(AbsoluteParam, CreateScriptInputBool(bAbsolute));
	}
}

class FCascadeBeamSourceConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleBeamSource::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeBeamSourceConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleBeamSource* Module = CastChecked<UParticleModuleBeamSource>(Args.CascadeModule);
		SetBeamEndpoint(Args.EmitterContext, Module->Source.Distribution, Module->bSourceAbsolute != 0, TEXT("Beam Start"), TEXT("Absolute Beam Start"));
	}
};

class FCascadeBeamTargetConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleBeamTarget::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeBeamTargetConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleBeamTarget* Module = CastChecked<UParticleModuleBeamTarget>(Args.CascadeModule);
		SetBeamEndpoint(Args.EmitterContext, Module->Target.Distribution, Module->bTargetAbsolute != 0, TEXT("Beam End"), TEXT("Absolute Beam End"));
	}
};

// No Niagara equivalent yet; no-op.
class FCascadeBeamNoiseConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleBeamNoise::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeBeamNoiseConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		Args.EmitterContext->Log(TEXT("Beam noise conversion is not implemented; skipped."), ENiagaraMessageSeverity::Warning, true);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeBeamSourceConverter()
{
	return MakeUnique<FCascadeBeamSourceConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeBeamTargetConverter()
{
	return MakeUnique<FCascadeBeamTargetConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeBeamNoiseConverter()
{
	return MakeUnique<FCascadeBeamNoiseConverter>();
}
