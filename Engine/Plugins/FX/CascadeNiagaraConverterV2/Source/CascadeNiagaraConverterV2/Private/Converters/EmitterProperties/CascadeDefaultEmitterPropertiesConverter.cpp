// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionFloatParameterBase.h"
#include "Particles/Color/ParticleModuleColor.h"
#include "Particles/Color/ParticleModuleColorOverLife.h"
#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/Event/ParticleModuleEventReceiverSpawn.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Size/ParticleModuleSize.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Spawn/ParticleModuleSpawnPerUnit.h"
#include "Particles/TypeData/ParticleModuleTypeDataAnimTrail.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"
#include "Particles/TypeData/ParticleModuleTypeDataRibbon.h"

namespace CascadeDefaultEmitterPropertiesConverterPrivate
{
	bool HasEnabledModule(const UParticleLODLevel* Lod, const UClass* ModuleClass)
	{
		return Lod != nullptr && Lod->Modules.ContainsByPredicate([ModuleClass](const UParticleModule* Module) { return Module != nullptr && Module->bEnabled && Module->IsA(ModuleClass); });
	}

	constexpr float UnboundedTime = TNumericLimits<float>::Max();
	constexpr int32 MaxEventChainDepth = 8;

	// Events reach the receiver a frame after they are generated.
	constexpr float LastEventGrace = 0.25f;

	// A parameter can be set to anything at runtime, whatever its fallback range says.
	bool CanBeNonZero(const FRawDistributionFloat& Distribution)
	{
		const UDistributionFloat* Values = Distribution.Distribution;
		if (Values == nullptr || Values->IsA<UDistributionFloatParameterBase>())
		{
			return true;
		}
		float Min = 0.0f;
		float Max = 0.0f;
		Values->GetOutRange(Min, Max);
		return Min != 0.0f || Max != 0.0f;
	}

	bool SpawnsOnItsOwn(const UParticleLODLevel* Lod)
	{
		const UParticleModuleSpawn* SpawnModule = Lod != nullptr ? Lod->SpawnModule.Get() : nullptr;
		if (SpawnModule != nullptr && SpawnModule->bProcessSpawnRate && CanBeNonZero(SpawnModule->Rate) && CanBeNonZero(SpawnModule->RateScale))
		{
			return true;
		}
		if (SpawnModule != nullptr && SpawnModule->bProcessBurstList && CanBeNonZero(SpawnModule->BurstScale) && SpawnModule->BurstList.ContainsByPredicate([](const FParticleBurst& Burst) { return Burst.Count > 0; }))
		{
			return true;
		}
		return HasEnabledModule(Lod, UParticleModuleSpawnPerUnit::StaticClass());
	}

	bool SpawnsOnlyInBursts(const UParticleLODLevel* Lod)
	{
		const UParticleModuleSpawn* SpawnModule = Lod != nullptr ? Lod->SpawnModule.Get() : nullptr;
		if (SpawnModule == nullptr || !SpawnModule->bProcessBurstList || !SpawnModule->BurstList.ContainsByPredicate([](const FParticleBurst& Burst) { return Burst.Count > 0; }))
		{
			return false;
		}
		const bool bSpawnsAtRate = SpawnModule->bProcessSpawnRate && CanBeNonZero(SpawnModule->Rate) && CanBeNonZero(SpawnModule->RateScale);
		return !bSpawnsAtRate && !HasEnabledModule(Lod, UParticleModuleSpawnPerUnit::StaticClass());
	}

	bool IsEventOnlyReceiver(const UParticleLODLevel* Lod)
	{
		return HasEnabledModule(Lod, UParticleModuleEventReceiverSpawn::StaticClass()) && !SpawnsOnItsOwn(Lod);
	}

	// Cascade only loops a positive duration (Tick_EmitterTimeSetup; legacy emitter time ignores tiny ones), so a zero
	// duration runs one endless loop. A ranged duration picks within [Low, Max], so a zero Max never loops either.
	bool NeverLoops(const UParticleModuleRequired* Required)
	{
		const float NeverLoopsDuration = Required->bUseLegacyEmitterTime ? UE_KINDA_SMALL_NUMBER : 0.0f;
		return Required->EmitterDuration <= NeverLoopsDuration;
	}

