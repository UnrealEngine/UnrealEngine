// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Attractor/ParticleModuleAttractorLine.h"
#include "Particles/Attractor/ParticleModuleAttractorParticle.h"
#include "Particles/Attractor/ParticleModuleAttractorPoint.h"
#include "Particles/Attractor/ParticleModuleAttractorPointGravity.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

namespace
{
	void EnsureSolveForcesAndVelocity(UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;
		Emitter->FindOrAddModuleScript(
			TEXT("SolveForcesAndVelocity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
}

class FCascadeAttractorPointConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAttractorPoint::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadePointAttractorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAttractorPoint* Module = CastChecked<UParticleModuleAttractorPoint>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
			TEXT("PointAttractor"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_PointAttractor)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		EnsureSolveForcesAndVelocity(Emitter);

		Script->SetParameter(TEXT("AttractorPosition"), CreateScriptInputForDistribution(Module->Position.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("AttractionStrength"), CreateScriptInputForDistribution(Module->Strength.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("Attraction Radius"), CreateScriptInputForDistribution(Module->Range.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("Falloff Exponent"), CreateScriptInputFloat(0.1f));
	}
};

class FCascadeAttractorLineConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAttractorLine::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLineAttractorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAttractorLine* Module = CastChecked<UParticleModuleAttractorLine>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
			TEXT("LineAttractor"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_LineAttractor)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		EnsureSolveForcesAndVelocity(Emitter);

		// Note: This does not map correctly to Cascade see UParticleModuleAttractorLine::Update
		Script->SetParameter(TEXT("Line Start"), CreateScriptInputVector(Module->EndPoint0));
		Script->SetParameter(TEXT("Line End"), CreateScriptInputVector(Module->EndPoint1));
		Script->SetParameter(TEXT("Attraction Strength"), CreateScriptInputForDistribution(Module->Strength.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("Attraction Falloff"), CreateScriptInputForDistribution(Module->Range.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge), true, true);
	}
};

// No Niagara equivalent; logs a warning so the dropped module is visible.
class FCascadeAttractorParticleConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAttractorParticle::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeParticleAttractorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		Args.EmitterContext->Log(
			TEXT("Failed to convert module particle attractor force: Niagara does not provide an equivalent module."),
			ENiagaraMessageSeverity::Warning);
	}
};

// Point Gravity attractor — accelerates particles toward a point. Maps onto the same PointAttractionForce module.
class FCascadeAttractorPointGravityConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleAttractorPointGravity::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadePointGravityAttractorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleAttractorPointGravity* Module = CastChecked<UParticleModuleAttractorPointGravity>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Cascade only applies Point Gravity on GPU emitters (it has no CPU Spawn/Update; it just feeds GPU build
		// info). On a CPU emitter it is silently ignored, so do the same here.
		const bool bGpuEmitter = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		if (!bGpuEmitter)
		{
			Emitter->Log(TEXT("Point Gravity is GPU-only in Cascade; ignored on this CPU emitter."), ENiagaraMessageSeverity::Info, true);
			return;
		}

		UCascadeConvScriptContext* Script = Emitter->FindOrAddModuleScript(
			TEXT("PointGravity"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_PointAttractor)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		EnsureSolveForcesAndVelocity(Emitter);

		Script->SetParameter(TEXT("AttractorPosition"), CreateScriptInputVector(Module->Position));
		Script->SetParameter(TEXT("AttractionStrength"), CreateScriptInputForDistribution(Module->StrengthRaw.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
		Script->SetParameter(TEXT("Attraction Radius"), CreateScriptInputFloat(Module->Radius));
		// Gravity falls off with distance (~inverse square).
		Script->SetParameter(TEXT("Use Falloff"), CreateScriptInputBool(true));
		Script->SetParameter(TEXT("Falloff Exponent"), CreateScriptInputFloat(2.0f));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAttractorPointConverter()
{
	return MakeUnique<FCascadeAttractorPointConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAttractorPointGravityConverter()
{
	return MakeUnique<FCascadeAttractorPointGravityConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAttractorLineConverter()
{
	return MakeUnique<FCascadeAttractorLineConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeAttractorParticleConverter()
{
	return MakeUnique<FCascadeAttractorParticleConverter>();
}
