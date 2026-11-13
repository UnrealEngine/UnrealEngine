// Copyright Epic Games, Inc. All Rights Reserved.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/Event/ParticleModuleEventReceiverBase.h"
#include "Particles/Event/ParticleModuleEventReceiverSpawn.h"
#include "Particles/ParticleEmitter.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSystem.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"

namespace CascadeEventConvertersPrivate
{
	struct FEventSource
	{
		UParticleEmitter* Emitter = nullptr;
		const FParticleEvent_GenerateInfo* Info = nullptr;
	};

	FString EventTypeName(EParticleEventType Type)
	{
		return StaticEnum<EParticleEventType>()->GetDisplayNameTextByValue(Type).ToString();
	}

	bool EventTypeMatches(EParticleEventType ReceiverType, EParticleEventType GeneratedType)
	{
		return ReceiverType == EPET_Any || ReceiverType == GeneratedType;
	}

	bool IsGpuEmitter(UParticleEmitter* Emitter)
	{
		const UParticleLODLevel* Lod = Emitter != nullptr ? Emitter->GetLODLevel(0) : nullptr;
		return Lod != nullptr && Lod->TypeDataModule != nullptr && Lod->TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
	}

	const UParticleLODLevel* GetEnabledLod0(const UParticleEmitter* Emitter)
	{
		const UParticleLODLevel* Lod = Emitter != nullptr && Emitter->LODLevels.Num() > 0 ? Emitter->LODLevels[0].Get() : nullptr;
		return Lod != nullptr && Lod->bEnabled ? Lod : nullptr;
	}

	TArray<FEventSource> FindEventSources(const UParticleModule* Module, FName EventName, EParticleEventType ReceiverType)
	{
		TArray<FEventSource> Sources;
		const UParticleSystem* ParticleSystem = Module->GetTypedOuter<UParticleSystem>();
		if (ParticleSystem == nullptr)
		{
			return Sources;
		}

		for (UParticleEmitter* CascadeEmitter : ParticleSystem->Emitters)
		{
			const UParticleLODLevel* Lod = GetEnabledLod0(CascadeEmitter);
			if (Lod == nullptr)
			{
				continue;
			}

			// Scan Modules rather than the EventGenerator cache, which is only filled by UpdateModuleLists.
			for (const UParticleModule* LodModule : Lod->Modules)
			{
				const UParticleModuleEventGenerator* Generator = Cast<UParticleModuleEventGenerator>(LodModule);
				if (Generator == nullptr || !Generator->bEnabled)
				{
					continue;
				}

				for (const FParticleEvent_GenerateInfo& Info : Generator->Events)
				{
					if (Info.CustomName == EventName && EventTypeMatches(ReceiverType, EParticleEventType(Info.Type)))
					{
						Sources.Add({ CascadeEmitter, &Info });
					}
				}
			}
		}
		return Sources;
	}

	bool HasEventReceiver(const UParticleModule* Module, const FParticleEvent_GenerateInfo& Info)
	{
		const UParticleSystem* ParticleSystem = Module->GetTypedOuter<UParticleSystem>();
		if (ParticleSystem == nullptr)
		{
			return false;
		}

		for (const UParticleEmitter* CascadeEmitter : ParticleSystem->Emitters)
		{
			const UParticleLODLevel* Lod = GetEnabledLod0(CascadeEmitter);
			if (Lod == nullptr)
			{
				continue;
			}

			for (const UParticleModule* LodModule : Lod->Modules)
			{
				const UParticleModuleEventReceiverBase* Receiver = Cast<UParticleModuleEventReceiverBase>(LodModule);
				if (Receiver != nullptr && Receiver->bEnabled && Receiver->EventName == Info.CustomName && EventTypeMatches(Receiver->EventGeneratorType, EParticleEventType(Info.Type)))
				{
					return true;
				}
			}
		}
		return false;
	}
}