	float GetLoopsEndTime(const UParticleModuleRequired* Required)
	{
		if (Required == nullptr || Required->EmitterLoops <= 0 || NeverLoops(Required))
		{
			return UnboundedTime;
		}
		const float Loops = float(Required->EmitterLoops);
		const UParticleSystem* CascadeSystem = Required->GetTypedOuter<UParticleSystem>();
		const float SystemDelay = CascadeSystem == nullptr ? 0.0f : CascadeSystem->bUseDelayRange ? FMath::Max(CascadeSystem->Delay, CascadeSystem->DelayLow) : CascadeSystem->Delay;
		const float Delay = Required->EmitterDelay + SystemDelay;
		return Required->bDelayFirstLoopOnly ? Delay + Required->EmitterDuration * Loops : (Delay + Required->EmitterDuration) * Loops;
	}

	// Cascade adds the lifetimes of stacked Lifetime modules; with none, or a total of zero, particles never age. A
	// parameter's range is only its fallback, so a parameter lifetime has no known bound. A one-trail ribbon's particles take its
	// first Lifetime module's value alone, enabled or not, and a missing or zero one is a second.
	float GetMaxLifetime(const UParticleLODLevel* Lod)
	{
		if (CascadeConv::Utils::SharesCascadeTrailLifetimeAndSize(Lod->TypeDataModule))
		{
			const TObjectPtr<UParticleModule>* FirstLifetime = Lod->Modules.FindByPredicate([](const UParticleModule* Module)
			{
				return Module != nullptr && Module->IsA<UParticleModuleLifetime>();
			});
			UParticleModuleLifetime* TrailLifetime = FirstLifetime != nullptr ? CastChecked<UParticleModuleLifetime>(*FirstLifetime) : nullptr;
			if (TrailLifetime != nullptr && TrailLifetime->Lifetime.Distribution != nullptr && TrailLifetime->Lifetime.Distribution->IsA<UDistributionFloatParameterBase>())
			{
				return UnboundedTime;
			}
			float MinTrailLifetime = 0.0f;
			float MaxTrailLifetime = 0.0f;
			if (TrailLifetime != nullptr && TrailLifetime->Lifetime.Distribution != nullptr)
			{
				TrailLifetime->Lifetime.GetOutRange(MinTrailLifetime, MaxTrailLifetime);
			}
			const float LongestSampled = MaxTrailLifetime > 0.0f ? FMath::Max(MaxTrailLifetime, 0.001f) : 1.0f;
			return MinTrailLifetime > 0.0f ? LongestSampled : FMath::Max(LongestSampled, 1.0f);
		}

		float Total = 0.0f;
		for (UParticleModule* Module : Lod->Modules)
		{
			UParticleModuleLifetime* Lifetime = Cast<UParticleModuleLifetime>(Module);
			if (Lifetime == nullptr || !Lifetime->bEnabled)
			{
				continue;
			}
			if (Lifetime->Lifetime.Distribution != nullptr && Lifetime->Lifetime.Distribution->IsA<UDistributionFloatParameterBase>())
			{
				return UnboundedTime;
			}
			Total += Lifetime->GetMaxLifetime();
		}
		return Total > 0.0f ? Total : UnboundedTime;
	}

	const UParticleLODLevel* GetLod0(const UParticleEmitter* CascadeEmitter)
	{
		return CascadeEmitter != nullptr && CascadeEmitter->LODLevels.Num() > 0 ? CascadeEmitter->LODLevels[0].Get() : nullptr;
	}

	float GetLastEventTime(const UParticleEmitter* Receiver, int32 Depth);

	float GetLastSpawnTime(const UParticleEmitter* CascadeEmitter, const UParticleLODLevel* Lod, int32 Depth)
	{
		const float LoopsEnd = GetLoopsEndTime(Lod->RequiredModule);
		if (LoopsEnd == UnboundedTime || !IsEventOnlyReceiver(Lod))
		{
			return LoopsEnd;
		}
		return FMath::Max(LoopsEnd, GetLastEventTime(CascadeEmitter, Depth + 1));
	}

