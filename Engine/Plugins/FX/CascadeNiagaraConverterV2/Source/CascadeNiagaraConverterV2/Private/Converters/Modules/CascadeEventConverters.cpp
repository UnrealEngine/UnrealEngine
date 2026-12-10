// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Conversion/CascadeNiagaraConverterPaths.h"
#include "Conversion/CascadeNiagaraDistributions.h"
#include "Conversion/CascadeNiagaraScriptInputs.h"
#include "Conversion/CascadeNiagaraUtils.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraDataInterfaceCascadeEvents.h"
#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/Event/ParticleModuleEventReceiverBase.h"
#include "Particles/Event/ParticleModuleEventReceiverKillParticles.h"
#include "Particles/Event/ParticleModuleEventReceiverSpawn.h"
#include "Particles/Location/ParticleModuleLocationBoneSocket.h"
#include "Particles/Location/ParticleModuleLocationEmitter.h"
#include "Particles/Location/ParticleModuleLocationSkelVertSurface.h"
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

	// Collision and Blueprint events aren't converted, so receivers of them never reach the interface.
	ECascadeEventType ToCascadeEventType(EParticleEventType Type)
	{
		switch (Type)
		{
		case EPET_Spawn:
			return ECascadeEventType::Spawn;
		case EPET_Death:
			return ECascadeEventType::Death;
		case EPET_Burst:
			return ECascadeEventType::Burst;
		default:
			return ECascadeEventType::Any;
		}
	}

	bool IsConvertedEventType(EParticleEventType Type)
	{
		return Type == EPET_Death || Type == EPET_Spawn || Type == EPET_Burst;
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

	bool HasPositionSetter(const FFXModuleConverterArgs& Args)
	{
		for (const UParticleModule* Module : Args.AllModules)
		{
			if (Module != nullptr && Module->bEnabled && (Module->IsA<UParticleModuleLocationEmitter>() || Module->IsA<UParticleModuleLocationBoneSocket>() || Module->IsA<UParticleModuleLocationSkelVertSurface>()))
			{
				return true;
			}
		}
		return false;
	}

	// A Cascade setter that finds its source replaces the seeded event position; the handler runs too late to see that.
	UCascadeConvScriptInput* RecordPositionSetterResult(UCascadeConvEmitterContext& Emitter)
	{
		using namespace CascadeConv;

		// Finalize puts the first Keeps set above the setters, and Pre and the second Keeps set around each setter.
		const FString KeepsName = CascadeConvPaths::Attr_CascadeEventKeepsPosition.ToString();
		Emitter.SetParameterDirectly(KeepsName, CreateScriptInputFloat(1.0f), ECascadeConvScriptExecutionCategory::ParticleSpawn);

		const FString PreSetterName = CascadeConvPaths::Attr_CascadeEventPreSetterPosition.ToString();
		Emitter.SetParameterDirectly(PreSetterName, CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position), ECascadeConvScriptExecutionCategory::ParticleSpawn);

		UCascadeConvScriptContext* PositionScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
		PositionScript->SetParameter(TEXT("Input Position"), CreateScriptInputLinkedParameter(TEXT("Particles.Position"), ECascadeConvScriptInputType::Position));
		UCascadeConvScriptContext* PreSetterScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_PosToVec)));
		PreSetterScript->SetParameter(TEXT("Input Position"), CreateScriptInputLinkedParameter(PreSetterName, ECascadeConvScriptInputType::Position));
		UCascadeConvScriptContext* MoveScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SubtractVector)));
		MoveScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(PositionScript, ECascadeConvScriptInputType::Vec3));
		MoveScript->SetParameter(TEXT("B"), CreateScriptInputDynamic(PreSetterScript, ECascadeConvScriptInputType::Vec3));
		UCascadeConvScriptContext* DistanceScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_VectorLengthSafe)));
		DistanceScript->SetParameter(TEXT("Vector"), CreateScriptInputDynamic(MoveScript, ECascadeConvScriptInputType::Vec3));

		UCascadeConvScriptContext* MovedScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_SetBoolByFloatComparison)));
		MovedScript->SetParameter(TEXT("A"), CreateScriptInputDynamic(DistanceScript, ECascadeConvScriptInputType::Float));
		MovedScript->SetParameter(TEXT("ComparisonType"), CreateScriptInputEnum(CascadeConvPaths::Enum_BooleanLogicOps, TEXT("Greater Than")));
		// VectorLengthSafe returns about 1e-4 for a zero vector.
		MovedScript->SetParameter(TEXT("B"), CreateScriptInputFloat(0.01f));
		UCascadeConvScriptContext* KeepsScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MakeCustomFloatFromBool)));
		KeepsScript->SetParameter(TEXT("Bool"), CreateScriptInputDynamic(MovedScript, ECascadeConvScriptInputType::Bool));
		KeepsScript->SetParameter(TEXT("True Float"), CreateScriptInputFloat(0.0f));
		KeepsScript->SetParameter(TEXT("False Float"), CreateScriptInputLinkedParameter(KeepsName, ECascadeConvScriptInputType::Float));
		Emitter.SetParameterDirectly(KeepsName, CreateScriptInputDynamic(KeepsScript, ECascadeConvScriptInputType::Float), ECascadeConvScriptExecutionCategory::ParticleSpawn);

		return CreateScriptInputLinkedParameter(KeepsName, ECascadeConvScriptInputType::Float);
	}

	// Carries what Niagara events can't: events reaching GPU emitters, spawn and burst events, and Frequency. Receivers spawn a frame late, as Cascade's GPU ForceSpawn did.
	void ConvertCascadeEventsReceiver(const FFXModuleConverterArgs& Args, const UParticleModuleEventReceiverSpawn& Module, const FEventSource& Source, bool bGpuReceiver, float SpawnCountMin, float SpawnCountMax)
	{
		using namespace CascadeConv;

		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		UCascadeConvSystemContext* SystemContext = GetActiveConversion();
		if (SystemContext == nullptr)
		{
			Emitter->Log(FString::Printf(TEXT("EventReceiver Spawn for \"%ls\" was not converted; it needs the Cascade Events data interface, which is only converted as part of a system."), *Module.EventName.ToString()), ENiagaraMessageSeverity::Warning);
			return;
		}
		SystemContext->AddCascadeEventGenerator(Source.Emitter, *Source.Info);

		UNiagaraDataInterfaceCascadeEvents* EventsDI = NewObject<UNiagaraDataInterfaceCascadeEvents>();
		EventsDI->bReceiveEvents = true;
		EventsDI->ReceivedEvent = Module.EventName;
		EventsDI->ReceivedEventType = ToCascadeEventType(Module.EventGeneratorType);
		EventsDI->SpawnCountMin = SpawnCountMin;
		EventsDI->SpawnCountMax = SpawnCountMax;

		UCascadeConvScriptContext* ReceiveScript = Emitter->FindOrAddModuleScript(TEXT("CascadeEventReceive"), FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeEventReceive)), ECascadeConvScriptExecutionCategory::ParticleSpawn);
		ReceiveScript->SetParameter(TEXT("Events"), CreateScriptInputDI(EventsDI));

		// Cascade's GPU ForceSpawn places local space particles at the emitter origin, ignoring the event position.
		const bool bLocalSpace = Args.RequiredModule != nullptr && Args.RequiredModule->bUseLocalSpace;
		ReceiveScript->SetParameter(TEXT("ApplyEventPosition"), CreateScriptInputBool(!Module.bUsePSysLocation && !(bGpuReceiver && bLocalSpace)));

		// The event position replaces the spawn location, EmitterOrigin included.
		if (Args.RequiredModule != nullptr && Args.RequiredModule->EmitterOrigin != FVector::ZeroVector)
		{
			ReceiveScript->SetParameter(TEXT("OriginOffset"), Utils::TransformLocalToSimulation(CreateScriptInputVector(-Args.RequiredModule->EmitterOrigin)));
		}

		if (!Module.bInheritVelocity)
		{
			ReceiveScript->SetParameter(TEXT("VelocityScale"), CreateScriptInputFloat(0.0f));
		}
		else
		{
			if (!DistributionAlwaysEqualsFloat(Module.InheritVelocityScale.Distribution, 1.0f))
			{
				ECascadeConvDistributionType DistributionType;
				ECascadeConvDistributionValueType DistributionValueType;
				GetDistributionType(Module.InheritVelocityScale.Distribution, DistributionType, DistributionValueType);
				if (DistributionType != ECascadeConvDistributionType::Const)
				{
					Emitter->Log(TEXT("EventReceiver Spawn Inherit Velocity Scale is not constant; it is evaluated per particle at the receiving emitter's age rather than once per event at the source emitter's time."), ENiagaraMessageSeverity::Warning);
				}
				ReceiveScript->SetParameter(TEXT("VelocityScale"), CreateScriptInputForDistribution(Module.InheritVelocityScale.Distribution, CascadeConvPaths::Attr_EmitterLoopedAge));
			}

			// Cascade always integrates velocity; the receiver may have no velocity module to add the solver.
			Emitter->FindOrAddModuleScript(TEXT("SolveForcesAndVelocity"), FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_SolveForcesAndVelocity)), ECascadeConvScriptExecutionCategory::ParticleUpdate);
		}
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

			// A burst event is at the emitter, not a particle.
			if (Type != EPET_Death && Type != EPET_Spawn)
			{
				continue;
			}
			if (Info.bUseOrbitOffset)
			{
				Emitter->Log(FString::Printf(TEXT("%ls event \"%ls\" Use Orbit Offset was not converted; the event uses the particle position."), *EventTypeName(Type), *Info.CustomName.ToString()), ENiagaraMessageSeverity::Warning);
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

		// Prefer a CPU source, since Cascade GPU emitters never generate events.
		const FEventSource* ChosenSource = nullptr;
		for (const FEventSource& Source : Sources)
		{
			if (!IsConvertedEventType(EParticleEventType(Source.Info->Type)))
			{
				Emitter->Log(FString::Printf(TEXT("EventReceiver Spawn for %ls event \"%ls\" from \"%ls\" was not converted; only Death, Spawn and Burst events are supported."), *EventTypeName(EParticleEventType(Source.Info->Type)), *EventName, *Source.Emitter->EmitterName.ToString()), ENiagaraMessageSeverity::Warning);
			}
			else if (ChosenSource == nullptr || (IsGpuEmitter(ChosenSource->Emitter) && !IsGpuEmitter(Source.Emitter)))
			{
				ChosenSource = &Source;
			}
		}

		if (ChosenSource == nullptr)
		{
			return;
		}

		const EParticleEventType SourceType = EParticleEventType(ChosenSource->Info->Type);
		const FString SourceName = ChosenSource->Emitter->EmitterName.ToString();
		for (const FEventSource& Source : Sources)
		{
			if (IsConvertedEventType(EParticleEventType(Source.Info->Type)) && &Source != ChosenSource)
			{
				Emitter->Log(FString::Printf(TEXT("Event \"%ls\" is also generated by \"%ls\" (%ls); only \"%ls\" (%ls) was converted."), *EventName, *Source.Emitter->EmitterName.ToString(), *EventTypeName(EParticleEventType(Source.Info->Type)), *SourceName, *EventTypeName(SourceType)), ENiagaraMessageSeverity::Warning);
			}
		}

		if (IsGpuEmitter(ChosenSource->Emitter))
		{
			Emitter->Log(FString::Printf(TEXT("%ls event \"%ls\" from GPU emitter \"%ls\" was not converted; Cascade GPU emitters never generate events."), *EventTypeName(SourceType), *EventName, *SourceName), ENiagaraMessageSeverity::Info);
			return;
		}

		const bool bGpuReceiver = Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>();
		const bool bUseCascadeEvents = bGpuReceiver || SourceType != EPET_Death || ChosenSource->Info->Frequency > 1;
		if (Emitter->FindModuleScript(bUseCascadeEvents ? TEXT("CascadeEventReceive") : TEXT("ReceiveDeathEvent")) != nullptr)
		{
			Emitter->Log(FString::Printf(TEXT("A second EventReceiver Spawn for %ls event \"%ls\" was not converted; only one such handler per emitter is supported."), *EventTypeName(SourceType), *EventName), ENiagaraMessageSeverity::Warning);
			return;
		}

		// Curves use their range.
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
		const float SpawnCountLow = float(FMath::Min(SpawnCountMin.X, SpawnCountMax.X));
		const float SpawnCountHigh = float(FMath::Max(SpawnCountMin.X, SpawnCountMax.X));
		int32 MinCount = FMath::Max(0, FMath::RoundToInt(SpawnCountLow));
		const int32 MaxCount = FMath::Max(0, FMath::RoundToInt(SpawnCountHigh));
		if (MaxCount == 0)
		{
			Emitter->Log(FString::Printf(TEXT("EventReceiver Spawn for \"%ls\" spawns zero particles; skipped."), *EventName), ENiagaraMessageSeverity::Warning);
			return;
		}

		if (bUseCascadeEvents)
		{
			ConvertCascadeEventsReceiver(Args, *Module, *ChosenSource, bGpuReceiver, SpawnCountLow, SpawnCountHigh);
			return;
		}

		// Cascade rounds a sampled SpawnCount (end counts half as likely), Niagara picks a uniform integer.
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
		EventProps.AddEventGeneratorOptions.SourceEmitterName = ChosenSource->Emitter->EmitterName;
		EventProps.AddEventGeneratorOptions.SourceEmitter = ChosenSource->Emitter;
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

		if (PositionOffset != nullptr && HasPositionSetter(Args))
		{
			UCascadeConvScriptContext* KeepScript = CreateScriptContext(FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::DI_MultiplyVectorByFloat)));
			KeepScript->SetParameter(TEXT("Vector"), PositionOffset);
			KeepScript->SetParameter(TEXT("Float"), RecordPositionSetterResult(*Emitter));
			PositionOffset = CreateScriptInputDynamic(KeepScript, ECascadeConvScriptInputType::Vec3);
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