// The receiver drives the conversion (generator + handler); the generator itself only reports what can't carry over.
class FCascadeEventGeneratorConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleEventGenerator::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeEventGeneratorConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeEventConvertersPrivate;

		UParticleModuleEventGenerator* Module = CastChecked<UParticleModuleEventGenerator>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;

		for (const FParticleEvent_GenerateInfo& Info : Module->Events)
		{
			const EParticleEventType Type = EParticleEventType(Info.Type);
			if (Info.ParticleModuleEventsToSendToGame.Num() > 0)
			{
				Emitter->Log(FString::Printf(TEXT("Event \"%ls\" (%ls) sends events to game code; send-to-game events have no Niagara equivalent."), *Info.CustomName.ToString(), *EventTypeName(Type)), ENiagaraMessageSeverity::Warning);
			}

			if (!HasEventReceiver(Module, Info))
			{
				Emitter->Log(FString::Printf(TEXT("Event \"%ls\" (%ls) has no receiver in this system and was not converted; component particle event delegates have no Niagara equivalent."), *Info.CustomName.ToString(), *EventTypeName(Type)), ENiagaraMessageSeverity::Warning);
				continue;
			}

			if (Type == EPET_Death && Info.Frequency > 1)
			{
				Emitter->Log(FString::Printf(TEXT("Death event \"%ls\" Frequency (%d) was not converted; every death generates an event."), *Info.CustomName.ToString(), Info.Frequency), ENiagaraMessageSeverity::Warning);
			}
			if (Type == EPET_Death && Info.bUseOrbitOffset)
			{
				Emitter->Log(FString::Printf(TEXT("Death event \"%ls\" Use Orbit Offset was not converted; the event uses the particle position."), *Info.CustomName.ToString()), ENiagaraMessageSeverity::Warning);
			}
		}
	}
};

class FCascadeEventReceiverSpawnConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleEventReceiverSpawn::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeEventReceiverSpawnConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;
		using namespace CascadeEventConvertersPrivate;

		UParticleModuleEventReceiverSpawn* Module = CastChecked<UParticleModuleEventReceiverSpawn>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		const FString EventName = Module->EventName.ToString();

		const TArray<FEventSource> Sources = FindEventSources(Module, Module->EventName, Module->EventGeneratorType);
		if (Sources.Num() == 0)
		{
			Emitter->Log(FString::Printf(TEXT("EventReceiver Spawn listens for \"%ls\" (%ls) but no emitter generates it; skipped."), *EventName, *EventTypeName(Module->EventGeneratorType)), ENiagaraMessageSeverity::Warning);
			return;
		}

		// Prefer a CPU source, since Niagara events can't cross to or from GPU emitters.
		const FEventSource* DeathSource = nullptr;
		for (const FEventSource& Source : Sources)
		{
			if (Source.Info->Type != EPET_Death)
			{
				Emitter->Log(FString::Printf(TEXT("EventReceiver Spawn for %ls event \"%ls\" from \"%ls\" was not converted; only Death events are supported."), *EventTypeName(EParticleEventType(Source.Info->Type)), *EventName, *Source.Emitter->EmitterName.ToString()), ENiagaraMessageSeverity::Warning);
			}
			else if (DeathSource == nullptr || (IsGpuEmitter(DeathSource->Emitter) && !IsGpuEmitter(Source.Emitter)))
			{
				DeathSource = &Source;
			}
		}

		if (DeathSource == nullptr)
		{
			return;
		}

		for (const FEventSource& Source : Sources)
		{
			if (Source.Info->Type == EPET_Death && Source.Emitter != DeathSource->Emitter)
			{
				Emitter->Log(FString::Printf(TEXT("Death event \"%ls\" is also generated by \"%ls\"; only \"%ls\" was converted."), *EventName, *Source.Emitter->EmitterName.ToString(), *DeathSource->Emitter->EmitterName.ToString()), ENiagaraMessageSeverity::Warning);
			}
		}

		const FString SourceName = DeathSource->Emitter->EmitterName.ToString();
		if (IsGpuEmitter(DeathSource->Emitter) || (Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>()))
		{
			Emitter->Log(FString::Printf(TEXT("Death event \"%ls\" from \"%ls\" was not converted; Niagara events are CPU only. Put both emitters on the CPU."), *EventName, *SourceName), ENiagaraMessageSeverity::Error);
			return;
		}

		if (Emitter->FindModuleScript(TEXT("ReceiveDeathEvent")) != nullptr)
		{
			Emitter->Log(FString::Printf(TEXT("A second EventReceiver Spawn for death event \"%ls\" was not converted; only one death event handler per emitter is supported."), *EventName), ENiagaraMessageSeverity::Warning);
			return;
		}

		// Cascade rounds a sampled SpawnCount (end counts half as likely), Niagara picks a uniform integer; curves use their range.
		ECascadeConvDistributionType DistributionType;
		ECascadeConvDistributionValueType DistributionValueType;
		GetDistributionType(Module->SpawnCount.Distribution, DistributionType, DistributionValueType);
		bool bHasRange = false;
		FVector SpawnCountMin = FVector::OneVector;
		FVector SpawnCountMax = FVector::OneVector;
		GetDistributionMinMaxValues(Module->SpawnCount.Distribution, bHasRange, SpawnCountMin, SpawnCountMax);
		if (!bHasRange)
		{
			SpawnCountMin = SpawnCountMax = FVector::OneVector;
			Emitter->Log(TEXT("EventReceiver Spawn count is a parameter; one particle is spawned per event."), ENiagaraMessageSeverity::Warning);
		}
		else if (DistributionType == ECascadeConvDistributionType::ConstCurve || DistributionType == ECascadeConvDistributionType::UniformCurve)
		{
			Emitter->Log(TEXT("EventReceiver Spawn count is a curve; converted to a random count across the curve's range."), ENiagaraMessageSeverity::Warning);
		}

		// Uniform distributions may have reversed endpoints.
		int32 MinCount = FMath::Max(0, FMath::RoundToInt(FMath::Min(SpawnCountMin.X, SpawnCountMax.X)));
		const int32 MaxCount = FMath::Max(0, FMath::RoundToInt(FMath::Max(SpawnCountMin.X, SpawnCountMax.X)));
		if (MaxCount == 0)
		{
			Emitter->Log(FString::Printf(TEXT("EventReceiver Spawn for \"%ls\" spawns zero particles; skipped."), *EventName), ENiagaraMessageSeverity::Warning);
			return;
		}
		if (MinCount == 0)
		{
			// Niagara drops zero-count events from the spawn list, which misaligns the event data read by later spawns.
			MinCount = 1;
			Emitter->Log(FString::Printf(TEXT("EventReceiver Spawn count for \"%ls\" can be zero; converted with a minimum of one particle per event."), *EventName), ENiagaraMessageSeverity::Warning);
		}

		FCascadeConvEventHandlerAddAction EventProps;
		EventProps.Mode = ECascadeConvEventHandlerAddMode::AddEventAndEventGenerator;
		EventProps.ExecutionMode = EScriptExecutionMode::SpawnedParticles;
		EventProps.SpawnNumber = MaxCount;
		EventProps.MaxEventsPerFrame = 0;
		EventProps.SourceEventName = TEXT("DeathEvent");
		EventProps.bRandomSpawnNumber = MinCount != MaxCount;
		EventProps.MinSpawnNumber = MinCount;
		EventProps.AddEventGeneratorOptions.SourceEmitterName = DeathSource->Emitter->EmitterName;
		EventProps.AddEventGeneratorOptions.EventGeneratorScriptAssetData = CreateAssetData(CascadeConvPaths::Script_GenerateDeathEvent);
		Emitter->AddEventHandler(EventProps);

		// Cascade seeds position/velocity from the event before spawn modules run, so add the event on top of the spawn script result.
		// In Output mode the module writes position to Output.<Module>.Vector_1 and velocity to Vector_2.
		UCascadeConvScriptContext* ReceiveScript = Emitter->FindOrAddModuleEventScript(TEXT("ReceiveDeathEvent"), FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_ReceiveDeathEvent)), EventProps);
		ReceiveScript->SetParameter(TEXT("Position (Vector 1)"), CreateScriptInputEnum(CascadeConvPaths::Enum_AttributeSamplingApplyOutput, TEXT("Output")));
		ReceiveScript->SetParameter(TEXT("Velocity (Vector 2)"), CreateScriptInputEnum(CascadeConvPaths::Enum_AttributeSamplingApplyOutput, TEXT("Output")));

		// ForceSpawn seeds the event (or component) location without EmitterOrigin, so remove the origin offset the spawn script added.
		UCascadeConvScriptInput* PositionOffset = nullptr;
		if (!Module->bUsePSysLocation)
		{
			UCascadeConvScriptContext* SimPositionScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
			SimPositionScript->SetParameter(TEXT("Input Position"), CreateScriptInputLinkedParameter(TEXT("Engine.Emitter.SimulationPosition"), ECascadeConvScriptInputType::Position));

			UCascadeConvScriptContext* OffsetScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
			OffsetScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(ReceiveScript->MakeModuleOutputParameter(TEXT("Output"), TEXT("Vector_1")), ECascadeConvScriptInputType::Vec3));
			OffsetScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(SimPositionScript, ECascadeConvScriptInputType::Vec3));
			PositionOffset = CreateScriptInputDynamic(OffsetScript, ECascadeConvScriptInputType::Vec3);
		}

		if (Args.RequiredModule != nullptr && Args.RequiredModule->EmitterOrigin != FVector::ZeroVector)
		{
			UCascadeConvScriptInput* RemoveOrigin = Utils::TransformLocalToSimulation(CreateScriptInputVector(-Args.RequiredModule->EmitterOrigin));
			if (PositionOffset != nullptr)
			{
				UCascadeConvScriptContext* CombineScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
				CombineScript->SetParameter(TEXT("A"), PositionOffset);
				CombineScript->SetParameter(TEXT("B"), RemoveOrigin);
				PositionOffset = CreateScriptInputDynamic(CombineScript, ECascadeConvScriptInputType::Vec3);
			}
			else
			{
				PositionOffset = RemoveOrigin;
			}
		}

		if (PositionOffset != nullptr)
		{
			UCascadeConvScriptContext* PositionScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVectorToPosition)));
			PositionScript->SetParameter(TEXT("Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
			PositionScript->SetParameter(TEXT("Vector"), PositionOffset);
			Emitter->SetParameterDirectly(TEXT("Particles.Position"), CreateScriptInputDynamic(PositionScript, ECascadeConvScriptInputType::Position), EventProps);
		}

		if (Module->bInheritVelocity)
		{
			UCascadeConvScriptInput* EventVelocity = CreateScriptInputLinkedParameter(ReceiveScript->MakeModuleOutputParameter(TEXT("Output"), TEXT("Vector_2")), ECascadeConvScriptInputType::Vec3);
			if (!DistributionAlwaysEqualsFloat(Module->InheritVelocityScale.Distribution, 1.0f))
			{
				GetDistributionType(Module->InheritVelocityScale.Distribution, DistributionType, DistributionValueType);
				if (DistributionType != ECascadeConvDistributionType::Const)
				{
					Emitter->Log(TEXT("EventReceiver Spawn Inherit Velocity Scale is not constant; it is evaluated per particle at the receiving emitter's age rather than once per event at the source emitter's time."), ENiagaraMessageSeverity::Warning);
				}
				UCascadeConvScriptContext* ScaleScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVector)));
				ScaleScript->SetParameter(TEXT("A"), EventVelocity);
				ScaleScript->SetParameter(TEXT("B"), CreateScriptInputForDistribution(Module->InheritVelocityScale.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
				EventVelocity = CreateScriptInputDynamic(ScaleScript, ECascadeConvScriptInputType::Vec3);
			}

			UCascadeConvScriptContext* VelocityScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_AddVector)));
			VelocityScript->SetParameter(TEXT("A"), CreateScriptInputLinkedParameter(TEXT("Particles.Velocity"), ECascadeConvScriptInputType::Vec3));
			VelocityScript->SetParameter(TEXT("B"), EventVelocity);
			Emitter->SetParameterDirectly(TEXT("Particles.Velocity"), CreateScriptInputDynamic(VelocityScript, ECascadeConvScriptInputType::Vec3), EventProps);

			// Cascade always integrates velocity; the receiver may have no velocity module to add the solver.
			Emitter->FindOrAddModuleScript(TEXT("SolveForcesAndVelocity"), FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)), ECascadeConvScriptExecutionCategory::ParticleUpdate);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeEventGeneratorConverter()
{
	return MakeUnique<FCascadeEventGeneratorConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeEventReceiverSpawnConverter()
{
	return MakeUnique<FCascadeEventReceiverSpawnConverter>();
}