	// When the last event a receiver converts can arrive, from system start; negative when no source can send one.
	float GetLastEventTime(const UParticleEmitter* Receiver, int32 Depth)
	{
		const UParticleSystem* ParticleSystem = Receiver->GetTypedOuter<UParticleSystem>();
		const UParticleLODLevel* ReceiverLod = GetLod0(Receiver);
		if (Depth > MaxEventChainDepth || ParticleSystem == nullptr || ReceiverLod == nullptr)
		{
			return UnboundedTime;
		}

		float LastEventTime = -1.0f;
		for (const UParticleModule* ReceiverModule : ReceiverLod->Modules)
		{
			const UParticleModuleEventReceiverSpawn* EventReceiver = Cast<UParticleModuleEventReceiverSpawn>(ReceiverModule);
			if (EventReceiver == nullptr || !EventReceiver->bEnabled)
			{
				continue;
			}

			for (const UParticleEmitter* SourceEmitter : ParticleSystem->Emitters)
			{
				const UParticleLODLevel* SourceLod = GetLod0(SourceEmitter);
				if (SourceLod == nullptr || !SourceLod->bEnabled || (SourceLod->TypeDataModule != nullptr && SourceLod->TypeDataModule->IsA<UParticleModuleTypeDataGpu>()))
				{
					continue;
				}

				for (const UParticleModule* SourceModule : SourceLod->Modules)
				{
					const UParticleModuleEventGenerator* Generator = Cast<UParticleModuleEventGenerator>(SourceModule);
					if (Generator == nullptr || !Generator->bEnabled)
					{
						continue;
					}

					for (const FParticleEvent_GenerateInfo& Info : Generator->Events)
					{
						const bool bTypeMatches = EventReceiver->EventGeneratorType == EPET_Any || EventReceiver->EventGeneratorType == Info.Type;
						if (Info.CustomName != EventReceiver->EventName || !bTypeMatches || (Info.Type != EPET_Spawn && Info.Type != EPET_Death && Info.Type != EPET_Burst))
						{
							continue;
						}

						float EventTime = GetLastSpawnTime(SourceEmitter, SourceLod, Depth);
						if (Info.Type == EPET_Death && EventTime != UnboundedTime)
						{
							const float MaxLifetime = GetMaxLifetime(SourceLod);
							EventTime = MaxLifetime == UnboundedTime ? UnboundedTime : EventTime + MaxLifetime;
						}
						LastEventTime = FMath::Max(LastEventTime, EventTime);
					}
				}
			}
		}
		return LastEventTime;
	}
}

class FCascadeDefaultEmitterPropertiesConverter : public IFXEmitterPropertiesConverter
{
public:
	virtual void Convert(UParticleEmitter* CascadeEmitter, UParticleModuleRequired* Required, UCascadeConvEmitterContext* Emitter) override
	{
		using namespace CascadeConv;
		using namespace CascadeDefaultEmitterPropertiesConverterPrivate;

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
			Emitter->Log(TEXT("Emitter significance (SignificanceLevel / bDisableWhenInsignficant) has no per-emitter Niagara equivalent and was skipped."), ENiagaraMessageSeverity::Info);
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

		int32 NumEmitterLoops = Required->EmitterLoops;
		float EventLoopDuration = -1.0f;

		// Cascade spawns from events on an emitter whose loops are done, but a completed Niagara emitter handles no events.
		// Run until the sources' last event, so the system still completes when they do.
		const UParticleLODLevel* StateLod = CascadeEmitter->GetLODLevel(0);
		if (NumEmitterLoops > 0 && HasEnabledModule(StateLod, UParticleModuleEventReceiverSpawn::StaticClass()))
		{
			if (SpawnsOnItsOwn(StateLod))
			{
				Emitter->Log(FString::Printf(TEXT("Emitter spawns from events and on its own with Emitter Loops (%d); it stops spawning from events once its loops end, while Cascade kept spawning from them."), Required->EmitterLoops), ENiagaraMessageSeverity::Warning);
			}
			else
			{
				const float LastEventTime = GetLastEventTime(CascadeEmitter, 0);
				if (LastEventTime == UnboundedTime)
				{
					NumEmitterLoops = 0;
					Emitter->Log(FString::Printf(TEXT("Emitter Loops (%d) converted to infinite looping: the emitter only spawns from events, which Cascade keeps spawning after its loops end, and its event sources never finish."), Required->EmitterLoops), ENiagaraMessageSeverity::Info, true);
				}
				else if (LastEventTime + LastEventGrace > GetLoopsEndTime(Required))
				{
					NumEmitterLoops = 1;
					EventLoopDuration = LastEventTime + LastEventGrace;
					Emitter->Log(FString::Printf(TEXT("Emitter Loops (%d) converted to one %g second loop: the emitter only spawns from events, which Cascade keeps spawning after its loops end, until its sources' last event."), Required->EmitterLoops, EventLoopDuration), ENiagaraMessageSeverity::Info, true);
				}
			}
		}

		// A zero Niagara loop duration would restart, re-firing bursts, every frame.
		const bool bNeverLoops = EventLoopDuration < 0.0f && NeverLoops(Required);
		if (bNeverLoops)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Behavior"), CreateScriptInputEnum(CascadeConvPaths::Enum_EmitterStateOptions, TEXT("Once")));
			EmitterStateScript->SetParameter(TEXT("Loop Duration Mode"), CreateScriptInputEnum(CascadeConvPaths::Enum_InfiniteLoopDuration, TEXT("Infinite")));
		}
		else if (NumEmitterLoops == 0)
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

