// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Color/ParticleModuleColor.h"
#include "Particles/Color/ParticleModuleColorOverLife.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/Size/ParticleModuleSize.h"
#include "Particles/TypeData/ParticleModuleTypeDataAnimTrail.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"
#include "Particles/TypeData/ParticleModuleTypeDataRibbon.h"

namespace CascadeDefaultEmitterPropertiesConverterPrivate
{
	bool HasEnabledModule(const UParticleLODLevel* Lod, const UClass* ModuleClass)
	{
		return Lod != nullptr && Lod->Modules.ContainsByPredicate([ModuleClass](const UParticleModule* Module) { return Module != nullptr && Module->bEnabled && Module->IsA(ModuleClass); });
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

		// Event-handler spawns ignore SpawnCountScale, matching Cascade's unscaled ForceSpawn.
		if (const int32 NumOverrides = Emitter->SetQualityLevelSpawnRateScale(CascadeEmitter->QualityLevelSpawnRateScale); NumOverrides > 0)
		{
			Emitter->Log(FString::Printf(TEXT("QualityLevelSpawnRateScale (%g) converted to %d per-quality-level spawn count scale overrides, assuming Niagara quality levels match EffectsQuality and reference level %d."), CascadeEmitter->QualityLevelSpawnRateScale, NumOverrides, Utils::GetQualityLevelSpawnRateScaleReferenceLevel()), ENiagaraMessageSeverity::Info, true);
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
		// Cascade ribbon and anim trail spawning seed particles at the component location, ignoring EmitterOrigin.
		const UParticleLODLevel* OriginLod = CascadeEmitter->GetLODLevel(0);
		const UParticleModuleTypeDataBase* OriginTypeData = OriginLod != nullptr ? OriginLod->TypeDataModule.Get() : nullptr;
		const bool bTrailTypeData = OriginTypeData != nullptr && (OriginTypeData->IsA<UParticleModuleTypeDataRibbon>() || OriginTypeData->IsA<UParticleModuleTypeDataAnimTrail>());
		if (Required->EmitterOrigin != FVector::ZeroVector && !bTrailTypeData)
		{
			// UsePositionOffset is Position Offset's inline edit condition; setting the switch directly doesn't enable it.
			InitializeScript->SetParameter(TEXT("Position Offset"), CreateScriptInputVector(Required->EmitterOrigin), true, true);
			InitializeScript->SetParameter(TEXT("Position Offset Coordinate Space"), CreateScriptInputEnum(CascadeConvPaths::Enum_CoordinateSpace, TEXT("Local")));
		}

		// Particle state.
		UCascadeConvScriptContext* ParticleStateScript = Emitter->FindOrAddModuleScript(
			TEXT("ParticleState"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ParticleState), FCascadeConvScriptVersion(1, 2)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);

		ApplyCascadeParticleDefaults(CascadeEmitter, Required, Emitter, InitializeScript, ParticleStateScript);
	}

private:
	// Cascade zero-initialises particles (FParticleEmitterInstance::PreSpawn), so attributes no module sets start at zero.
	void ApplyCascadeParticleDefaults(UParticleEmitter* CascadeEmitter, UParticleModuleRequired* Required, UCascadeConvEmitterContext* Emitter, UCascadeConvScriptContext* InitializeScript, UCascadeConvScriptContext* ParticleStateScript)
	{
		using namespace CascadeConv;
		using namespace CascadeDefaultEmitterPropertiesConverterPrivate;

		const UParticleLODLevel* Lod = CascadeEmitter->GetLODLevel(0);

		if (!HasEnabledModule(Lod, UParticleModuleSize::StaticClass()))
		{
			const UParticleModuleTypeDataBase* TypeData = Lod != nullptr ? Lod->TypeDataModule.Get() : nullptr;
			if (TypeData != nullptr && TypeData->IsA<UParticleModuleTypeDataMesh>())
			{
				InitializeScript->SetParameter(TEXT("Mesh Scale Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_SizeScaleMode, TEXT("Non-Uniform")));
				InitializeScript->SetParameter(TEXT("Mesh Scale"), CreateScriptInputVector(FVector::ZeroVector));
			}
			else if (TypeData != nullptr && (TypeData->IsA<UParticleModuleTypeDataRibbon>() || TypeData->IsA<UParticleModuleTypeDataBeam2>() || TypeData->IsA<UParticleModuleTypeDataAnimTrail>()))
			{
				InitializeScript->SetParameter(TEXT("Ribbon Width Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_UnsetDirectSet, TEXT("Direct Set")));
				InitializeScript->SetParameter(TEXT("Ribbon Width"), CreateScriptInputFloat(0.0f));
			}
			else
			{
				InitializeScript->SetParameter(TEXT("Sprite Size Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_SizeScaleMode, TEXT("Non-Uniform")));
				InitializeScript->SetParameter(TEXT("Sprite Size"), CreateScriptInputVec2(FVector2D::ZeroVector));
			}
		}

		if (!HasEnabledModule(Lod, UParticleModuleColor::StaticClass()) && !HasEnabledModule(Lod, UParticleModuleColorOverLife::StaticClass()))
		{
			UCascadeConvScriptContext* ColorScript = Emitter->FindOrAddModuleScript(
				TEXT("InitialColor"),
				FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_Color)),
				ECascadeConvScriptExecutionCategory::ParticleSpawn
			);
			ColorScript->SetParameter(TEXT("Color"), CreateScriptInputLinearColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f)));
		}

		// Without a Lifetime module Cascade particles never age, so they live until the emitter is killed.
		if (!HasEnabledModule(Lod, UParticleModuleLifetime::StaticClass()))
		{
			ParticleStateScript->SetParameter(TEXT("Kill Particles When Lifetime Has Elapsed"), CreateScriptInputBool(false));
			ParticleStateScript->SetParameter(TEXT("Let Infinitely Lived Particles Die When Emitter Deactivates"), CreateScriptInputBool(Required->bKillOnDeactivate));
		}
	}
};

TUniquePtr<IFXEmitterPropertiesConverter> CascadeConvFactories::MakeDefaultEmitterPropertiesConverter()
{
	return MakeUnique<FCascadeDefaultEmitterPropertiesConverter>();
}
