// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// Live particles of each emitter after advancing the component a frame; empty once it no longer simulates.
	TArray<int32> TickAndCountEmitters(UNiagaraComponent* Component, int32 NumEmitters)
	{
		TArray<int32> Counts;
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
		{
			for (int32 EmitterIndex = 0; EmitterIndex < NumEmitters; ++EmitterIndex)
			{
				Counts.Add(CapturedCache->GetEmitterNumInstances(EmitterIndex, 0));
			}
		}
		return Counts;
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSystemDelayTest, "CascadeConvV2.Lifecycle.SystemDelay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSystemDelayTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLifecycleTestsPrivate;

	// Cascade adds the system delay, drawn once per activation when ranged, to every emitter's delay on every loop.
	struct FSystemDelayCase
	{
		const TCHAR* Label;
		float Delay;
		float DelayLow;
		bool bUseDelayRange;
	};
	const FSystemDelayCase Cases[] = {
		{ TEXT("constant delay"), 0.3f, 0.0f, false },
		{ TEXT("ranged delay"), 1.0f, 0.1f, true },
	};
	const float Duration = 0.5f;
	const float EmitterDelay = 0.1f;
	const float FrameTime = 1.0f / 30.0f;
	for (const FSystemDelayCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		Source->Delay = Case.Delay;
		Source->DelayLow = Case.DelayLow;
		Source->bUseDelayRange = Case.bUseDelayRange;
		for (const TCHAR* Name : { TEXT("Red"), TEXT("Blue") })
		{
			UParticleSpriteEmitter* Blink = NewObject<UParticleSpriteEmitter>(Source);
			Blink->SetEmitterName(Name);
			Blink->CreateLODLevel(0);
			UParticleLODLevel* Lod = Blink->GetLODLevel(0);
			UDistributionFloatConstant* Rate = NewObject<UDistributionFloatConstant>(Lod->SpawnModule);
			Rate->Constant = 0.0f;
			Lod->SpawnModule->Rate.Distribution = Rate;
			FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
			Burst.Count = 1;
			Burst.CountLow = -1;
			Burst.Time = 0.0f;
			Lod->RequiredModule->EmitterLoops = 0;
			Lod->RequiredModule->EmitterDuration = Duration;
			Lod->RequiredModule->EmitterDelay = EmitterDelay;
			UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
			UDistributionFloatConstant* Lifetime = NewObject<UDistributionFloatConstant>(LifetimeModule);
			Lifetime->Constant = 0.1f;
			LifetimeModule->Lifetime.Distribution = Lifetime;
			Lod->Modules.Add(LifetimeModule);
			Source->Emitters.Add(Blink);
		}

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_SystemDelay"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Label), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);
		TestTrue(FString::Printf(TEXT("%s: system spawn compiles"), Case.Label), Converted->GetSystemSpawnScript()->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(Converted);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		// The frames each emitter's burst appears on, over four seconds.
		TArray<int32> SpawnFrames[2];
		TArray<int32> PreviousCounts = { 0, 0 };
		for (int32 Frame = 0; Frame < 120; ++Frame)
		{
			const TArray<int32> Counts = TickAndCountEmitters(Component, 2);
			if (!TestEqual(FString::Printf(TEXT("%s: frame %d simulates both emitters"), Case.Label, Frame), Counts.Num(), 2))
			{
				break;
			}
			for (int32 EmitterIndex = 0; EmitterIndex < 2; ++EmitterIndex)
			{
				if (Counts[EmitterIndex] > 0 && PreviousCounts[EmitterIndex] == 0)
				{
					SpawnFrames[EmitterIndex].Add(Frame);
				}
			}
			PreviousCounts = Counts;
		}

		if (!TestTrue(FString::Printf(TEXT("%s: both emitters burst at least twice (%d, %d)"), Case.Label, SpawnFrames[0].Num(), SpawnFrames[1].Num()), SpawnFrames[0].Num() >= 2 && SpawnFrames[1].Num() >= 2))
		{
			PreviewScene.RemoveComponent(Component);
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s: both emitters share the delay on every loop (%d and %d bursts)"), Case.Label, SpawnFrames[0].Num(), SpawnFrames[1].Num()), SpawnFrames[0] == SpawnFrames[1]);
		const float FirstBurst = float(SpawnFrames[0][0]) * FrameTime;
		const float MinDelay = EmitterDelay + (Case.bUseDelayRange ? Case.DelayLow : Case.Delay);
		const float MaxDelay = EmitterDelay + Case.Delay;
		TestTrue(FString::Printf(TEXT("%s: the first burst (%gs) waits for the emitter and system delays (%g to %gs)"), Case.Label, FirstBurst, MinDelay, MaxDelay), FirstBurst >= MinDelay - 2.0f * FrameTime && FirstBurst <= MaxDelay + 2.0f * FrameTime);
		const float Period = float(SpawnFrames[0][1] - SpawnFrames[0][0]) * FrameTime;
		TestTrue(FString::Printf(TEXT("%s: each loop repeats the delay (period %gs, first burst %gs)"), Case.Label, Period, FirstBurst), FMath::Abs(Period - (Duration + FirstBurst)) <= 2.0f * FrameTime);

		PreviewScene.RemoveComponent(Component);
		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