		if (EventLoopDuration >= 0.0f)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Duration"), CreateScriptInputFloat(EventLoopDuration));
		}
		else if (!bNeverLoops && Required->bEmitterDurationUseRange)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Duration"), CreateScriptInputRandomRangeFloat(Required->EmitterDurationLow, Required->EmitterDuration));
		}
		else if (!bNeverLoops)
		{
			EmitterStateScript->SetParameter(TEXT("Loop Duration"), CreateScriptInputFloat(Required->EmitterDuration));
		}

		EmitterStateScript->SetParameter(TEXT("Recalculate Duration Each Loop"), CreateScriptInputBool(Required->bDurationRecalcEachLoop));

		// Cascade adds the system's delay to every emitter's delay on every loop.
		const UParticleSystem* CascadeSystem = CascadeEmitter->GetTypedOuter<UParticleSystem>();
		const bool bRandomSystemDelay = Utils::HasRandomSystemDelay(CascadeSystem);
		const float SystemDelay = CascadeSystem != nullptr && !bRandomSystemDelay ? CascadeSystem->Delay : 0.0f;
		UCascadeConvScriptInput* LoopDelay = Required->bEmitterDelayUseRange ? CreateScriptInputRandomRangeFloat(Required->EmitterDelayLow + SystemDelay, Required->EmitterDelay + SystemDelay) : CreateScriptInputFloat(Required->EmitterDelay + SystemDelay);
		if (bRandomSystemDelay)
		{
			UCascadeConvScriptContext* AddScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddFloats)));
			AddScript->SetParameter(TEXT("A"), LoopDelay);
			AddScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(CascadeConvPaths::Attr_CascadeSystemDelay.ToString(), ECascadeConvScriptInputType::Float));
			LoopDelay = CreateScriptInputDynamic(AddScript, ECascadeConvScriptInputType::Float);
		}
		EmitterStateScript->SetParameter(TEXT("Loop Delay"), LoopDelay, true, true);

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

		ApplyCascadeParticleDefaults(CascadeEmitter, Required, NumEmitterLoops, Emitter, InitializeScript, ParticleStateScript);
		ApplyCascadeSpawnAndDeathFrames(CascadeEmitter->GetLODLevel(0), Emitter, ParticleStateScript);
	}

