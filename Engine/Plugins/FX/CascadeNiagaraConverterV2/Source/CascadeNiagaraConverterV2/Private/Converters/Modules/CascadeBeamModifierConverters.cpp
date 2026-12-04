// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Beam/ParticleModuleBeamModifier.h"
#include "Particles/Beam/ParticleModuleBeamNoise.h"
#include "Particles/Beam/ParticleModuleBeamSource.h"
#include "Particles/Beam/ParticleModuleBeamTarget.h"

namespace
{
	// Convert a vector distribution to a position input and set it (plus its absolute flag) on the BeamEmitterSetup script. The
	// last enabled Beam Modifier of the endpoint's type then offsets or scales it, as Cascade's UpdatePosition does.
	void SetBeamEndpoint(const FFXModuleConverterArgs& Args, UDistribution* Distribution, bool bAbsolute, BeamModifierType ModifierType, const TCHAR* PositionParam, const TCHAR* AbsoluteParam)
	{
		using namespace CascadeConv;

		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		UCascadeConvScriptContext* BeamSetupScript = Emitter->FindOrAddModuleScript(
			TEXT("BeamEmitterSetup"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_BeamEmitterSetup)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		UCascadeConvScriptInput* Endpoint = CreateScriptInputForDistribution(Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
		const UParticleModuleBeamModifier* Modifier = nullptr;
		for (const UParticleModule* SiblingModule : Args.AllModules)
		{
			const UParticleModuleBeamModifier* Candidate = Cast<UParticleModuleBeamModifier>(SiblingModule);
			if (Candidate != nullptr && Candidate->bEnabled && Candidate->ModifierType == ModifierType)
			{
				Modifier = Candidate;
			}
		}
		if (Modifier != nullptr && Modifier->PositionOptions.bModify)
		{
			UCascadeConvScriptContext* ModifyScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(Modifier->PositionOptions.bScale ? CascadeConvPaths::DI_MultiplyVector : CascadeConvPaths::DI_AddVector)));
			ModifyScript->SetParameter(TEXT("A"), Endpoint);
			ModifyScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(Modifier->Position.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
			Endpoint = CreateScriptInputDynamic(ModifyScript, ECascadeConvScriptInputType::Vec3);

			ECascadeConvDistributionType DistributionType = ECascadeConvDistributionType::NONE;
			ECascadeConvDistributionValueType ValueType;
			GetDistributionType(Modifier->Position.Distribution, DistributionType, ValueType);
			if (Modifier->PositionOptions.bLock && DistributionType != ECascadeConvDistributionType::Const)
			{
				Emitter->Log(TEXT("Beam Modifier Lock keeps each beam's position from when it spawned; the converted beam follows the position over emitter time instead."), ENiagaraMessageSeverity::Warning, true);
			}
		}

		UCascadeConvScriptContext* VecToPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VecToPos)));
		VecToPosScript->SetParameter(TEXT("Input Position"), Endpoint);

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
		SetBeamEndpoint(Args, Module->Source.Distribution, Module->bSourceAbsolute != 0, PEB2MT_Source, TEXT("Beam Start"), TEXT("Absolute Beam Start"));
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
		SetBeamEndpoint(Args, Module->Target.Distribution, Module->bTargetAbsolute != 0, PEB2MT_Target, TEXT("Beam End"), TEXT("Absolute Beam End"));
	}
};

// The position change is applied by the Beam Source and Target converters, which build the endpoint it modifies.
class FCascadeBeamModifierConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleBeamModifier::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeBeamModifierConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleBeamModifier* Module = CastChecked<UParticleModuleBeamModifier>(Args.CascadeModule);
		const UClass* EndpointClass = Module->ModifierType == PEB2MT_Source ? UParticleModuleBeamSource::StaticClass() : UParticleModuleBeamTarget::StaticClass();
		if (Module->PositionOptions.bModify && Args.FindModule(EndpointClass) == nullptr)
		{
			Args.EmitterContext->Log(TEXT("Beam Modifier has no Beam Source or Target module whose position it changes; nothing to convert."), ENiagaraMessageSeverity::Info, true);
		}
		// Converted beams have no tangents or strength.
		if (Module->TangentOptions.bModify || Module->StrengthOptions.bModify)
		{
			Args.EmitterContext->Log(TEXT("Beam Modifier tangent and strength changes are not converted; converted beams have no tangents or strength."), ENiagaraMessageSeverity::Warning, true);
		}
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

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeBeamModifierConverter()
{
	return MakeUnique<FCascadeBeamModifierConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeBeamNoiseConverter()
{
	return MakeUnique<FCascadeBeamNoiseConverter>();
}
