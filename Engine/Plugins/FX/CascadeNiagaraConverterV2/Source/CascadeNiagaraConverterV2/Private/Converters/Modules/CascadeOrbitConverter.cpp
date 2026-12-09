// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Orbit/ParticleModuleOrbit.h"

class FCascadeOrbitConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleOrbit::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeOrbitConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;

		UParticleModuleOrbit* Module = CastChecked<UParticleModuleOrbit>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		// Resolve the chain mode first, so an invalid mode skips cleanly rather than leaving a half-configured orbit
		// (plus its solver and renderer rebindings) staged on the emitter.
		const TCHAR* ChainModeName = TEXT("Add");
		bool bIsLink = false;
		switch (Module->ChainMode)
		{
		case EOChainMode_Add: ChainModeName = TEXT("Add"); break;
		case EOChainMode_Scale: ChainModeName = TEXT("Scale"); break;
		case EOChainMode_Link: ChainModeName = TEXT("Link"); bIsLink = true; break;
		default:
			Emitter->Log(TEXT("Encountered invalid chain mode when converting cascade orbit module!"), ENiagaraMessageSeverity::Error);
			return;
		}

		// Each orbit module adds its own orbit script; they chain via the shared solver.
		UCascadeConvScriptContext* OrbitScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_Orbit)));
		Emitter->AddModuleScript(TEXT("Orbit"), OrbitScript, ECascadeConvScriptExecutionCategory::ParticleUpdate);

		Emitter->FindOrAddModuleScript(
			TEXT("SolveOrbit"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveOrbit)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		// Point every renderer's position binding at the orbit solver's output position.
		for (UNiagaraRendererProperties* Renderer : Emitter->GetAllRenderers())
		{
			Emitter->SetRendererBinding(Renderer, TEXT("PositionBinding"), TEXT("Particles.OrbitOffsetPosition"), ENiagaraRendererSourceDataMode::Particles);
		}

		OrbitScript->SetParameter(TEXT("Chain Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_OrbitChainMode, ChainModeName));

		// The "first link" static switch applies to the first Link-mode orbit module in each emitter. Track this via the
		// per-emitter instance counter (reset per conversion) rather than converter state — the converter is a reused
		// singleton, so instance members would leak across conversions and dangle after the emitter context is GC'd.
		if (bIsLink && Emitter->NextModuleInstanceIndex(TEXT("OrbitLink")) == 0)
		{
			OrbitScript->SetParameter(TEXT("First Chain Mode Link"), CreateScriptInputBool(true));
		}

		SetOrbitParam(OrbitScript, Module->OffsetAmount.Distribution, Module->OffsetOptions, TEXT("Offset"));
		SetOrbitParam(OrbitScript, Module->RotationAmount.Distribution, Module->RotationOptions, TEXT("Rotation"));
		SetOrbitParam(OrbitScript, Module->RotationRateAmount.Distribution, Module->RotationRateOptions, TEXT("Rotation Rate"));
	}

private:
	void SetOrbitParam(UCascadeConvScriptContext* OrbitScript, UDistribution* Distribution, const FOrbitOptions& OrbitOptions, const TCHAR* ParamName)
	{
		using namespace CascadeConv;

		FDistributionConversionOptions Options;
		Options.bEvaluateSpawnOnly = OrbitOptions.bProcessDuringSpawn != 0;
		Options.CurveIndex.Set<FName>(OrbitOptions.bUseEmitterTime ? CascadeConvPaths::Attr_EmitterLoopedAge : CascadeConvPaths::Attr_ParticlesNormalizedAge);
		OrbitScript->SetParameter(ParamName, CreateScriptInputForDistribution(Distribution, Options));
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeOrbitConverter()
{
	return MakeUnique<FCascadeOrbitConverter>();
}
