// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionFloatConstantCurve.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraScript.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Color/ParticleModuleColorOverLife.h"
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
	// Live particles after advancing the component a frame, and the Rocks emitter's colors; -1 once it no longer simulates.
	int32 TickAndCount(UNiagaraComponent* Component, TArray<FLinearColor>* OutColors = nullptr)
	{
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (!UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) || CapturedCache == nullptr)
		{
			return -1;
		}
		if (OutColors != nullptr)
		{
			OutColors->Reset();
			CapturedCache->ReadColorAttribute(*OutColors, TEXT("Color"), TEXT("Rocks"));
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
		// Alpha fades from 1 to 0 over life, which immortal particles never start.
		UParticleModuleColorOverLife* ColorOverLife = NewObject<UParticleModuleColorOverLife>(Source);
		UDistributionVectorConstant* White = NewObject<UDistributionVectorConstant>(ColorOverLife);
		White->Constant = FVector::OneVector;
		ColorOverLife->ColorOverLife.Distribution = White;
		UDistributionFloatConstantCurve* Fade = NewObject<UDistributionFloatConstantCurve>(ColorOverLife);
		Fade->ConstantCurve.AddPoint(0.0f, 1.0f);
		Fade->ConstantCurve.AddPoint(1.0f, 0.0f);
		ColorOverLife->AlphaOverLife.Distribution = Fade;
		Lod->Modules.Add(ColorOverLife);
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
		TArray<FLinearColor> Colors;
		for (int32 Frame = 0; Frame < 60; ++Frame)
		{
			Count = TickAndCount(Component, &Colors);
		}
		TestEqual(FString::Printf(TEXT("%s: the burst outlives the emitter's one second loop"), CaseName), Count, 3);
		// Cascade's immortal particles never age, so over-life curves keep their first value.
		float MinAlpha = 1.0f;
		for (const FLinearColor& Color : Colors)
		{
			MinAlpha = FMath::Min(MinAlpha, Color.A);
		}
		TestTrue(FString::Printf(TEXT("%s: colors read (%d)"), CaseName, Colors.Num()), Colors.Num() == 3);
		TestTrue(FString::Printf(TEXT("%s: the particles keep the curve's first alpha (%g)"), CaseName, MinAlpha), MinAlpha > 0.999f);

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvZeroDurationNeverLoopsTest, "CascadeConvV2.Lifecycle.ZeroDurationNeverLoops",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvZeroDurationNeverLoopsTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLifecycleTestsPrivate;

	// Cascade only loops a positive emitter duration, so a zero duration is one endless loop: a burst fires once, whatever
	// the loop count, and a spawn rate keeps spawning.
	struct FZeroDurationCase
	{
		const TCHAR* Label;
		int32 Loops;
		float Rate;
		int32 BurstCount;
		bool bRanged;
	};
	const FZeroDurationCase Cases[] = {
		{ TEXT("infinite loops, one burst"), 0, 0.0f, 1, false },
		{ TEXT("one loop, spawn rate"), 1, 30.0f, 0, false },
		{ TEXT("ranged zero duration, one burst"), 0, 0.0f, 1, true },
	};
	for (const FZeroDurationCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Glow = NewObject<UParticleSpriteEmitter>(Source);
		Glow->SetEmitterName(TEXT("Glow"));
		Glow->CreateLODLevel(0);
		UParticleLODLevel* Lod = Glow->GetLODLevel(0);
		UDistributionFloatConstant* Rate = NewObject<UDistributionFloatConstant>(Lod->SpawnModule);
		Rate->Constant = Case.Rate;
		Lod->SpawnModule->Rate.Distribution = Rate;
		if (Case.BurstCount > 0)
		{
			FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
			Burst.Count = Case.BurstCount;
			Burst.CountLow = -1;
			Burst.Time = 0.0f;
		}
		Lod->RequiredModule->EmitterLoops = Case.Loops;
		Lod->RequiredModule->EmitterDuration = 0.0f;
		Lod->RequiredModule->EmitterDurationLow = 0.0f;
		Lod->RequiredModule->bEmitterDurationUseRange = Case.bRanged;
		UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
		UDistributionFloatConstant* Lifetime = NewObject<UDistributionFloatConstant>(LifetimeModule);
		Lifetime->Constant = 10.0f;
		LifetimeModule->Lifetime.Distribution = Lifetime;
		Lod->Modules.Add(LifetimeModule);
		Source->Emitters.Add(Glow);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_ZeroDuration"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Label), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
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

		// Two seconds at 30 fps; particles live ten, so a spawning emitter grows through both.
		int32 CountAtOneSecond = 0;
		int32 Count = 0;
		for (int32 Frame = 0; Frame < 60; ++Frame)
		{
			Count = TickAndCount(Component);
			if (Frame == 29)
			{
				CountAtOneSecond = Count;
			}
		}
		if (Case.BurstCount > 0)
		{
			TestEqual(FString::Printf(TEXT("%s: the burst fires once"), Case.Label), Count, Case.BurstCount);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("%s: the emitter keeps spawning (%d after one second, %d after two)"), Case.Label, CountAtOneSecond, Count), CountAtOneSecond >= 25 && Count - CountAtOneSecond >= 25);
		}

		PreviewScene.RemoveComponent(Component);
		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
