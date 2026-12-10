// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Beam/ParticleModuleBeamModifier.h"
#include "Particles/Beam/ParticleModuleBeamNoise.h"
#include "Particles/Beam/ParticleModuleBeamSource.h"
#include "Particles/Beam/ParticleModuleBeamTarget.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"

namespace CascadeBeamModifierConvertersPrivate
{
	// The last enabled Beam Modifier of the endpoint's type that modifies anything, as Cascade's TypeDataBeam2 keeps.
	const UParticleModuleBeamModifier* FindBeamModifier(const FFXModuleConverterArgs& Args, BeamModifierType ModifierType)
	{
		const UParticleModuleBeamModifier* Modifier = nullptr;
		for (const UParticleModule* SiblingModule : Args.AllModules)
		{
			const UParticleModuleBeamModifier* Candidate = Cast<UParticleModuleBeamModifier>(SiblingModule);
			if (Candidate != nullptr && Candidate->bEnabled && Candidate->ModifierType == ModifierType && (Candidate->PositionOptions.bModify || Candidate->TangentOptions.bModify || Candidate->StrengthOptions.bModify))
			{
				Modifier = Candidate;
			}
		}
		return Modifier;
	}

	// The first enabled module of the class, the one Cascade's TypeDataBeam2 uses for a beam endpoint.
	const UParticleModule* FindFirstEnabled(const FFXModuleConverterArgs& Args, const UClass* ModuleClass)
	{
		for (const UParticleModule* SiblingModule : Args.AllModules)
		{
			if (SiblingModule != nullptr && SiblingModule->bEnabled && SiblingModule->IsA(ModuleClass))
			{
				return SiblingModule;
			}
		}
		return nullptr;
	}

	UCascadeConvScriptInput* TransformBetweenSpaces(UCascadeConvScriptInput* Input, const TCHAR* SourceSpace, const TCHAR* DestinationSpace, bool bAsPosition)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
		TransformScript->SetParameter(TEXT("Vector"), Input);
		TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, SourceSpace));
		TransformScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, DestinationSpace));
		TransformScript->SetParameter(TEXT("Transform Vector as Position"), CreateScriptInputBool(bAsPosition));
		if (Utils::EmulatesCascadeOwnerScale())
		{
			TransformScript->SetParameter(TEXT("Apply Scale"), CreateScriptInputBool(false));
		}
		return CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Vec3);
	}

	// A position through the full component transform, scale included, as Cascade's FContext::GetTransform applies it.
	UCascadeConvScriptInput* TransformScaledPosition(UCascadeConvScriptInput* Input, const TCHAR* SourceSpace, const TCHAR* DestinationSpace)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* TransformScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_TransformVector)));
		TransformScript->SetParameter(TEXT("Vector"), Input);
		TransformScript->SetParameter(TEXT("Source Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, SourceSpace));
		TransformScript->SetParameter(TEXT("Destination Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, DestinationSpace));
		TransformScript->SetParameter(TEXT("Transform Vector as Position"), CreateScriptInputBool(true));
		TransformScript->SetParameter(TEXT("Apply Scale"), CreateScriptInputBool(true));
		return CreateScriptInputDynamic(TransformScript, ECascadeConvScriptInputType::Vec3);
	}

	UCascadeConvScriptInput* CombineVectors(const TCHAR* ScriptPath, UCascadeConvScriptInput* A, UCascadeConvScriptInput* B)
	{
		using namespace CascadeConv;

		UCascadeConvScriptContext* Script = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(ScriptPath)));
		Script->SetParameter(TEXT("A"), A);
		Script->SetParameter(TEXT("B"), B);
		return CreateScriptInputDynamic(Script, ECascadeConvScriptInputType::Vec3);
	}

	// Set a beam endpoint (plus its absolute flag) on the BeamEmitterSetup script; a null distribution is the component's
	// position, as Cascade uses without a Source module. The last enabled Beam Modifier of the endpoint's type then offsets or
	// scales it in world space, after Cascade has placed the endpoint, as its UpdatePosition does.
	void SetBeamEndpoint(const FFXModuleConverterArgs& Args, UDistribution* Distribution, bool bAbsolute, BeamModifierType ModifierType, const TCHAR* PositionParam, const TCHAR* AbsoluteParam)
	{
		using namespace CascadeConv;

		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		UCascadeConvScriptContext* BeamSetupScript = Emitter->FindOrAddModuleScript(
			TEXT("BeamEmitterSetup"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_BeamEmitterSetup)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		UCascadeConvScriptInput* Endpoint = Distribution != nullptr ? CreateScriptInputForDistribution(Distribution, CascadeConvPaths::Attr_EmitterLoopedAge) : CreateScriptInputVector(FVector::ZeroVector);
		// Cascade places a relative target with the component's scaled TransformPosition; Niagara's relative Beam End does not move with the component.
		const bool bComponentFrameTarget = !bAbsolute && ModifierType == PEB2MT_Target;
		if (bComponentFrameTarget)
		{
			Endpoint = TransformScaledPosition(Endpoint, TEXT("Local"), TEXT("World"));
		}
		const UParticleModuleBeamModifier* Modifier = FindBeamModifier(Args, ModifierType);
		if (Modifier != nullptr && Modifier->PositionOptions.bModify)
		{
			UCascadeConvScriptInput* Change = CreateScriptInputForDistribution(Modifier->Position.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge);
			if (bAbsolute || bComponentFrameTarget)
			{
				Endpoint = CombineVectors(Modifier->PositionOptions.bScale ? CascadeConvPaths::DI_MultiplyVector : CascadeConvPaths::DI_AddVector, Endpoint, Change);
			}
			else if (Modifier->PositionOptions.bScale)
			{
				UCascadeConvScriptInput* WorldEndpoint = TransformBetweenSpaces(Endpoint, TEXT("Local"), TEXT("World"), true);
				Endpoint = TransformBetweenSpaces(CombineVectors(CascadeConvPaths::DI_MultiplyVector, WorldEndpoint, Change), TEXT("World"), TEXT("Local"), true);
			}
			else
			{
				Endpoint = CombineVectors(CascadeConvPaths::DI_AddVector, Endpoint, TransformBetweenSpaces(Change, TEXT("World"), TEXT("Local"), false));
			}

			ECascadeConvDistributionType DistributionType = ECascadeConvDistributionType::NONE;
			ECascadeConvDistributionValueType ValueType;
			GetDistributionType(Modifier->Position.Distribution, DistributionType, ValueType);
			if (Modifier->PositionOptions.bLock && DistributionType != ECascadeConvDistributionType::Const)
			{
				Emitter->Log(TEXT("Beam Modifier Lock keeps each beam's position from when it spawned; the converted beam follows the position over emitter time instead."), ENiagaraMessageSeverity::Warning, true);
			}
		}

		if (bComponentFrameTarget)
		{
			Endpoint = TransformScaledPosition(Endpoint, TEXT("World"), TEXT("Simulation"));
		}

		UCascadeConvScriptContext* VecToPosScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VecToPos)));
		VecToPosScript->SetParameter(TEXT("Input Position"), Endpoint);

		BeamSetupScript->SetParameter(PositionParam, CreateScriptInputDynamic(VecToPosScript, ECascadeConvScriptInputType::Position));
		BeamSetupScript->SetParameter(AbsoluteParam, CreateScriptInputBool(bAbsolute || bComponentFrameTarget));
	}
}

class FCascadeBeamSourceConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleBeamSource::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeBeamSourceConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeBeamModifierConvertersPrivate;

		UParticleModuleBeamSource* Module = CastChecked<UParticleModuleBeamSource>(Args.CascadeModule);
		if (FindFirstEnabled(Args, UParticleModuleBeamSource::StaticClass()) != Module)
		{
			return;
		}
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
		using namespace CascadeBeamModifierConvertersPrivate;

		UParticleModuleBeamTarget* Module = CastChecked<UParticleModuleBeamTarget>(Args.CascadeModule);
		if (FindFirstEnabled(Args, UParticleModuleBeamTarget::StaticClass()) != Module)
		{
			return;
		}
		SetBeamEndpoint(Args, Module->Target.Distribution, Module->bTargetAbsolute != 0, PEB2MT_Target, TEXT("Beam End"), TEXT("Absolute Beam End"));
		ECascadeConvDistributionType DistributionType = ECascadeConvDistributionType::NONE;
		ECascadeConvDistributionValueType ValueType;
		CascadeConv::GetDistributionType(Module->Target.Distribution, DistributionType, ValueType);
		if (Module->bLockTarget && (!Module->bTargetAbsolute || DistributionType != ECascadeConvDistributionType::Const))
		{
			Args.EmitterContext->Log(TEXT("Beam Target Lock keeps each beam's target from when it spawned; the converted target follows the component and the target over emitter time."), ENiagaraMessageSeverity::Warning, true);
		}
		const UParticleModuleTypeDataBeam2* Beam = Cast<UParticleModuleTypeDataBeam2>(Args.TypeDataModule);
		if (Beam != nullptr && Beam->BeamMethod == PEB2M_Distance)
		{
			Args.EmitterContext->Log(TEXT("Distance beams ignore their Beam Target and run Distance along the component's X axis; the converted beam runs to the target."), ENiagaraMessageSeverity::Warning, true);
		}
	}
};

// The position change is applied by the Beam Source and Target converters, which build the endpoint it modifies; without a
// Source module it applies to the component's position, which Cascade uses instead.
class FCascadeBeamModifierConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleBeamModifier::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeBeamModifierConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeBeamModifierConvertersPrivate;

		UParticleModuleBeamModifier* Module = CastChecked<UParticleModuleBeamModifier>(Args.CascadeModule);
		const bool bSource = Module->ModifierType == PEB2MT_Source;
		const UClass* EndpointClass = bSource ? UParticleModuleBeamSource::StaticClass() : UParticleModuleBeamTarget::StaticClass();
		if (Module->PositionOptions.bModify && FindFirstEnabled(Args, EndpointClass) == nullptr && FindBeamModifier(Args, Module->ModifierType) == Module)
		{
			if (bSource)
			{
				SetBeamEndpoint(Args, nullptr, false, PEB2MT_Source, TEXT("Beam Start"), TEXT("Absolute Beam Start"));
			}
			else
			{
				Args.EmitterContext->Log(TEXT("Beam Modifier changes the target of a beam with no Beam Target module, which is not converted; its position change is skipped."), ENiagaraMessageSeverity::Warning, true);
			}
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
