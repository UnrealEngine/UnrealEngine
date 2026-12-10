// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraDataInterfaceCascadeEvents.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/Event/ParticleModuleEventReceiverKillParticles.h"
#include "Particles/Event/ParticleModuleEventReceiverSpawn.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/Location/ParticleModuleLocation.h"
#include "Particles/Location/ParticleModuleLocationEmitter.h"
#include "Particles/Location/ParticleModuleSourceMovement.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Trail/ParticleModuleTrailSource.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/TypeData/ParticleModuleTypeDataRibbon.h"
#include "Particles/Velocity/ParticleModuleVelocity.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvEventTestsPrivate
{
	UDistributionFloatConstant* MakeConstant(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	UParticleSpriteEmitter* AddEmitter(UParticleSystem* Source, const TCHAR* Name, float SpawnRate, float Lifetime)
	{
		UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
		Emitter->SetEmitterName(Name);
		Emitter->CreateLODLevel(0);
		UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, SpawnRate);
		UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
		LifetimeModule->Lifetime.Distribution = MakeConstant(LifetimeModule, Lifetime);
		Lod->Modules.Add(LifetimeModule);
		Source->Emitters.Add(Emitter);
		return Emitter;
	}

	const FNiagaraEmitterHandle* FindHandle(const UNiagaraSystem* System, const TCHAR* Name)
	{
		return System->GetEmitterHandles().FindByPredicate([Name](const FNiagaraEmitterHandle& Handle) { return Handle.GetName() == FName(Name); });
	}

	// Streaks move at 100 units/s; each death (after 0.1s) or spawn sends an event that spawns a Sparkle particle inheriting its velocity.
	UParticleSystem* MakeEventSource(const FString& Folder, EParticleEventType EventType, FName EventName, bool bGpuSparkle)
	{
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Streaks = AddEmitter(Source, TEXT("Streaks"), 30.0f, EventType == EPET_Death ? 0.1f : 2.0f);
		UParticleModuleEventGenerator* Generator = NewObject<UParticleModuleEventGenerator>(Source);
		FParticleEvent_GenerateInfo& EventInfo = Generator->Events.AddDefaulted_GetRef();
		EventInfo.Type = EventType;
		EventInfo.CustomName = EventName;
		Streaks->GetLODLevel(0)->Modules.Add(Generator);
		UParticleModuleVelocity* StreakVelocity = NewObject<UParticleModuleVelocity>(Source);
		UDistributionVectorConstant* StreakVelocityValue = NewObject<UDistributionVectorConstant>(StreakVelocity);
		StreakVelocityValue->Constant = FVector(100.0f, 0.0f, 0.0f);
		StreakVelocity->StartVelocity.Distribution = StreakVelocityValue;
		StreakVelocity->StartVelocityRadial.Distribution = MakeConstant(StreakVelocity, 0.0f);
		Streaks->GetLODLevel(0)->Modules.Add(StreakVelocity);

		UParticleSpriteEmitter* Sparkle = AddEmitter(Source, TEXT("Sparkle"), 0.0f, 2.0f);
		UParticleModuleEventReceiverSpawn* Receiver = NewObject<UParticleModuleEventReceiverSpawn>(Source);
		Receiver->EventName = EventName;
		Receiver->EventGeneratorType = EventType;
		Receiver->SpawnCount.Distribution = MakeConstant(Receiver, 1.0f);
		Receiver->bInheritVelocity = true;
		Sparkle->GetLODLevel(0)->Modules.Add(Receiver);
		if (bGpuSparkle)
		{
			Sparkle->GetLODLevel(0)->TypeDataModule = NewObject<UParticleModuleTypeDataGpu>(Source);
		}
		return Source;
	}

	const UNiagaraDataInterfaceCascadeEvents* FindCascadeEventsDI(const FVersionedNiagaraEmitterData& Data)
	{
		TArray<UNiagaraScript*> Scripts;
		Data.GetScripts(Scripts, false);
		for (const UNiagaraScript* Script : Scripts)
		{
			for (const FNiagaraScriptDataInterfaceInfo& Info : Script->GetCachedDefaultDataInterfaces())
			{
				if (const UNiagaraDataInterfaceCascadeEvents* EventsDI = Cast<UNiagaraDataInterfaceCascadeEvents>(Info.DataInterface))
				{
					return EventsDI;
				}
			}
		}
		return nullptr;
	}

	// Script asset names of one stage's modules, top to bottom.
	TArray<FString> GetModuleScriptNames(const FVersionedNiagaraEmitterData& Data, ENiagaraScriptUsage Usage)
	{
		TArray<FString> Names;
		const UNiagaraScriptSource* ScriptSource = Cast<UNiagaraScriptSource>(Data.GraphSource);
		const UNiagaraNode* Node = ScriptSource != nullptr && ScriptSource->NodeGraph != nullptr ? ScriptSource->NodeGraph->FindEquivalentOutputNode(Usage) : nullptr;
		while (Node != nullptr)
		{
			const UEdGraphPin* MapPin = nullptr;
			for (const UEdGraphPin* Pin : Node->Pins)
			{
				if (Pin->Direction == EGPD_Input && Pin->PinType.PinSubCategoryObject == FNiagaraTypeDefinition::GetParameterMapStruct())
				{
					MapPin = Pin;
					break;
				}
			}
			Node = MapPin != nullptr && MapPin->LinkedTo.Num() == 1 && MapPin->LinkedTo[0] != nullptr ? Cast<UNiagaraNode>(MapPin->LinkedTo[0]->GetOwningNode()) : nullptr;
			if (const UNiagaraNodeFunctionCall* FunctionCall = Cast<UNiagaraNodeFunctionCall>(Node))
			{
				Names.Insert(FunctionCall->FunctionScript != nullptr ? FunctionCall->FunctionScript->GetName() : FunctionCall->GetFunctionName(), 0);
			}
		}
		return Names;
	}

	UParticleModuleLocation* MakeLocation(UParticleSystem* Source, const FVector& Location)
	{
		UParticleModuleLocation* LocationModule = NewObject<UParticleModuleLocation>(Source);
		UDistributionVectorConstant* Value = NewObject<UDistributionVectorConstant>(LocationModule);
		Value->Constant = Location;
		LocationModule->StartLocation.Distribution = Value;
		return LocationModule;
	}

	// Streaks particles sit at (300,0,0), so a Sparkle at the system position came from a burst event, which Cascade sends from the emitter.
	// Streaks either spawns 5 every 0.25s from its burst list, or 30/s from its rate. Frequency keeps every Nth burst event; a spawn event of
	// the same name, which the burst receiver must ignore, can be added.
	UParticleSystem* MakeBurstEventSource(const FString& Folder, bool bBurstList, int32 Frequency = 0, bool bSameNamedSpawnEvent = false)
	{
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Streaks = AddEmitter(Source, TEXT("Streaks"), bBurstList ? 0.0f : 30.0f, 2.0f);
		UParticleLODLevel* StreaksLod = Streaks->GetLODLevel(0);
		StreaksLod->Modules.Add(MakeLocation(Source, FVector(300.0, 0.0, 0.0)));
		if (bBurstList)
		{
			FParticleBurst& Burst = StreaksLod->SpawnModule->BurstList.AddDefaulted_GetRef();
			Burst.Count = 5;
			Burst.CountLow = -1;
			Burst.Time = 0.0f;
			StreaksLod->RequiredModule->EmitterDuration = 0.25f;
			StreaksLod->RequiredModule->EmitterLoops = 0;
		}
		UParticleModuleEventGenerator* Generator = NewObject<UParticleModuleEventGenerator>(Source);
		FParticleEvent_GenerateInfo& EventInfo = Generator->Events.AddDefaulted_GetRef();
		EventInfo.Type = EPET_Burst;
		EventInfo.CustomName = TEXT("SparkBurst");
		EventInfo.Frequency = Frequency;
		if (bSameNamedSpawnEvent)
		{
			FParticleEvent_GenerateInfo& SpawnInfo = Generator->Events.AddDefaulted_GetRef();
			SpawnInfo.Type = EPET_Spawn;
			SpawnInfo.CustomName = TEXT("SparkBurst");
		}
		StreaksLod->Modules.Add(Generator);

		UParticleSpriteEmitter* Sparkle = AddEmitter(Source, TEXT("Sparkle"), 0.0f, 2.0f);
		UParticleModuleEventReceiverSpawn* Receiver = NewObject<UParticleModuleEventReceiverSpawn>(Source);
		Receiver->EventName = TEXT("SparkBurst");
		Receiver->EventGeneratorType = EPET_Burst;
		Receiver->SpawnCount.Distribution = MakeConstant(Receiver, 1.0f);
		Sparkle->GetLODLevel(0)->Modules.Add(Receiver);

		if (bSameNamedSpawnEvent)
		{
			UParticleSpriteEmitter* SpawnSparkle = AddEmitter(Source, TEXT("SpawnSparkle"), 0.0f, 2.0f);
			UParticleModuleEventReceiverSpawn* SpawnReceiver = NewObject<UParticleModuleEventReceiverSpawn>(Source);
			SpawnReceiver->EventName = TEXT("SparkBurst");
			SpawnReceiver->EventGeneratorType = EPET_Spawn;
			SpawnReceiver->SpawnCount.Distribution = MakeConstant(SpawnReceiver, 1.0f);
			SpawnSparkle->GetLODLevel(0)->Modules.Add(SpawnReceiver);
		}
		return Source;
	}

	// Each Streaks spawn (or death, after 0.1s) at (300,0,0) spawns one Sparkle, whose Location Emitter then reads ParentName.
	// Parent particles sit at (0,500,0) and EmptyParent never spawns any.
	UParticleSystem* MakeEventWithLocationEmitterSource(const FString& Folder, FName ParentName, EParticleEventType EventType)
	{
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Streaks = AddEmitter(Source, TEXT("Streaks"), 30.0f, EventType == EPET_Death ? 0.1f : 2.0f);
		Streaks->GetLODLevel(0)->Modules.Add(MakeLocation(Source, FVector(300.0, 0.0, 0.0)));
		UParticleModuleEventGenerator* Generator = NewObject<UParticleModuleEventGenerator>(Source);
		FParticleEvent_GenerateInfo& EventInfo = Generator->Events.AddDefaulted_GetRef();
		EventInfo.Type = EventType;
		EventInfo.CustomName = TEXT("ParentEvent");
		Streaks->GetLODLevel(0)->Modules.Add(Generator);

		UParticleSpriteEmitter* Parent = AddEmitter(Source, TEXT("Parent"), 30.0f, 2.0f);
		Parent->GetLODLevel(0)->Modules.Add(MakeLocation(Source, FVector(0.0, 500.0, 0.0)));
		AddEmitter(Source, TEXT("EmptyParent"), 0.0f, 2.0f);

		// The Location Emitter comes first, as the receiver's later place in the module list must not matter.
		UParticleSpriteEmitter* Sparkle = AddEmitter(Source, TEXT("Sparkle"), 0.0f, 2.0f);
		UParticleModuleLocationEmitter* LocationEmitter = NewObject<UParticleModuleLocationEmitter>(Source);
		LocationEmitter->EmitterName = ParentName;
		Sparkle->GetLODLevel(0)->Modules.Add(LocationEmitter);
		UParticleModuleEventReceiverSpawn* Receiver = NewObject<UParticleModuleEventReceiverSpawn>(Source);
		Receiver->EventName = TEXT("ParentEvent");
		Receiver->EventGeneratorType = EventType;
		Receiver->SpawnCount.Distribution = MakeConstant(Receiver, 1.0f);
		Sparkle->GetLODLevel(0)->Modules.Add(Receiver);
		return Source;
	}

	// Runs one component per origin side by side and returns each one's Sparkle positions after a second.
	TArray<TArray<FVector>> SimulateSparkle(UNiagaraSystem* System, TConstArrayView<FVector> Origins, TArray<TArray<FVector>>* OutStreaks = nullptr)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		TArray<UNiagaraComponent*> Components;
		for (const FVector& Origin : Origins)
		{
			UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
			Component->SetAllowScalability(false);
			Component->SetAsset(System);
			Component->SetForceSolo(true);
			PreviewScene.AddComponent(Component, FTransform(Origin));
			Component->Activate(true);
			Component->SetComponentTickEnabled(false);
			Components.Add(Component);
		}

		TArray<TArray<FVector>> Positions;
		Positions.SetNum(Components.Num());
		TArray<TArray<FVector>> StreaksPositions;
		StreaksPositions.SetNum(Components.Num());
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ++ComponentIndex)
			{
				// Reads append, so keep only the last frame; a failed capture leaves nothing to pass on.
				Positions[ComponentIndex].Reset();
				StreaksPositions[ComponentIndex].Reset();
				UNiagaraSimCache* CapturedCache = nullptr;
				UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
				if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Components[ComponentIndex], CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
				{
					CapturedCache->ReadPositionAttribute(Positions[ComponentIndex], TEXT("Position"), TEXT("Sparkle"));
					CapturedCache->ReadPositionAttribute(StreaksPositions[ComponentIndex], TEXT("Position"), TEXT("Streaks"));
				}
			}
		}
		if (OutStreaks != nullptr)
		{
			*OutStreaks = MoveTemp(StreaksPositions);
		}

		for (UNiagaraComponent* Component : Components)
		{
			Component->DestroyComponent();
		}
		return Positions;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvDeathEventTest, "CascadeConvV2.Events.DeathEventSpawn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvDeathEventTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = MakeEventSource(Folder, EPET_Death, TEXT("SparkDeath"), false);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_DeathEvent"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
	{
		for (const FCascadeConvMessage& Message : EmitterReport.Messages)
		{
			TestFalse(FString::Printf(TEXT("%s has no event warning: %s"), *EmitterReport.EmitterName, *Message.Message), Message.Message.Contains(TEXT("event"), ESearchCase::IgnoreCase) && Message.MessageSeverity != ENiagaraMessageSeverity::Info);
		}
	}

	const FNiagaraEmitterHandle* StreaksHandle = FindHandle(Converted, TEXT("Streaks"));
	const FNiagaraEmitterHandle* SparkleHandle = FindHandle(Converted, TEXT("Sparkle"));
	if (!TestNotNull(TEXT("Streaks handle"), StreaksHandle) || !TestNotNull(TEXT("Sparkle handle"), SparkleHandle))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	const FVersionedNiagaraEmitterData* SparkleData = SparkleHandle->GetEmitterData();
	if (TestNotNull(TEXT("Sparkle data"), SparkleData) && TestEqual(TEXT("Sparkle has one event handler"), SparkleData->GetEventHandlers().Num(), 1))
	{
		const FNiagaraEventScriptProperties& Handler = SparkleData->GetEventHandlers()[0];
		TestEqual(TEXT("Handler reads DeathEvent"), Handler.SourceEventName, FName(TEXT("DeathEvent")));
		TestTrue(TEXT("Handler source is Streaks"), Handler.SourceEmitterID == StreaksHandle->GetId());
		TestTrue(TEXT("Handler spawns particles"), Handler.ExecutionMode == EScriptExecutionMode::SpawnedParticles);
		TestEqual(TEXT("Handler spawn count"), Handler.SpawnNumber, 1u);
	}

	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);
	for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
	{
		TArray<UNiagaraScript*> Scripts;
		if (const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData())
		{
			Data->GetScripts(Scripts, false);
		}
		for (const UNiagaraScript* Script : Scripts)
		{
			TestTrue(FString::Printf(TEXT("%s script %s compiles"), *Handle.GetName().ToString(), *Script->GetName()), Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);
		}
	}

	// Streaks die at x~10 (100 units/s for 0.1s); each death must spawn a Sparkle particle there.
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(Converted);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);
		Component->AdvanceSimulation(30, 1.0f / 30.0f);

		int32 SparkleParticles = 0;
		FBox SparkleBounds(ForceInit);
		FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
		if (FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr)
		{
			for (const FNiagaraEmitterInstanceRef& EmitterInstance : Instance->GetEmitters())
			{
				if (EmitterInstance->GetEmitterHandle().GetName() == FName(TEXT("Sparkle")))
				{
					SparkleParticles = EmitterInstance->GetNumParticles();
					SparkleBounds = EmitterInstance->GetBounds();
				}
			}
		}
		TestTrue(FString::Printf(TEXT("Sparkle spawned from Streaks deaths (%d particles)"), SparkleParticles), SparkleParticles > 0);
		TestTrue(FString::Printf(TEXT("Sparkle spawns at death positions and inherits velocity (bounds %s)"), *SparkleBounds.ToString()), SparkleBounds.IsValid && SparkleBounds.Min.X > 5.0 && SparkleBounds.Max.X > 50.0);
		Component->DestroyComponent();
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvGpuDeathEventTest, "CascadeConvV2.Events.DeathEventSpawnGpu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvGpuDeathEventTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = MakeEventSource(Folder, EPET_Death, TEXT("SparkDeath"), true);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_GpuDeathEvent"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
	{
		for (const FCascadeConvMessage& Message : EmitterReport.Messages)
		{
			TestFalse(FString::Printf(TEXT("%s has no event warning: %s"), *EmitterReport.EmitterName, *Message.Message), Message.Message.Contains(TEXT("event"), ESearchCase::IgnoreCase) && Message.MessageSeverity != ENiagaraMessageSeverity::Info);
		}
	}

	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);

	const FNiagaraEmitterHandle* StreaksHandle = FindHandle(Converted, TEXT("Streaks"));
	const FNiagaraEmitterHandle* SparkleHandle = FindHandle(Converted, TEXT("Sparkle"));
	FVersionedNiagaraEmitterData* StreaksData = StreaksHandle != nullptr ? StreaksHandle->GetEmitterData() : nullptr;
	FVersionedNiagaraEmitterData* SparkleData = SparkleHandle != nullptr ? SparkleHandle->GetEmitterData() : nullptr;
	if (!TestNotNull(TEXT("Streaks data"), StreaksData) || !TestNotNull(TEXT("Sparkle data"), SparkleData))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	TestTrue(TEXT("Sparkle stays on the GPU"), SparkleData->SimTarget == ENiagaraSimTarget::GPUComputeSim);
	TestEqual(TEXT("Sparkle has no Niagara event handler"), SparkleData->GetEventHandlers().Num(), 0);
	const UNiagaraDataInterfaceCascadeEvents* WriterDI = FindCascadeEventsDI(*StreaksData);
	const UNiagaraDataInterfaceCascadeEvents* ReceiverDI = FindCascadeEventsDI(*SparkleData);
	TestTrue(TEXT("Streaks writes SparkDeath"), WriterDI != nullptr && WriterDI->GeneratedEvents.Contains(FName(TEXT("SparkDeath"))));
	TestTrue(TEXT("Sparkle receives SparkDeath"), ReceiverDI != nullptr && ReceiverDI->ReceivedEvent == FName(TEXT("SparkDeath")));

	// The same system runs with Sparkle on the GPU, then on the CPU; two components apart check that events stay in their own instance.
	const FVector Origins[] = { FVector::ZeroVector, FVector(10000.0, 0.0, 0.0) };
	for (const ENiagaraSimTarget SimTarget : { ENiagaraSimTarget::GPUComputeSim, ENiagaraSimTarget::CPUSim })
	{
		const TCHAR* TargetName = SimTarget == ENiagaraSimTarget::GPUComputeSim ? TEXT("GPU") : TEXT("CPU");
		if (SparkleData->SimTarget != SimTarget)
		{
			SparkleData->SimTarget = SimTarget;
			Converted->RequestCompile(true);
			Converted->WaitForCompilationComplete(true);
		}

		for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
		{
			TArray<UNiagaraScript*> Scripts;
			Handle.GetEmitterData()->GetScripts(Scripts, false);
			for (const UNiagaraScript* Script : Scripts)
			{
				TestTrue(FString::Printf(TEXT("%s: %s script %s compiles"), TargetName, *Handle.GetName().ToString(), *Script->GetName()), Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);
			}
		}

		const TArray<TArray<FVector>> Positions = SimulateSparkle(Converted, Origins);
		for (int32 OriginIndex = 0; OriginIndex < UE_ARRAY_COUNT(Origins); ++OriginIndex)
		{
			const TArray<FVector>& Sparkles = Positions[OriginIndex];
			const double OriginX = Origins[OriginIndex].X;
			FBox Bounds(ForceInit);
			for (const FVector& Position : Sparkles)
			{
				Bounds += Position;
			}
			AddInfo(FString::Printf(TEXT("%s: component %d has %d Sparkle particles in %s"), TargetName, OriginIndex, Sparkles.Num(), *Bounds.ToString()));
			// Streaks spawn at 30/s and, as on Cascade, are drawn up to a frame past their 0.1s lifetime, so 24 have died by the last frame.
			TestTrue(FString::Printf(TEXT("%s: component %d spawned one Sparkle per Streaks death (%d particles)"), TargetName, OriginIndex, Sparkles.Num()), Sparkles.Num() == 24);

			// The death event takes the position after the Streak's final move, 16.67 units along X where Cascade takes its last drawn
			// 13.33, and the Sparkle moves on at its 100 units/s; X steps by 100/30 between Sparkles of consecutive deaths.
			TArray<double> OffsetsX;
			for (const FVector& Position : Sparkles)
			{
				TestTrue(FString::Printf(TEXT("%s: component %d Sparkle stays on the X axis at %s"), TargetName, OriginIndex, *Position.ToString()), FMath::Abs(Position.Y) < 0.01 && FMath::Abs(Position.Z) < 0.01);
				OffsetsX.Add(Position.X - OriginX);
			}
			OffsetsX.Sort();
			TestTrue(FString::Printf(TEXT("%s: component %d Sparkle spawns at its own death positions and inherits velocity (bounds %s)"), TargetName, OriginIndex, *Bounds.ToString()), OffsetsX.Num() > 0 && FMath::IsNearlyEqual(OffsetsX[0], 500.0 / 30.0 + 100.0 / 30.0, 0.1));
			for (int32 Index = 1; Index < OffsetsX.Num(); ++Index)
			{
				TestTrue(FString::Printf(TEXT("%s: component %d Sparkle %d is one frame of travel past the previous"), TargetName, OriginIndex, Index), FMath::IsNearlyEqual(OffsetsX[Index] - OffsetsX[Index - 1], 100.0 / 30.0, 0.1));
			}
		}
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvDuplicateSourceNameEventTest, "CascadeConvV2.Events.DuplicateSourceName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvDuplicateSourceNameEventTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	// A GPU emitter ahead of the CPU source shares its name; Cascade GPU emitters never generate events, so only the CPU one may write them.
	for (const bool bGpuSparkle : { false, true })
	{
		const TCHAR* ModeName = bGpuSparkle ? TEXT("Cascade Events") : TEXT("Niagara event");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeEventSource(Folder, EPET_Death, TEXT("SparkDeath"), bGpuSparkle);

		UParticleSpriteEmitter* GpuStreaks = AddEmitter(Source, TEXT("Streaks"), 30.0f, 0.1f);
		Source->Emitters.Pop();
		Source->Emitters.Insert(GpuStreaks, 0);
		UParticleModuleEventGenerator* Generator = NewObject<UParticleModuleEventGenerator>(Source);
		FParticleEvent_GenerateInfo& EventInfo = Generator->Events.AddDefaulted_GetRef();
		EventInfo.Type = EPET_Death;
		EventInfo.CustomName = TEXT("SparkDeath");
		GpuStreaks->GetLODLevel(0)->Modules.Add(Generator);
		GpuStreaks->GetLODLevel(0)->TypeDataModule = NewObject<UParticleModuleTypeDataGpu>(Source);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_DuplicateSourceName"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), ModeName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}

		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		const FNiagaraEmitterHandle* CpuStreaksHandle = nullptr;
		const FNiagaraEmitterHandle* GpuStreaksHandle = nullptr;
		for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
		{
			const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData();
			if (Data == nullptr)
			{
				continue;
			}

			TArray<UNiagaraScript*> Scripts;
			Data->GetScripts(Scripts, false);
			for (const UNiagaraScript* Script : Scripts)
			{
				TestTrue(FString::Printf(TEXT("%s: %s script %s compiles"), ModeName, *Handle.GetName().ToString(), *Script->GetName()), Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);
			}

			if (Handle.GetName().ToString().StartsWith(TEXT("Streaks")))
			{
				if (Data->SimTarget == ENiagaraSimTarget::GPUComputeSim)
				{
					GpuStreaksHandle = &Handle;
				}
				else
				{
					CpuStreaksHandle = &Handle;
				}
			}
		}

		const FNiagaraEmitterHandle* SparkleHandle = FindHandle(Converted, TEXT("Sparkle"));
		if (!TestNotNull(FString::Printf(TEXT("%s: CPU Streaks"), ModeName), CpuStreaksHandle) || !TestNotNull(FString::Printf(TEXT("%s: GPU Streaks"), ModeName), GpuStreaksHandle)
			|| !TestNotNull(FString::Printf(TEXT("%s: Sparkle"), ModeName), SparkleHandle))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}

		if (bGpuSparkle)
		{
			const UNiagaraDataInterfaceCascadeEvents* WriterDI = FindCascadeEventsDI(*CpuStreaksHandle->GetEmitterData());
			TestTrue(FString::Printf(TEXT("%s: CPU Streaks writes SparkDeath"), ModeName), WriterDI != nullptr && WriterDI->GeneratedEvents.Contains(FName(TEXT("SparkDeath"))));
			TestNull(FString::Printf(TEXT("%s: GPU Streaks writes no events"), ModeName), FindCascadeEventsDI(*GpuStreaksHandle->GetEmitterData()));
		}
		else
		{
			const TArray<FNiagaraEventScriptProperties>& Handlers = SparkleHandle->GetEmitterData()->GetEventHandlers();
			TestTrue(FString::Printf(TEXT("%s: Sparkle reads CPU Streaks events"), ModeName), Handlers.Num() == 1 && Handlers[0].SourceEmitterID == CpuStreaksHandle->GetId());
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvReceiverOutlivesLoopsTest, "CascadeConvV2.Events.ReceiverOutlivesItsLoops",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvReceiverOutlivesLoopsTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = MakeEventSource(Folder, EPET_Death, TEXT("SparkDeath"), false);

	// One half-second loop: Cascade still spawns a Sparkle for every Streaks death after it, until the system stops.
	const TObjectPtr<UParticleEmitter>* SparkleEmitter = Source->Emitters.FindByPredicate([](const UParticleEmitter* Emitter) { return Emitter->EmitterName == FName(TEXT("Sparkle")); });
	if (!TestNotNull(TEXT("Sparkle emitter"), SparkleEmitter))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	UParticleModuleRequired* SparkleRequired = (*SparkleEmitter)->GetLODLevel(0)->RequiredModule;
	SparkleRequired->EmitterLoops = 1;
	SparkleRequired->EmitterDuration = 0.5f;

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_ReceiverLoops"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);

	// Streaks spawn at 30/s and die after 3 frames, so about 25 die in the second; a Sparkle that stopped at its loop end gets about half.
	const FVector Origins[] = { FVector::ZeroVector };
	const TArray<TArray<FVector>> Positions = SimulateSparkle(Converted, Origins);
	double MinOffsetX = TNumericLimits<double>::Max();
	for (const FVector& Position : Positions[0])
	{
		MinOffsetX = FMath::Min(MinOffsetX, Position.X);
	}
	TestTrue(FString::Printf(TEXT("Sparkle spawns for every Streaks death, after its own loop too (%d particles)"), Positions[0].Num()), Positions[0].Num() >= 25);
	// Sparkles start at the 10 unit death position and move on at 100 units/s, so the newest are still near it.
	TestTrue(FString::Printf(TEXT("Sparkle is still spawning at the end of the second (nearest at %.1f)"), MinOffsetX), MinOffsetX < 20.0);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvKillParticlesEventTest, "CascadeConvV2.Events.KillParticles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvKillParticlesEventTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	for (const bool bStopSpawning : { false, true })
	{
		const TCHAR* CaseName = bStopSpawning ? TEXT("Stop spawning") : TEXT("Keep spawning");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		// One Streaks particle dies after a third of a second, killing every Sparkle, which spawns 30 a second and lives 2 seconds.
		UParticleSpriteEmitter* Streaks = AddEmitter(Source, TEXT("Streaks"), 0.0f, 0.33f);
		FParticleBurst& Burst = Streaks->GetLODLevel(0)->SpawnModule->BurstList.AddDefaulted_GetRef();
		Burst.Count = 1;
		Burst.CountLow = -1;
		Burst.Time = 0.0f;
		UParticleModuleEventGenerator* Generator = NewObject<UParticleModuleEventGenerator>(Source);
		FParticleEvent_GenerateInfo& EventInfo = Generator->Events.AddDefaulted_GetRef();
		EventInfo.Type = EPET_Death;
		EventInfo.CustomName = TEXT("KillSparkle");
		Streaks->GetLODLevel(0)->Modules.Add(Generator);

		UParticleSpriteEmitter* Sparkle = AddEmitter(Source, TEXT("Sparkle"), 30.0f, 2.0f);
		UParticleModuleEventReceiverKillParticles* Receiver = NewObject<UParticleModuleEventReceiverKillParticles>(Source);
		Receiver->EventName = TEXT("KillSparkle");
		Receiver->EventGeneratorType = EPET_Death;
		Receiver->bStopSpawning = bStopSpawning;
		Sparkle->GetLODLevel(0)->Modules.Add(Receiver);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_KillParticles"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), CaseName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : EmitterReport.Messages)
			{
				TestFalse(FString::Printf(TEXT("%s: Kill Particles converts: %s"), CaseName, *Message.Message), Message.Message.Contains(TEXT("ParticleModuleEventReceiverKillParticles")));
			}
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		// Without the kill a second holds about 30 Sparkles. The kill, a frame after the death, leaves those spawned in the remaining
		// 0.63 seconds or so, and none once spawning stops.
		const FVector Origins[] = { FVector::ZeroVector };
		const TArray<TArray<FVector>> Positions = SimulateSparkle(Converted, Origins);
		const int32 NumSparkle = Positions[0].Num();
		AddInfo(FString::Printf(TEXT("%s: %d Sparkle particles after a second"), CaseName, NumSparkle));
		TestTrue(FString::Printf(TEXT("%s: the kill leaves %d Sparkles"), CaseName, NumSparkle), bStopSpawning ? NumSparkle == 0 : NumSparkle >= 16 && NumSparkle <= 22);

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvReceiverCompletesWithSourcesTest, "CascadeConvV2.Events.ReceiverCompletesWithItsSources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvReceiverCompletesWithSourcesTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = MakeEventSource(Folder, EPET_Death, TEXT("SparkDeath"), false);

	// A one-shot system: Streaks run one half-second loop, Sparkle one 0.2 second loop that ends before the last Streaks death.
	for (UParticleEmitter* CascadeEmitter : Source->Emitters)
	{
		const bool bStreaks = CascadeEmitter->EmitterName == FName(TEXT("Streaks"));
		UParticleModuleRequired* Required = CascadeEmitter->GetLODLevel(0)->RequiredModule;
		Required->EmitterLoops = 1;
		Required->EmitterDuration = bStreaks ? 0.5f : 0.2f;
	}

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_ReceiverCompletes"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);

	FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
	Component->SetAllowScalability(false);
	Component->SetAsset(Converted);
	Component->SetForceSolo(true);
	PreviewScene.AddComponent(Component, FTransform::Identity);
	Component->Activate(true);
	Component->SetComponentTickEnabled(false);

	// Streaks spawn at 30/s for half a second and die 0.1s later, so about 15 die; Sparkle particles live 2 seconds.
	Component->AdvanceSimulation(30, 1.0f / 30.0f);
	int32 SparkleParticles = 0;
	FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
	if (FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr)
	{
		for (const FNiagaraEmitterInstanceRef& EmitterInstance : Instance->GetEmitters())
		{
			if (EmitterInstance->GetEmitterHandle().GetName() == FName(TEXT("Sparkle")))
			{
				SparkleParticles = EmitterInstance->GetNumParticles();
			}
		}
	}
	TestTrue(FString::Printf(TEXT("Sparkle spawns for every Streaks death, after its own loop too (%d particles)"), SparkleParticles), SparkleParticles >= 13);

	// Every Sparkle particle is dead by 2.7 seconds, and no event can arrive after Streaks completes.
	// One frame at a time: ticking a completed system is not allowed.
	bool bComplete = false;
	for (int32 Frame = 0; Frame < 90 && !bComplete; ++Frame)
	{
		Component->AdvanceSimulation(1, 1.0f / 30.0f);
		Controller = Component->GetSystemInstanceController();
		bComplete = !Controller.IsValid() || Controller->IsComplete();
	}
	TestTrue(TEXT("The system completes once its sources and their events are done"), bComplete);

	PreviewScene.RemoveComponent(Component);
	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSpawnEventTest, "CascadeConvV2.Events.SpawnEventSpawn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSpawnEventTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = MakeEventSource(Folder, EPET_Spawn, TEXT("SparkSpawn"), false);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_SpawnEvent"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
	{
		for (const FCascadeConvMessage& Message : EmitterReport.Messages)
		{
			TestFalse(FString::Printf(TEXT("%s has no event warning: %s"), *EmitterReport.EmitterName, *Message.Message), Message.Message.Contains(TEXT("event"), ESearchCase::IgnoreCase) && Message.MessageSeverity != ENiagaraMessageSeverity::Info);
		}
	}

	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);

	const FNiagaraEmitterHandle* StreaksHandle = FindHandle(Converted, TEXT("Streaks"));
	const FNiagaraEmitterHandle* SparkleHandle = FindHandle(Converted, TEXT("Sparkle"));
	FVersionedNiagaraEmitterData* StreaksData = StreaksHandle != nullptr ? StreaksHandle->GetEmitterData() : nullptr;
	FVersionedNiagaraEmitterData* SparkleData = SparkleHandle != nullptr ? SparkleHandle->GetEmitterData() : nullptr;
	if (!TestNotNull(TEXT("Streaks data"), StreaksData) || !TestNotNull(TEXT("Sparkle data"), SparkleData))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	TestEqual(TEXT("Sparkle has no Niagara event handler"), SparkleData->GetEventHandlers().Num(), 0);
	const UNiagaraDataInterfaceCascadeEvents* WriterDI = FindCascadeEventsDI(*StreaksData);
	const UNiagaraDataInterfaceCascadeEvents* ReceiverDI = FindCascadeEventsDI(*SparkleData);
	TestTrue(TEXT("Streaks writes SparkSpawn"), WriterDI != nullptr && WriterDI->GeneratedEvents.Contains(FName(TEXT("SparkSpawn"))));
	TestTrue(TEXT("Sparkle receives SparkSpawn"), ReceiverDI != nullptr && ReceiverDI->ReceivedEvent == FName(TEXT("SparkSpawn")));

	// Sparkle runs on the CPU as converted, then on the GPU; two components apart check that events stay in their own instance.
	const FVector Origins[] = { FVector::ZeroVector, FVector(10000.0, 0.0, 0.0) };
	for (const ENiagaraSimTarget SimTarget : { ENiagaraSimTarget::CPUSim, ENiagaraSimTarget::GPUComputeSim })
	{
		const TCHAR* TargetName = SimTarget == ENiagaraSimTarget::GPUComputeSim ? TEXT("GPU") : TEXT("CPU");
		if (SparkleData->SimTarget != SimTarget)
		{
			SparkleData->SimTarget = SimTarget;
			Converted->RequestCompile(true);
			Converted->WaitForCompilationComplete(true);
		}

		for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
		{
			TArray<UNiagaraScript*> Scripts;
			Handle.GetEmitterData()->GetScripts(Scripts, false);
			for (const UNiagaraScript* Script : Scripts)
			{
				TestTrue(FString::Printf(TEXT("%s: %s script %s compiles"), TargetName, *Handle.GetName().ToString(), *Script->GetName()), Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);
			}
		}

		TArray<TArray<FVector>> StreaksPositions;
		const TArray<TArray<FVector>> Positions = SimulateSparkle(Converted, Origins, &StreaksPositions);
		for (int32 OriginIndex = 0; OriginIndex < UE_ARRAY_COUNT(Origins); ++OriginIndex)
		{
			const double OriginX = Origins[OriginIndex].X;
			TArray<double> SparkleX;
			for (const FVector& Position : Positions[OriginIndex])
			{
				TestTrue(FString::Printf(TEXT("%s: component %d Sparkle stays on the X axis at %s"), TargetName, OriginIndex, *Position.ToString()), FMath::Abs(Position.Y) < 0.01 && FMath::Abs(Position.Z) < 0.01);
				SparkleX.Add(Position.X - OriginX);
			}
			TArray<double> StreaksX;
			for (const FVector& Position : StreaksPositions[OriginIndex])
			{
				StreaksX.Add(Position.X - OriginX);
			}
			SparkleX.Sort();
			StreaksX.Sort();
			AddInfo(FString::Printf(TEXT("%s: component %d has %d Sparkle and %d Streaks particles"), TargetName, OriginIndex, SparkleX.Num(), StreaksX.Num()));

			// Every Streaks spawn but this frame's has spawned one Sparkle with the Streak's velocity. It arrives a frame late but spawns at
			// the start of that frame, so it moves with its Streak, as Cascade's same-frame ForceSpawn did.
			if (TestEqual(FString::Printf(TEXT("%s: component %d spawned one Sparkle per earlier Streaks spawn"), TargetName, OriginIndex), SparkleX.Num(), StreaksX.Num() - 1))
			{
				for (int32 Index = 0; Index < SparkleX.Num(); ++Index)
				{
					TestTrue(FString::Printf(TEXT("%s: component %d Sparkle %d at %.3f moves with its Streak (%.3f)"), TargetName, OriginIndex, Index, SparkleX[Index], StreaksX[Index + 1]), FMath::IsNearlyEqual(SparkleX[Index], StreaksX[Index + 1], 0.1));
				}
			}
		}
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvBurstEventTest, "CascadeConvV2.Events.BurstEventSpawn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvBurstEventTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	struct FCase
	{
		const TCHAR* Name;
		bool bBurstList;
		int32 Frequency;
		bool bSameNamedSpawnEvent;
	};
	const FCase Cases[] = {
		{ TEXT("Burst list"), true, 0, false },
		{ TEXT("Rate"), false, 0, false },
		{ TEXT("Frequency 2"), true, 2, false },
		{ TEXT("Same-named spawn event"), true, 0, true },
	};

	for (const FCase& Case : Cases)
	{
		const TCHAR* CaseName = Case.Name;
		const bool bBurstList = Case.bBurstList;
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeBurstEventSource(Folder, bBurstList, Case.Frequency, Case.bSameNamedSpawnEvent);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_BurstEvent"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), CaseName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}

		for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : EmitterReport.Messages)
			{
				TestFalse(FString::Printf(TEXT("%s: %s has no event warning: %s"), CaseName, *EmitterReport.EmitterName, *Message.Message), Message.Message.Contains(TEXT("event"), ESearchCase::IgnoreCase) && Message.MessageSeverity != ENiagaraMessageSeverity::Info);
			}
		}

		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		const FNiagaraEmitterHandle* StreaksHandle = FindHandle(Converted, TEXT("Streaks"));
		const FNiagaraEmitterHandle* SparkleHandle = FindHandle(Converted, TEXT("Sparkle"));
		FVersionedNiagaraEmitterData* StreaksData = StreaksHandle != nullptr ? StreaksHandle->GetEmitterData() : nullptr;
		FVersionedNiagaraEmitterData* SparkleData = SparkleHandle != nullptr ? SparkleHandle->GetEmitterData() : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s: Streaks data"), CaseName), StreaksData) || !TestNotNull(FString::Printf(TEXT("%s: Sparkle data"), CaseName), SparkleData))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}

		const UNiagaraDataInterfaceCascadeEvents* WriterDI = FindCascadeEventsDI(*StreaksData);
		const UNiagaraDataInterfaceCascadeEvents* ReceiverDI = FindCascadeEventsDI(*SparkleData);
		TestTrue(FString::Printf(TEXT("%s: Streaks sends SparkBurst as a burst event"), CaseName), WriterDI != nullptr && WriterDI->GeneratedBurstEvents.Contains(FName(TEXT("SparkBurst"))) && WriterDI->GeneratedEvents.Num() == (Case.bSameNamedSpawnEvent ? 1 : 0));
		TestTrue(FString::Printf(TEXT("%s: Sparkle receives burst SparkBurst only"), CaseName), ReceiverDI != nullptr && ReceiverDI->ReceivedEvent == FName(TEXT("SparkBurst")) && ReceiverDI->ReceivedEventType == ECascadeEventType::Burst);

		const FVector Origins[] = { FVector::ZeroVector, FVector(10000.0, 0.0, 0.0) };
		for (const ENiagaraSimTarget SimTarget : { ENiagaraSimTarget::CPUSim, ENiagaraSimTarget::GPUComputeSim })
		{
			const TCHAR* TargetName = SimTarget == ENiagaraSimTarget::GPUComputeSim ? TEXT("GPU") : TEXT("CPU");
			if (SparkleData->SimTarget != SimTarget)
			{
				SparkleData->SimTarget = SimTarget;
				Converted->RequestCompile(true);
				Converted->WaitForCompilationComplete(true);
			}

			TArray<TArray<FVector>> StreaksPositions;
			const TArray<TArray<FVector>> Positions = SimulateSparkle(Converted, Origins, &StreaksPositions);
			for (int32 OriginIndex = 0; OriginIndex < UE_ARRAY_COUNT(Origins); ++OriginIndex)
			{
				for (const FVector& Position : Positions[OriginIndex])
				{
					TestTrue(FString::Printf(TEXT("%s %s: component %d Sparkle at %s spawns at the system, not the Streaks particles"), CaseName, TargetName, OriginIndex, *Position.ToString()), Position.Equals(Origins[OriginIndex], 0.01));
				}

				// One event per spawning pass, not per particle, and every Nth with a Frequency; the last frame's arrives next frame. Streaks
				// spawns one particle a frame from its rate.
				const int32 NumStreaks = StreaksPositions[OriginIndex].Num();
				const int32 NumSparkle = Positions[OriginIndex].Num();
				const int32 NumPasses = bBurstList ? NumStreaks / 5 : NumStreaks;
				const int32 EveryNth = FMath::Max(Case.Frequency, 1);
				const int32 MaxEvents = NumPasses / EveryNth;
				const int32 MinEvents = (NumPasses - 1) / EveryNth;
				AddInfo(FString::Printf(TEXT("%s %s: component %d has %d Sparkle and %d Streaks particles"), CaseName, TargetName, OriginIndex, NumSparkle, NumStreaks));
				TestTrue(FString::Printf(TEXT("%s %s: component %d spawned one Sparkle per earlier spawning pass (%d, %d to %d)"), CaseName, TargetName, OriginIndex, NumSparkle, MinEvents, MaxEvents), MaxEvents >= 1 && NumSparkle >= MinEvents && NumSparkle <= MaxEvents);
			}
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvEventFrequencyTest, "CascadeConvV2.Events.EventFrequency",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvEventFrequencyTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	for (const EParticleEventType EventType : { EPET_Spawn, EPET_Death })
	{
		const bool bSpawnEvent = EventType == EPET_Spawn;
		const TCHAR* CaseName = bSpawnEvent ? TEXT("Spawn") : TEXT("Death");
		const FName EventName(bSpawnEvent ? TEXT("SparkSpawn") : TEXT("SparkDeath"));
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeEventSource(Folder, EventType, EventName, false);
		for (UParticleModule* Module : Source->Emitters[0]->GetLODLevel(0)->Modules)
		{
			if (UParticleModuleEventGenerator* Generator = Cast<UParticleModuleEventGenerator>(Module))
			{
				Generator->Events[0].Frequency = 3;
			}
		}

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_EventFrequency"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), CaseName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}

		for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : EmitterReport.Messages)
			{
				TestFalse(FString::Printf(TEXT("%s: %s has no Frequency warning: %s"), CaseName, *EmitterReport.EmitterName, *Message.Message), Message.Message.Contains(TEXT("Frequency")));
			}
		}

		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		const FNiagaraEmitterHandle* StreaksHandle = FindHandle(Converted, TEXT("Streaks"));
		const FNiagaraEmitterHandle* SparkleHandle = FindHandle(Converted, TEXT("Sparkle"));
		FVersionedNiagaraEmitterData* StreaksData = StreaksHandle != nullptr ? StreaksHandle->GetEmitterData() : nullptr;
		FVersionedNiagaraEmitterData* SparkleData = SparkleHandle != nullptr ? SparkleHandle->GetEmitterData() : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s: Streaks data"), CaseName), StreaksData) || !TestNotNull(FString::Printf(TEXT("%s: Sparkle data"), CaseName), SparkleData))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}

		// Niagara events can't skip events, so a death event with a Frequency goes through Cascade Events too.
		TestEqual(FString::Printf(TEXT("%s: Sparkle has no Niagara event handler"), CaseName), SparkleData->GetEventHandlers().Num(), 0);
		const UNiagaraDataInterfaceCascadeEvents* WriterDI = FindCascadeEventsDI(*StreaksData);
		TestTrue(FString::Printf(TEXT("%s: Streaks sends every third %s"), CaseName, *EventName.ToString()), WriterDI != nullptr && WriterDI->GeneratedEvents.Contains(EventName) && WriterDI->GeneratedEventType == (bSpawnEvent ? ECascadeEventType::Spawn : ECascadeEventType::Death) && WriterDI->EventFrequencies.FindRef(EventName) == 3);

		if (bSpawnEvent)
		{
			// Streaks spawns one particle a frame and none dies in the second; the last frame's events arrive next frame.
			const FVector Origins[] = { FVector::ZeroVector };
			TArray<TArray<FVector>> StreaksPositions;
			const TArray<TArray<FVector>> Positions = SimulateSparkle(Converted, Origins, &StreaksPositions);
			const int32 NumStreaks = StreaksPositions[0].Num();
			const int32 NumSparkle = Positions[0].Num();
			AddInfo(FString::Printf(TEXT("%s: %d Sparkle and %d Streaks particles"), CaseName, NumSparkle, NumStreaks));
			TestTrue(FString::Printf(TEXT("%s: one Sparkle per third Streaks spawn (%d from %d)"), CaseName, NumSparkle, NumStreaks), NumStreaks >= 9 && NumSparkle >= (NumStreaks - 3) / 3 && NumSparkle <= NumStreaks / 3);
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSpawnEventWithLocationEmitterTest, "CascadeConvV2.Events.SpawnEventWithLocationEmitter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSpawnEventWithLocationEmitterTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	const FVector EventPosition(300.0, 0.0, 0.0);
	const FVector ParentPosition(0.0, 500.0, 0.0);

	// Cascade seeds the event position, then a Location Emitter that finds a live particle replaces it; without one, the
	// event position stays. A source that isn't in the system leaves the particle untouched too.
	for (const TCHAR* ParentName : { TEXT("Parent"), TEXT("EmptyParent"), TEXT("Missing") })
	{
		const bool bParentHasParticles = FCString::Strcmp(ParentName, TEXT("Parent")) == 0;
		const bool bParentMissing = FCString::Strcmp(ParentName, TEXT("Missing")) == 0;
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeEventWithLocationEmitterSource(Folder, ParentName, EPET_Spawn);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_EventLocation"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), ParentName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		const FNiagaraEmitterHandle* SparkleHandle = FindHandle(Converted, TEXT("Sparkle"));
		const FVersionedNiagaraEmitterData* SparkleData = SparkleHandle != nullptr ? SparkleHandle->GetEmitterData() : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s: Sparkle data"), ParentName), SparkleData))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}

		const TArray<FString> SpawnModules = GetModuleScriptNames(*SparkleData, ENiagaraScriptUsage::ParticleSpawnScript);
		AddInfo(FString::Printf(TEXT("%s: Sparkle spawn modules %s"), ParentName, *FString::Join(SpawnModules, TEXT(", "))));
		const int32 ReceiveIndex = SpawnModules.IndexOfByKey(TEXT("CascadeEventReceive"));
		const int32 LocationIndex = SpawnModules.IndexOfByKey(TEXT("EmitterInitialLocation"));
		TestTrue(FString::Printf(TEXT("%s: Sparkle receives the event"), ParentName), ReceiveIndex != INDEX_NONE);
		if (bParentMissing)
		{
			TestEqual(FString::Printf(TEXT("%s: no Location Emitter module without its source"), ParentName), LocationIndex, int32(INDEX_NONE));
			const bool bWarned = Report.Emitters.ContainsByPredicate([](const FCascadeConvEmitterReport& EmitterReport)
			{
				return EmitterReport.Messages.ContainsByPredicate([](const FCascadeConvMessage& Message) { return Message.Message.Contains(TEXT("was not found in the particle system")); });
			});
			TestTrue(FString::Printf(TEXT("%s: the missing source is reported"), ParentName), bWarned);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("%s: the event is received above the Location Emitter (%d, %d)"), ParentName, ReceiveIndex, LocationIndex), ReceiveIndex != INDEX_NONE && ReceiveIndex < LocationIndex);
		}

		const FVector Origins[] = { FVector::ZeroVector };
		const TArray<TArray<FVector>> Positions = SimulateSparkle(Converted, Origins);
		int32 NumAtParent = 0;
		for (const FVector& Position : Positions[0])
		{
			const bool bAtParent = Position.Equals(ParentPosition, 0.5);
			const bool bAtEvent = Position.Equals(EventPosition, 0.5);
			NumAtParent += bAtParent ? 1 : 0;
			// A first-frame Sparkle can find no Parent particle yet, which also keeps the event position.
			TestTrue(FString::Printf(TEXT("%s: Sparkle at %s is at the %s"), ParentName, *Position.ToString(), bParentHasParticles ? TEXT("parent or the event") : TEXT("event")), bAtEvent || (bParentHasParticles && bAtParent));
		}
		AddInfo(FString::Printf(TEXT("%s: %d Sparkle, %d at the parent"), ParentName, Positions[0].Num(), NumAtParent));
		// 30 Streaks a second for a second, less the frames an event takes to arrive.
		TestTrue(FString::Printf(TEXT("%s: one Sparkle per Streaks spawn (%d)"), ParentName, Positions[0].Num()), Positions[0].Num() >= 26);
		if (bParentHasParticles)
		{
			TestTrue(FString::Printf(TEXT("%s: only first-frame Sparkle miss the parent (%d of %d at it)"), ParentName, NumAtParent, Positions[0].Num()), NumAtParent >= Positions[0].Num() - 2);
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvDeathEventWithLocationEmitterTest, "CascadeConvV2.Events.DeathEventWithLocationEmitter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvDeathEventWithLocationEmitterTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	// As with spawn events, a Location Emitter that finds a live particle replaces the event position, which the death handler
	// would otherwise add on top after the spawn script. A second Location Emitter after an additive Initial Location checks
	// that the offset between setters isn't taken for a replacement. The second component checks a moved owner.
	const FVector Origins[] = { FVector::ZeroVector, FVector(0.0, 0.0, 200.0) };
	const FVector BetweenSetters(0.0, 0.0, 50.0);
	for (const TCHAR* ParentName : { TEXT("Parent"), TEXT("EmptyParent"), TEXT("Missing") })
	{
		const bool bParentHasParticles = FCString::Strcmp(ParentName, TEXT("Parent")) == 0;
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeEventWithLocationEmitterSource(Folder, ParentName, EPET_Death);
		UParticleEmitter* Sparkle = nullptr;
		for (UParticleEmitter* Emitter : Source->Emitters)
		{
			if (Emitter->EmitterName == FName(TEXT("Sparkle")))
			{
				Sparkle = Emitter;
			}
		}
		if (!TestNotNull(FString::Printf(TEXT("%s: Sparkle emitter"), ParentName), Sparkle))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		UParticleModuleLocationEmitter* SecondLocationEmitter = NewObject<UParticleModuleLocationEmitter>(Source);
		SecondLocationEmitter->EmitterName = ParentName;
		Sparkle->GetLODLevel(0)->Modules.Add(MakeLocation(Source, BetweenSetters));
		Sparkle->GetLODLevel(0)->Modules.Add(SecondLocationEmitter);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_DeathLocation"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), ParentName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		const FNiagaraEmitterHandle* SparkleHandle = FindHandle(Converted, TEXT("Sparkle"));
		if (const FVersionedNiagaraEmitterData* SparkleData = SparkleHandle != nullptr ? SparkleHandle->GetEmitterData() : nullptr)
		{
			AddInfo(FString::Printf(TEXT("%s: Sparkle spawn modules %s"), ParentName, *FString::Join(GetModuleScriptNames(*SparkleData, ENiagaraScriptUsage::ParticleSpawnScript), TEXT(", "))));
		}

		const TArray<TArray<FVector>> Positions = SimulateSparkle(Converted, Origins);
		for (int32 OriginIndex = 0; OriginIndex < UE_ARRAY_COUNT(Origins); ++OriginIndex)
		{
			const FVector EventPosition = Origins[OriginIndex] + FVector(300.0, 0.0, 0.0) + BetweenSetters;
			const FVector ParentPosition = Origins[OriginIndex] + FVector(0.0, 500.0, 0.0);
			int32 NumAtParent = 0;
			for (const FVector& Position : Positions[OriginIndex])
			{
				const bool bAtParent = Position.Equals(ParentPosition, 0.5);
				NumAtParent += bAtParent ? 1 : 0;
				TestTrue(FString::Printf(TEXT("%s: Sparkle at %s is at the %s"), ParentName, *Position.ToString(), bParentHasParticles ? TEXT("parent") : TEXT("event")), bParentHasParticles ? bAtParent : Position.Equals(EventPosition, 0.5));
			}
			// 30 Streaks a second, each dying after 0.1s, less the frames a death event takes to arrive.
			TestTrue(FString::Printf(TEXT("%s: one Sparkle per Streaks death (%d)"), ParentName, Positions[OriginIndex].Num()), Positions[OriginIndex].Num() >= 20 && Positions[OriginIndex].Num() <= 30);
			AddInfo(FString::Printf(TEXT("%s, origin %d: %d Sparkle, %d at the parent"), ParentName, OriginIndex, Positions[OriginIndex].Num(), NumAtParent));
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvTrailSourceEventOrderTest, "CascadeConvV2.Events.TrailSourceSendsSolvedPosition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvTrailSourceEventOrderTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleSpriteEmitter* Head = AddEmitter(Source, TEXT("Head"), 10.0f, 2.0f);
	UParticleModuleVelocity* HeadVelocity = NewObject<UParticleModuleVelocity>(Source);
	UDistributionVectorConstant* HeadVelocityValue = NewObject<UDistributionVectorConstant>(HeadVelocity);
	HeadVelocityValue->Constant = FVector(100.0, 0.0, 0.0);
	HeadVelocity->StartVelocity.Distribution = HeadVelocityValue;
	HeadVelocity->StartVelocityRadial.Distribution = MakeConstant(HeadVelocity, 0.0f);
	Head->GetLODLevel(0)->Modules.Add(HeadVelocity);
	UParticleModuleSourceMovement* SourceMovement = NewObject<UParticleModuleSourceMovement>(Source);
	UDistributionVectorConstant* SourceMovementScale = NewObject<UDistributionVectorConstant>(SourceMovement);
	SourceMovementScale->Constant = FVector(1.0);
	SourceMovement->SourceMovementScale.Distribution = SourceMovementScale;
	Head->GetLODLevel(0)->Modules.Add(SourceMovement);

	UParticleSpriteEmitter* Trail = AddEmitter(Source, TEXT("Trail"), 0.0f, 1.0f);
	Trail->GetLODLevel(0)->TypeDataModule = NewObject<UParticleModuleTypeDataRibbon>(Source);
	UParticleModuleTrailSource* TrailSource = NewObject<UParticleModuleTrailSource>(Source);
	TrailSource->SourceMethod = PET2SRCM_Particle;
	TrailSource->SourceName = TEXT("Head");
	Trail->GetLODLevel(0)->Modules.Add(TrailSource);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_TrailOrder"), &Report, FCascadeConvOptions());
	const FNiagaraEmitterHandle* HeadHandle = Converted != nullptr ? FindHandle(Converted, TEXT("Head")) : nullptr;
	const FVersionedNiagaraEmitterData* HeadData = HeadHandle != nullptr ? HeadHandle->GetEmitterData() : nullptr;
	if (!TestNotNull(TEXT("Head data"), HeadData))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	// Cascade's trail reads the source particle after its update, so the event must carry the solved position.
	const TArray<FString> UpdateModules = GetModuleScriptNames(*HeadData, ENiagaraScriptUsage::ParticleUpdateScript);
	AddInfo(FString::Printf(TEXT("Head update modules %s"), *FString::Join(UpdateModules, TEXT(", "))));
	const int32 SolveIndex = UpdateModules.IndexOfByKey(TEXT("SolveForcesAndVelocity"));
	const int32 SourceMovementIndex = UpdateModules.IndexOfByKey(TEXT("SourceMovementModule"));
	const int32 GenerateIndex = UpdateModules.IndexOfByKey(TEXT("GenerateLocationEvent"));
	TestTrue(TEXT("Head solves forces and applies source movement"), SolveIndex != INDEX_NONE && SourceMovementIndex != INDEX_NONE);
	TestTrue(FString::Printf(TEXT("Head sends the location event after solving and source movement (%d, %d, %d)"), SolveIndex, SourceMovementIndex, GenerateIndex), GenerateIndex != INDEX_NONE && GenerateIndex > SolveIndex && GenerateIndex > SourceMovementIndex);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
