// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraSpriteRendererProperties.h"
#include "Particles/Orbit/ParticleModuleOrbit.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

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
		// Cascade's GPU sprites align to the simulated velocity, without the orbit.
		const bool bVelocityAligned = Args.RequiredModule != nullptr && Args.RequiredModule->ScreenAlignment == PSA_Velocity && !Cast<UParticleModuleTypeDataGpu>(Args.TypeDataModule);
		if (bVelocityAligned && Emitter->NextModuleInstanceIndex(TEXT("OrbitVelocity")) == 0)
		{
			AddOrbitVelocity(Emitter);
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
	// Cascade aligns a velocity sprite to its drawn motion, (Location + Offset) - (OldLocation + PreviousOffset), so the orbit
	// turns the sprite as well as moving it. The update set runs after SolveOrbit, against the previous frame's orbit position.
	static void AddOrbitVelocity(UCascadeConvEmitterContext* Emitter)
	{
		using namespace CascadeConv;

		const FString OrbitVelocityName(TEXT("Particles.CascadeOrbitVelocity"));
		Emitter->SetParameterAtEnd(TEXT("Particles.OrbitOffsetPosition"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		Emitter->SetParameterAtEnd(OrbitVelocityName, CreateScriptInputLinkedParameter(TEXT("Particles.Velocity"), ECascadeConvScriptInputType::Vec3), ECascadeConvScriptExecutionCategory::ParticleSpawn);

		UCascadeConvScriptContext* CurrentScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
		CurrentScript->SetParameter(TEXT("Input Position"), CreateScriptInputLinkedParameter(TEXT("Particles.OrbitOffsetPosition"), ECascadeConvScriptInputType::Position));
		UCascadeConvScriptContext* PreviousScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
		PreviousScript->SetParameter(TEXT("Input Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Previous.OrbitOffsetPosition"), ECascadeConvScriptInputType::Position));
		UCascadeConvScriptContext* MotionScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
		MotionScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(CurrentScript, ECascadeConvScriptInputType::Vec3));
		MotionScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(PreviousScript, ECascadeConvScriptInputType::Vec3));

		UCascadeConvScriptContext* ClampedDeltaScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_ClampFloat)));
		ClampedDeltaScript->SetParameter(TEXT("Float"), CreateScriptInputLinkedParameter(TEXT("Engine.DeltaTime"), ECascadeConvScriptInputType::Float));
		ClampedDeltaScript->SetParameter(TEXT("Min"), CreateScriptInputFloat(UE_KINDA_SMALL_NUMBER));
		ClampedDeltaScript->SetParameter(TEXT("Max"), CreateScriptInputFloat(UE_BIG_NUMBER));
		UCascadeConvScriptContext* PerSecondScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_DivideFloat)));
		PerSecondScript->SetParameter(TEXT("A"), CreateScriptInputFloat(1.0f));
		PerSecondScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(ClampedDeltaScript, ECascadeConvScriptInputType::Float));

		UCascadeConvScriptContext* VelocityScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVectorByFloat)));
		VelocityScript->SetParameter(TEXT("Vector"), CreateScriptInputDynamic(MotionScript, ECascadeConvScriptInputType::Vec3));
		VelocityScript->SetParameter(TEXT("Float"), CreateScriptInputDynamic(PerSecondScript, ECascadeConvScriptInputType::Float));
		Emitter->SetParameterAtEnd(OrbitVelocityName, CreateScriptInputDynamic(VelocityScript, ECascadeConvScriptInputType::Vec3), ECascadeConvScriptExecutionCategory::ParticleUpdate);

		for (UNiagaraRendererProperties* Renderer : Emitter->GetAllRenderers())
		{
			if (Renderer->IsA<UNiagaraSpriteRendererProperties>())
			{
				Emitter->SetRendererBinding(Renderer, TEXT("VelocityBinding"), FName(*OrbitVelocityName), ENiagaraRendererSourceDataMode::Particles);
			}
		}
	}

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