// Kill Particles receivers go through the Cascade Events data interface, whose CascadeEventKill module kills every particle when
// the event arrives and, with Stop Spawning, each particle spawned after it.
class FCascadeEventReceiverKillParticlesConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleEventReceiverKillParticles::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeEventReceiverKillParticlesConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		using namespace CascadeConv;
		using namespace CascadeEventConvertersPrivate;

		UParticleModuleEventReceiverKillParticles* Module = CastChecked<UParticleModuleEventReceiverKillParticles>(Args.CascadeModule);
		UCascadeConvEmitterContext* Emitter = Args.EmitterContext;
		const FString EventName = Module->EventName.ToString();

		UCascadeConvSystemContext* SystemContext = GetActiveConversion();
		if (SystemContext == nullptr)
		{
			Emitter->Log(FString::Printf(TEXT("EventReceiver Kill Particles for \"%ls\" was not converted; it needs the Cascade Events data interface, which is only converted as part of a system."), *EventName), ENiagaraMessageSeverity::Warning);
			return;
		}

		if (Args.TypeDataModule != nullptr && Args.TypeDataModule->IsA<UParticleModuleTypeDataGpu>())
		{
			Emitter->Log(FString::Printf(TEXT("EventReceiver Kill Particles for \"%ls\" on a GPU emitter was not converted; the kill is only read by CPU emitters."), *EventName), ENiagaraMessageSeverity::Warning);
			return;
		}

		// Every CPU source of the event can trigger the kill; Cascade GPU emitters never generate events.
		bool bHasSource = false;
		for (const FEventSource& Source : FindEventSources(Module, Module->EventName, Module->EventGeneratorType))
		{
			if (IsConvertedEventType(EParticleEventType(Source.Info->Type)) && !IsGpuEmitter(Source.Emitter))
			{
				SystemContext->AddCascadeEventGenerator(Source.Emitter, *Source.Info);
				bHasSource = true;
			}
		}
		if (!bHasSource)
		{
			Emitter->Log(FString::Printf(TEXT("EventReceiver Kill Particles listens for \"%ls\" (%ls) but no CPU emitter generates it as a Death, Spawn or Burst event; nothing to convert."), *EventName, *EventTypeName(Module->EventGeneratorType)), ENiagaraMessageSeverity::Warning);
			return;
		}

		const int32 InstanceIndex = Emitter->NextModuleInstanceIndex(TEXT("CascadeEventKill"));
		for (const bool bSpawnScript : { true, false })
		{
			UNiagaraDataInterfaceCascadeEvents* EventsDI = NewObject<UNiagaraDataInterfaceCascadeEvents>();
			EventsDI->bReceiveEvents = true;
			EventsDI->ReceivedEvent = Module->EventName;
			EventsDI->ReceivedEventType = ToCascadeEventType(Module->EventGeneratorType);
			EventsDI->bKillOnEvent = true;
			EventsDI->bStopSpawningOnKill = Module->bStopSpawning;

			const FString ScriptName = FString::Printf(TEXT("CascadeEventKill%ls%d"), bSpawnScript ? TEXT("Spawn") : TEXT("Update"), InstanceIndex);
			const ECascadeConvScriptExecutionCategory Category = bSpawnScript ? ECascadeConvScriptExecutionCategory::ParticleSpawn : ECascadeConvScriptExecutionCategory::ParticleUpdate;
			UCascadeConvScriptContext* KillScript = Emitter->AddUniqueModuleScript(*ScriptName, FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_CascadeEventKill)), Category);
			if (KillScript == nullptr)
			{
				continue;
			}
			KillScript->SetParameter(TEXT("Events"), CreateScriptInputDI(EventsDI));
			KillScript->SetParameter(TEXT("SpawnScript"), CreateScriptInputBool(bSpawnScript));

			// A code module can't write DataInstance.Alive, so the stock Kill Particles module acts on its result.
			const FString KillParticlesName = FString::Printf(TEXT("CascadeEventKillParticles%ls%d"), bSpawnScript ? TEXT("Spawn") : TEXT("Update"), InstanceIndex);
			if (UCascadeConvScriptContext* KillParticlesScript = Emitter->AddUniqueModuleScript(*KillParticlesName, FCascadeConvCreateScriptContextArgs(CreateAssetData(CascadeConvPaths::Script_KillParticles)), Category))
			{
				KillParticlesScript->SetParameter(TEXT("Kill Particles"), CreateScriptInputLinkedParameter(TEXT("Transient.CascadeEventKill"), ECascadeConvScriptInputType::Bool));
			}
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeEventGeneratorConverter()
{
	return MakeUnique<FCascadeEventGeneratorConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeEventReceiverKillParticlesConverter()
{
	return MakeUnique<FCascadeEventReceiverKillParticlesConverter>();
}

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeEventReceiverSpawnConverter()
{
	return MakeUnique<FCascadeEventReceiverSpawnConverter>();
}
