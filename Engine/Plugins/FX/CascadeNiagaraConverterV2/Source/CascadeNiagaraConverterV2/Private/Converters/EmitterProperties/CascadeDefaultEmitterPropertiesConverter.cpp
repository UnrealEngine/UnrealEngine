// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Spawn/ParticleModuleSpawnBase.h"

namespace
{
	using namespace CascadeConv;

	// Cascade lifetime 0 (or no Lifetime module) means particles never die on their own.
	bool EmitterHasInfiniteLifetimeParticles(UParticleLODLevel* Lod)
	{
		for (UParticleModule* Module : Lod->Modules)
		{
			UParticleModuleLifetime* Lifetime = Cast<UParticleModuleLifetime>(Module);
			if (Lifetime != nullptr && Lifetime->bEnabled && !DistributionAlwaysEqualsFloat(Lifetime->Lifetime.Distribution, 0.0f))
			{
				return false;
			}
		}
		return true;
	}

	// True if the emitter spawns continuously (non-zero rate or a spawn-per-unit style module). Bursts are excluded: under a
	// single infinite-duration loop a burst still fires once, matching Cascade; only continuous spawning keeps going forever.
	bool EmitterHasContinuousSpawning(UParticleLODLevel* Lod)
	{
		if (UParticleModuleSpawn* Spawn = Lod->SpawnModule)
		{
			if (Spawn->bEnabled && !DistributionAlwaysEqualsFloat(Spawn->Rate.Distribution, 0.0f))
			{
				return true;
			}
		}
		for (UParticleModule* Module : Lod->Modules)
		{
			if (Module != nullptr && Module->bEnabled && Module->IsA<UParticleModuleSpawnBase>())
			{
				return true;
			}
		}
		return false;
	}
}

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

		if (Required->bKillOnCompleted)
		{
			EmitterStateScript->SetParameter(TEXT("Inactive Response"), CreateScriptInputEnum(CascadeConvPaths::Enum_InactiveMode, TEXT("Kill (Emitter and Particles Die Immediately)")));
		}
		else
		{
			EmitterStateScript->SetParameter(TEXT("Inactive Response"), CreateScriptInputEnum(CascadeConvPaths::Enum_InactiveMode, TEXT("Complete (Let Particles Finish then Kill Emitter)")));
		}

		const int32 NumEmitterLoops = Required->EmitterLoops;

		// A once-looping emitter with infinite-lifetime particles set to kill-and-clear would kill those particles when its
		// single loop ends; Cascade keeps them until the system dies. Give the single loop an infinite duration so it only ends with the system.
		UParticleLODLevel* Lod = CascadeEmitter->GetLODLevel(0);
		const bool bForceInfiniteForImmortalParticles = NumEmitterLoops == 1 && Required->bKillOnCompleted
			&& Lod != nullptr && EmitterHasInfiniteLifetimeParticles(Lod);

		if (NumEmitterLoops == 0)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Behavior"), CreateScriptInputEnum(CascadeConvPaths::Enum_EmitterStateOptions, TEXT("Infinite")));
		}
		else if (NumEmitterLoops == 1)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Behavior"), CreateScriptInputEnum(CascadeConvPaths::Enum_EmitterStateOptions, TEXT("Once")));

			if (bForceInfiniteForImmortalParticles)
			{
				EmitterStateScript->SetParameter(TEXT("Loop Duration Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_InfiniteLoopDuration, TEXT("Infinite")));

				if (EmitterHasContinuousSpawning(Lod))
				{
					Emitter->Log(TEXT("Once-looping emitter with infinite-lifetime particles (kill-and-clear) was given an infinite loop duration so particles persist until the system dies. It spawns continuously, so it will keep spawning for the system's lifetime rather than Cascade's single loop duration — review the spawn settings."), ENiagaraMessageSeverity::Warning);
				}
			}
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

		if (Required->EmitterOrigin != FVector::ZeroVector)
		{
			InitializeScript->SetParameter(TEXT("Position Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_PositionInitializationMode, TEXT("Simulation Position")));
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
