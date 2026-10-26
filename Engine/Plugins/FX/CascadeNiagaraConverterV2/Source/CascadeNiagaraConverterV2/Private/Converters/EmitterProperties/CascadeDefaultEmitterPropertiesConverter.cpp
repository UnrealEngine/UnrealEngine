// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleModuleRequired.h"

class FCascadeDefaultEmitterPropertiesConverter : public IFXEmitterPropertiesConverter
{
public:
	virtual void Convert(UParticleEmitter* CascadeEmitter, UParticleModuleRequired* Required, UCascadeConvEmitterContext* Emitter) override
	{
		using namespace CascadeConv;

		// Detail mode bitmask -> Niagara quality level mask.
		Emitter->SetDetailBitMask(CascadeEmitter->DetailModeBitmask);

		// Initial allocation count -> manual pre-allocation.
		if (CascadeEmitter->InitialAllocationCount > 0)
		{
			Emitter->SetPreAllocationCount(CascadeEmitter->InitialAllocationCount);
		}

		// Scalability fields without a clean per-emitter Niagara equivalent are skipped, but logged so the loss is visible.
		if (CascadeEmitter->QualityLevelSpawnRateScale != 1.0f)
		{
			Emitter->Log(FString::Printf(TEXT("QualityLevelSpawnRateScale (%g) was not carried over; Niagara spawn-count scale left at default."), CascadeEmitter->QualityLevelSpawnRateScale), ENiagaraMessageSeverity::Warning);
		}
		if (CascadeEmitter->SignificanceLevel != EParticleSignificanceLevel::Critical || CascadeEmitter->bDisableWhenInsignficant)
		{
			Emitter->Log(TEXT("Emitter significance (SignificanceLevel / bDisableWhenInsignficant) has no per-emitter Niagara equivalent and was skipped."), ENiagaraMessageSeverity::Warning);
		}

		// Local space.
		Emitter->SetLocalSpace(Required->bUseLocalSpace);

		// Emitter state module.
		UCascadeConvScriptContext* EmitterStateScript = Emitter->FindOrAddModuleScript(
			TEXT("EmitterState"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_EmitterState), FCascadeConvScriptVersion(1, 0)),
			ECascadeConvScriptExecutionCategory::EmitterUpdate);

		EmitterStateScript->SetParameter(TEXT("Life Cycle Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_EmitterLifeCycleMode, TEXT("Self")));

		// Always "Complete", never "Kill", even when bKillOnCompleted is set: in Cascade completion needs zero active
		// particles first (bKillOnCompleted only frees the already-empty emitter), so it never truncates live particles.
		// Kill would cut them off at loop end, and Complete also keeps immortal particles until the system dies.
		EmitterStateScript->SetParameter(TEXT("Inactive Response"), CreateScriptInputEnum(CascadeConvPaths::Enum_InactiveMode, TEXT("Complete (Let Particles Finish then Kill Emitter)")));

		const int32 NumEmitterLoops = Required->EmitterLoops;

		if (NumEmitterLoops == 0)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Behavior"), CreateScriptInputEnum(CascadeConvPaths::Enum_EmitterStateOptions, TEXT("Infinite")));
		}
		else if (NumEmitterLoops == 1)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Behavior"), CreateScriptInputEnum(CascadeConvPaths::Enum_EmitterStateOptions, TEXT("Once")));
		}
		else
		{
			EmitterStateScript->SetParameter(TEXT("Loop Behavior"), CreateScriptInputEnum(CascadeConvPaths::Enum_EmitterStateOptions, TEXT("Multiple")));
			EmitterStateScript->SetParameter(TEXT("Loop Count"), CreateScriptInputInt(NumEmitterLoops));
		}

		if (Required->bEmitterDurationUseRange)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Duration"), CreateScriptInputRandomRangeFloat(Required->EmitterDurationLow, Required->EmitterDuration));
		}
		else
		{
			EmitterStateScript->SetParameter(TEXT("Loop Duration"), CreateScriptInputFloat(Required->EmitterDuration));
		}

		EmitterStateScript->SetParameter(TEXT("Recalculate Duration Each Loop"), CreateScriptInputBool(Required->bDurationRecalcEachLoop));

		if (Required->bEmitterDelayUseRange)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Delay"), CreateScriptInputRandomRangeFloat(Required->EmitterDelayLow, Required->EmitterDelay), true, true);
		}
		else
		{
			EmitterStateScript->SetParameter(TEXT("Loop Delay"), CreateScriptInputFloat(Required->EmitterDelay), true, true);
		}

		if (Required->bDelayFirstLoopOnly)
		{
			EmitterStateScript->SetParameter(TEXT("Delay First Loop Only"), CreateScriptInputBool(true), true, true);
		}
		else
		{
			EmitterStateScript->SetParameter(TEXT("Delay First Loop Only"), CreateScriptInputBool(false), false, false);
		}

		// Initialize particle (emitter origin offset).
		UCascadeConvScriptContext* InitializeScript = Emitter->FindOrAddModuleScript(
			TEXT("InitializeParticle"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_InitializeParticle)),
			ECascadeConvScriptExecutionCategory::ParticleSpawn);

		// Always seed Particles.Position: location modules (including Shape Location) add on top of it, as in Cascade.
		InitializeScript->SetParameter(TEXT("Position Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_PositionInitializationMode, TEXT("Simulation Position")));
		if (Required->EmitterOrigin != FVector::ZeroVector)
		{
			InitializeScript->SetParameter(TEXT("UsePositionOffset"), CreateScriptInputBool(true));
			InitializeScript->SetParameter(TEXT("Position Offset"), CreateScriptInputVector(Required->EmitterOrigin));
			InitializeScript->SetParameter(TEXT("Position Offset Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		}

		// Particle state.
		Emitter->FindOrAddModuleScript(
			TEXT("ParticleState"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ParticleState), FCascadeConvScriptVersion(1, 2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
	}
};

TUniquePtr<IFXEmitterPropertiesConverter> CascadeConvFactories::MakeDefaultEmitterPropertiesConverter()
{
	return MakeUnique<FCascadeDefaultEmitterPropertiesConverter>();
}
