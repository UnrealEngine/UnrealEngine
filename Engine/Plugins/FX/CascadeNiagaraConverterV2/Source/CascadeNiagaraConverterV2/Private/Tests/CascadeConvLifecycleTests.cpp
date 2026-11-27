// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScript.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvLifecycleTestsPrivate
{
	// Live particles after advancing the component a frame; -1 once it no longer simulates.
	int32 TickAndCount(UNiagaraComponent* Component)
	{
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (!UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) || CapturedCache == nullptr)
		{
			return -1;
		}
		return CapturedCache->GetEmitterNumInstances(0, 0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvImmortalParticlesOutliveLoopsTest, "CascadeConvV2.Lifecycle.ImmortalParticlesOutliveLoops",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvImmortalParticlesOutliveLoopsTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLifecycleTestsPrivate;

	// No Lifetime module, and a Lifetime module of zero, both make immortal particles.
	for (const bool bZeroLifetimeModule : { false, true })
	{
		const TCHAR* CaseName = bZeroLifetimeModule ? TEXT("Zero lifetime") : TEXT("No lifetime module");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		// One 1 second loop bursting 3 particles: Cascade keeps them after the loop until the component deactivates.
		UParticleSpriteEmitter* Rocks = NewObject<UParticleSpriteEmitter>(Source);
		Rocks->SetEmitterName(TEXT("Rocks"));
		Rocks->CreateLODLevel(0);
		UParticleLODLevel* Lod = Rocks->GetLODLevel(0);
		UDistributionFloatConstant* Rate = NewObject<UDistributionFloatConstant>(Lod->SpawnModule);
		Rate->Constant = 0.0f;
		Lod->SpawnModule->Rate.Distribution = Rate;
		FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
		Burst.Count = 3;
		Burst.CountLow = -1;
		Burst.Time = 0.0f;
		Lod->RequiredModule->EmitterLoops = 1;
		Lod->RequiredModule->EmitterDuration = 1.0f;
		Lod->RequiredModule->bKillOnDeactivate = true;
		if (bZeroLifetimeModule)
		{
			UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
			UDistributionFloatConstant* Lifetime = NewObject<UDistributionFloatConstant>(LifetimeModule);
			Lifetime->Constant = 0.0f;
			LifetimeModule->Lifetime.Distribution = Lifetime;
			Lod->Modules.Add(LifetimeModule);
		}
		Source->Emitters.Add(Rocks);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_Immortal"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), CaseName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);
		for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
		{
			TArray<UNiagaraScript*> Scripts;
			Handle.GetEmitterData()->GetScripts(Scripts, false);
			for (const UNiagaraScript* Script : Scripts)
			{
				TestTrue(FString::Printf(TEXT("%s: %s script %s compiles"), CaseName, *Handle.GetName().ToString(), *Script->GetName()), Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);
			}
		}

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(Converted);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		int32 Count = 0;
		for (int32 Frame = 0; Frame < 60; ++Frame)
		{
			Count = TickAndCount(Component);
		}
		TestEqual(FString::Printf(TEXT("%s: the burst outlives the emitter's one second loop"), CaseName), Count, 3);

		Component->Deactivate();
		for (int32 Frame = 0; Frame < 5 && Count > 0; ++Frame)
		{
			Count = TickAndCount(Component);
		}
		TestTrue(FString::Printf(TEXT("%s: deactivating the component kills them (%d left)"), CaseName, Count), Count <= 0);

		PreviewScene.RemoveComponent(Component);
		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
