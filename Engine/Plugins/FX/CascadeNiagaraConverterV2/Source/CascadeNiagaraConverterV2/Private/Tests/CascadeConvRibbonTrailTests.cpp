// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionFloatUniform.h"
#include "Distributions/DistributionVectorUniform.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/Event/ParticleModuleEventReceiverSpawn.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Size/ParticleModuleSize.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataRibbon.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvRibbonTrailTestsPrivate
{
	// A one-trail ribbon with a random lifetime and size. With DisabledFirstLifetime above zero, a disabled constant Lifetime
	// module of that value comes first.
	UParticleSystem* MakeTrailSource(const FString& Folder, float DisabledFirstLifetime)
	{
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Trail = NewObject<UParticleSpriteEmitter>(Source);
		Trail->SetEmitterName(TEXT("Trail"));
		Trail->CreateLODLevel(0);
		UParticleLODLevel* Lod = Trail->GetLODLevel(0);
		UDistributionFloatConstant* Rate = NewObject<UDistributionFloatConstant>(Lod->SpawnModule);
		Rate->Constant = 30.0f;
		Lod->SpawnModule->Rate.Distribution = Rate;
		UParticleModuleTypeDataRibbon* Ribbon = NewObject<UParticleModuleTypeDataRibbon>(Source);
		Ribbon->MaxTrailCount = 1;
		Lod->TypeDataModule = Ribbon;

		if (DisabledFirstLifetime > 0.0f)
		{
			UParticleModuleLifetime* Disabled = NewObject<UParticleModuleLifetime>(Source);
			UDistributionFloatConstant* DisabledValue = NewObject<UDistributionFloatConstant>(Disabled);
			DisabledValue->Constant = DisabledFirstLifetime;
			Disabled->Lifetime.Distribution = DisabledValue;
			Disabled->bEnabled = false;
			Lod->Modules.Add(Disabled);
		}

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		UDistributionFloatUniform* LifetimeRange = NewObject<UDistributionFloatUniform>(Lifetime);
		LifetimeRange->Min = 1.5f;
		LifetimeRange->Max = 3.0f;
		Lifetime->Lifetime.Distribution = LifetimeRange;
		Lod->Modules.Add(Lifetime);

		UParticleModuleSize* Size = NewObject<UParticleModuleSize>(Source);
		UDistributionVectorUniform* SizeRange = NewObject<UDistributionVectorUniform>(Size);
		SizeRange->Min = FVector(30.0);
		SizeRange->Max = FVector(40.0);
		Size->StartSize.Distribution = SizeRange;
		Lod->Modules.Add(Size);
		Source->Emitters.Add(Trail);
		return Source;
	}

	// The Trail particles' lifetimes and ribbon widths after a second at 30 frames a second.
	void SimulateTrail(UNiagaraSystem* System, TArray<float>& OutLifetimes, TArray<float>& OutWidths)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			OutLifetimes.Reset();
			OutWidths.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadFloatAttribute(OutLifetimes, TEXT("Lifetime"), TEXT("Trail"));
				CapturedCache->ReadFloatAttribute(OutWidths, TEXT("RibbonWidth"), TEXT("Trail"));
			}
		}
		PreviewScene.RemoveComponent(Component);
	}

	void GetRange(TConstArrayView<float> Values, float& OutMin, float& OutMax)
	{
		OutMin = TNumericLimits<float>::Max();
		OutMax = TNumericLimits<float>::Lowest();
		for (const float Value : Values)
		{
			OutMin = FMath::Min(OutMin, Value);
			OutMax = FMath::Max(OutMax, Value);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvRibbonTrailSharesLifetimeTest, "CascadeConvV2.Ribbon.TrailSharesLifetimeAndSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvRibbonTrailSharesLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvRibbonTrailTestsPrivate;

	// Cascade picks a trail's lifetime and size for its first particle and gives every later particle the same, so a random
	// lifetime and size are one value along the whole trail. The lifetime comes from the first Lifetime module even when it is
	// disabled, as GetParticleLifetimeAndSize reads SpawnModules, which keeps disabled modules.
	struct FCase
	{
		const TCHAR* Name;
		float DisabledFirstLifetime;
	};
	const FCase Cases[] = {
		{ TEXT("Random lifetime"), 0.0f },
		{ TEXT("Disabled first Lifetime"), 2.5f },
	};

	for (const FCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeTrailSource(Folder, Case.DisabledFirstLifetime);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_RibbonTrail"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Name), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		TArray<float> Lifetimes;
		TArray<float> Widths;
		SimulateTrail(Converted, Lifetimes, Widths);

		// The trail is never empty within its shortest lifetime, so all of its particles belong to the first trail.
		float MinLifetime = 0.0f;
		float MaxLifetime = 0.0f;
		GetRange(Lifetimes, MinLifetime, MaxLifetime);
		float MinWidth = 0.0f;
		float MaxWidth = 0.0f;
		GetRange(Widths, MinWidth, MaxWidth);
		TestTrue(FString::Printf(TEXT("%s: the trail has particles (%d)"), Case.Name, Lifetimes.Num()), Lifetimes.Num() > 20 && Widths.Num() == Lifetimes.Num());
		TestTrue(FString::Printf(TEXT("%s: every particle has the trail's lifetime (%.3f to %.3f)"), Case.Name, MinLifetime, MaxLifetime), Lifetimes.Num() > 0 && MaxLifetime - MinLifetime < 1.0e-4f && MinLifetime >= 1.5f && MaxLifetime <= 3.0f);
		if (Case.DisabledFirstLifetime > 0.0f)
		{
			TestTrue(FString::Printf(TEXT("%s: the lifetime is the disabled module's (%.3f)"), Case.Name, MinLifetime), FMath::IsNearlyEqual(MinLifetime, Case.DisabledFirstLifetime, 1.0e-4f));
		}
		TestTrue(FString::Printf(TEXT("%s: every particle has the trail's width, twice its size (%.3f to %.3f)"), Case.Name, MinWidth, MaxWidth), Widths.Num() > 0 && MaxWidth - MinWidth < 1.0e-3f && MinWidth >= 60.0f && MaxWidth <= 80.0f);

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvRibbonTrailDeathEventsTest, "CascadeConvV2.Ribbon.TrailDeathEventsEnd",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvRibbonTrailDeathEventsTest::RunTest(const FString& Parameters)
{
	// A one-trail ribbon spawning for half a second sends its last death event its trail lifetime later, so a receiver that only
	// spawns from those events runs one loop until then: a second without a Lifetime module or for a sample at or below zero, the
	// first one's value when it is disabled.
	struct FCase
	{
		const TCHAR* Name;
		bool bDisabledFirstLifetime;
		bool bRangeBelowZero;
		float MinLoopDuration;
	};
	const FCase Cases[] = {
		{ TEXT("No Lifetime module"), false, false, 1.5f },
		{ TEXT("Disabled first Lifetime"), true, false, 2.5f },
		{ TEXT("Lifetime range below zero"), false, true, 1.5f },
	};

	for (const FCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Trail = NewObject<UParticleSpriteEmitter>(Source);
		Trail->SetEmitterName(TEXT("Trail"));
		Trail->CreateLODLevel(0);
		UParticleLODLevel* TrailLod = Trail->GetLODLevel(0);
		UDistributionFloatConstant* Rate = NewObject<UDistributionFloatConstant>(TrailLod->SpawnModule);
		Rate->Constant = 30.0f;
		TrailLod->SpawnModule->Rate.Distribution = Rate;
		TrailLod->RequiredModule->EmitterDuration = 0.5f;
		TrailLod->RequiredModule->EmitterLoops = 1;
		UParticleModuleTypeDataRibbon* Ribbon = NewObject<UParticleModuleTypeDataRibbon>(Source);
		Ribbon->MaxTrailCount = 1;
		TrailLod->TypeDataModule = Ribbon;
		if (Case.bDisabledFirstLifetime)
		{
			for (const float Value : { 2.0f, 0.2f })
			{
				UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
				UDistributionFloatConstant* LifetimeValue = NewObject<UDistributionFloatConstant>(Lifetime);
				LifetimeValue->Constant = Value;
				Lifetime->Lifetime.Distribution = LifetimeValue;
				Lifetime->bEnabled = Value < 1.0f;
				TrailLod->Modules.Add(Lifetime);
			}
		}
		if (Case.bRangeBelowZero)
		{
			UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
			UDistributionFloatUniform* LifetimeRange = NewObject<UDistributionFloatUniform>(Lifetime);
			LifetimeRange->Min = -1.0f;
			LifetimeRange->Max = 0.5f;
			Lifetime->Lifetime.Distribution = LifetimeRange;
			TrailLod->Modules.Add(Lifetime);
		}
		UParticleModuleEventGenerator* Generator = NewObject<UParticleModuleEventGenerator>(Source);
		FParticleEvent_GenerateInfo& EventInfo = Generator->Events.AddDefaulted_GetRef();
		EventInfo.Type = EPET_Death;
		EventInfo.CustomName = TEXT("TrailDeath");
		TrailLod->Modules.Add(Generator);
		Source->Emitters.Add(Trail);

		UParticleSpriteEmitter* Sparks = NewObject<UParticleSpriteEmitter>(Source);
		Sparks->SetEmitterName(TEXT("Sparks"));
		Sparks->CreateLODLevel(0);
		UParticleLODLevel* SparksLod = Sparks->GetLODLevel(0);
		UDistributionFloatConstant* NoRate = NewObject<UDistributionFloatConstant>(SparksLod->SpawnModule);
		NoRate->Constant = 0.0f;
		SparksLod->SpawnModule->Rate.Distribution = NoRate;
		SparksLod->RequiredModule->EmitterDuration = 0.1f;
		SparksLod->RequiredModule->EmitterLoops = 1;
		UParticleModuleEventReceiverSpawn* Receiver = NewObject<UParticleModuleEventReceiverSpawn>(Source);
		Receiver->EventName = TEXT("TrailDeath");
		Receiver->EventGeneratorType = EPET_Death;
		UDistributionFloatConstant* SpawnCount = NewObject<UDistributionFloatConstant>(Receiver);
		SpawnCount->Constant = 1.0f;
		Receiver->SpawnCount.Distribution = SpawnCount;
		SparksLod->Modules.Add(Receiver);
		Source->Emitters.Add(Sparks);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_TrailDeathEvents"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Name), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}

		const TCHAR* const OneLoop = TEXT("converted to one ");
		float LoopDuration = -1.0f;
		bool bInfinite = false;
		for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : EmitterReport.Messages)
			{
				bInfinite |= Message.Message.Contains(TEXT("converted to infinite looping"));
				const int32 OneLoopIndex = Message.Message.Find(OneLoop);
				if (OneLoopIndex != INDEX_NONE)
				{
					LoopDuration = FCString::Atof(*Message.Message.Mid(OneLoopIndex + FCString::Strlen(OneLoop)));
				}
			}
		}
		TestFalse(FString::Printf(TEXT("%s: the receiver does not loop forever"), Case.Name), bInfinite);
		TestTrue(FString::Printf(TEXT("%s: the receiver runs until the trail's last death (%.3f, at least %.3f)"), Case.Name, LoopDuration, Case.MinLoopDuration), LoopDuration >= Case.MinLoopDuration);

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