private:
	// Applies to CPU sprite and mesh emitters; trails, beams and GPU particles spawn and die through their own Cascade paths.
	void ApplyCascadeSpawnAndDeathFrames(const UParticleLODLevel* Lod, UCascadeConvEmitterContext* Emitter, UCascadeConvScriptContext* ParticleStateScript)
	{
		using namespace CascadeConv;
		using namespace CascadeDefaultEmitterPropertiesConverterPrivate;

		const UParticleModuleTypeDataBase* TypeData = Lod != nullptr ? Lod->TypeDataModule.Get() : nullptr;
		if (Lod == nullptr || (TypeData != nullptr && !TypeData->IsA<UParticleModuleTypeDataMesh>()))
		{
			return;
		}

		// Cascade burst particles start at their burst's age with no update in their spawn frame.
		if (SpawnsOnlyInBursts(Lod))
		{
			Emitter->SetInterpolatedSpawnMode(ENiagaraInterpolatedSpawnMode::RunUpdateScript);
		}

		if (!HasEnabledModule(Lod, UParticleModuleLifetime::StaticClass()))
		{
			return;
		}

		// Cascade kills at the start of its tick, before ageing, so a particle is drawn for one frame past its lifetime.
		ParticleStateScript->SetParameter(TEXT("Kill Particles When Lifetime Has Elapsed"), CreateScriptInputBool(false));

		UCascadeConvScriptContext* LifetimePlusFrameScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddFloats)));
		LifetimePlusFrameScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.Lifetime"), ECascadeConvScriptInputType::Float));
		LifetimePlusFrameScript->SetParameter(TEXT("B"), CreateScriptInputLinkedParameter(TEXT("Engine.DeltaTime"), ECascadeConvScriptInputType::Float));

		UCascadeConvScriptContext* CompareScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SetBoolByFloatComparison)));
		CompareScript->SetParameter(TEXT("ComparisonType"), CreateScriptInputEnum(CascadeConvPaths::Enum_BooleanLogicOps, TEXT("Greater Than")));
		CompareScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.Age"), ECascadeConvScriptInputType::Float));
		CompareScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(LifetimePlusFrameScript, ECascadeConvScriptInputType::Float));

		UCascadeConvScriptContext* KillScript = Emitter->FindOrAddModuleScript(
			TEXT("CascadeLifetimeKill"),
			FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_KillParticles)),
			ECascadeConvScriptExecutionCategory::ParticleUpdate);
		KillScript->SetParameter(TEXT("Kill Particles"), CreateScriptInputDynamic(CompareScript, ECascadeConvScriptInputType::Bool));
	}

	// Cascade zero-initialises particles (FParticleEmitterInstance::PreSpawn), so attributes no module sets start at zero.
	void ApplyCascadeParticleDefaults(UParticleEmitter* CascadeEmitter, UParticleModuleRequired* Required, int32 NumEmitterLoops, UCascadeConvEmitterContext* Emitter, UCascadeConvScriptContext* InitializeScript, UCascadeConvScriptContext* ParticleStateScript)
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

		// Without a Lifetime module Cascade particles never age, so they live until the emitter is killed. A one-trail ribbon's
		// particles all take the lifetime of its first Lifetime module, enabled or not, as GetParticleLifetimeAndSize reads
		// SpawnModules, which keeps disabled modules; the trail module turns a missing or zero one into the default second.
		const UParticleModuleTypeDataBase* LodTypeData = Lod != nullptr ? Lod->TypeDataModule.Get() : nullptr;
		const bool bHasLifetimeModule = HasEnabledModule(Lod, UParticleModuleLifetime::StaticClass());
		if (Lod != nullptr && Utils::SharesCascadeTrailLifetimeAndSize(LodTypeData))
		{
			const TObjectPtr<UParticleModule>* FirstLifetime = Lod->Modules.FindByPredicate([](const UParticleModule* Module)
			{
				return Module != nullptr && Module->IsA<UParticleModuleLifetime>();
			});
			UDistribution* LifetimeDistribution = FirstLifetime != nullptr ? CastChecked<UParticleModuleLifetime>(*FirstLifetime)->Lifetime.Distribution.Get() : nullptr;
			// Parameter distributions derive from the constant one but read the component's value.
			const UDistributionFloatConstant* ConstantLifetime = LifetimeDistribution != nullptr && !LifetimeDistribution->IsA<UDistributionFloatParameterBase>() ? Cast<UDistributionFloatConstant>(LifetimeDistribution) : nullptr;
			if (LifetimeDistribution == nullptr || ConstantLifetime != nullptr)
			{
				// Every particle gets the same lifetime anyway, so it needs no latch.
				const float Lifetime = ConstantLifetime != nullptr ? ConstantLifetime->Constant : 0.0f;
				InitializeScript->SetParameter(TEXT("Lifetime"), CreateScriptInputFloat(Lifetime > 0.0f ? FMath::Max(Lifetime, 0.001f) : 1.0f));
			}
			else
			{
				Utils::FindOrAddCascadeTrailShared(Emitter)->SetParameter(TEXT("FirstLifetime"), CreateScriptInputForDistribution(LifetimeDistribution, CascadeConvPaths::Attr_EmitterLoopedAge));
				InitializeScript->SetParameter(TEXT("Lifetime"), CreateScriptInputLinkedParameter(TEXT("Emitter.CascadeTrailLifetime"), ECascadeConvScriptInputType::Float));
			}
		}
		else if (!bHasLifetimeModule)
		{
			// Cascade keeps them past the emitter's last loop, but the deactivation option also kills them when the loops end. Deactivating
			// the component still kills them: bKillOnDeactivate sets the system's Inactive Response to Kill.
			const bool bGpuEmitter = LodTypeData != nullptr && LodTypeData->IsA<UParticleModuleTypeDataGpu>();
			Utils::MakeParticlesImmortal(Emitter, ParticleStateScript, Required->bKillOnDeactivate && NumEmitterLoops == 0, bGpuEmitter);
		}
	}
};

TUniquePtr<IFXEmitterPropertiesConverter> CascadeConvFactories::MakeDefaultEmitterPropertiesConverter()
{
	return MakeUnique<FCascadeDefaultEmitterPropertiesConverter>();
}
