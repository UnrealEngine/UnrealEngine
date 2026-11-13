// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/Event/ParticleModuleEventReceiverSpawn.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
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
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvDeathEventTest, "CascadeConvV2.Events.DeathEventSpawn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvDeathEventTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEventTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleSpriteEmitter* Streaks = AddEmitter(Source, TEXT("Streaks"), 30.0f, 0.1f);
	UParticleModuleEventGenerator* Generator = NewObject<UParticleModuleEventGenerator>(Source);
	FParticleEvent_GenerateInfo& DeathInfo = Generator->Events.AddDefaulted_GetRef();
	DeathInfo.Type = EPET_Death;
	DeathInfo.CustomName = TEXT("SparkDeath");
	Streaks->GetLODLevel(0)->Modules.Add(Generator);
	UParticleModuleVelocity* StreakVelocity = NewObject<UParticleModuleVelocity>(Source);
	UDistributionVectorConstant* StreakVelocityValue = NewObject<UDistributionVectorConstant>(StreakVelocity);
	StreakVelocityValue->Constant = FVector(100.0f, 0.0f, 0.0f);
	StreakVelocity->StartVelocity.Distribution = StreakVelocityValue;
	StreakVelocity->StartVelocityRadial.Distribution = MakeConstant(StreakVelocity, 0.0f);
	Streaks->GetLODLevel(0)->Modules.Add(StreakVelocity);

	UParticleSpriteEmitter* Sparkle = AddEmitter(Source, TEXT("Sparkle"), 0.0f, 2.0f);
	UParticleModuleEventReceiverSpawn* Receiver = NewObject<UParticleModuleEventReceiverSpawn>(Source);
	Receiver->EventName = TEXT("SparkDeath");
	Receiver->EventGeneratorType = EPET_Death;
	Receiver->SpawnCount.Distribution = MakeConstant(Receiver, 1.0f);
	Receiver->bInheritVelocity = true;
	Sparkle->GetLODLevel(0)->Modules.Add(Receiver);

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

#endif
