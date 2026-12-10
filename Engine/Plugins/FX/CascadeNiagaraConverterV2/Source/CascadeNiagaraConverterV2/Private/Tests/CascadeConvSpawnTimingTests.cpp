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
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "ParticleEmitterInstances.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/ParticleSystemComponent.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Velocity/ParticleModuleVelocity.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvSpawnTimingTestsPrivate
{
	constexpr float DeltaSeconds = 1.0f / 30.0f;
	constexpr float Speed = 300.0f;

	struct FSpawnCase
	{
		const TCHAR* Label;
		float Rate;
		int32 BurstCount;
		float Lifetime;
		ENiagaraInterpolatedSpawnMode ExpectedMode;
		float BurstTime = 0.0f;
		float AgeTolerance = 1.0e-3f;
	};

	/** Ages and X positions of one side's live particles in a frame, sorted by age. */
	struct FFrameSample
	{
		TArray<float> Ages;
		TArray<float> Positions;
	};

	void SortByAge(FFrameSample& Sample)
	{
		TArray<int32> Order;
		for (int32 Index = 0; Index < Sample.Ages.Num(); ++Index)
		{
			Order.Add(Index);
		}
		Order.Sort([&Sample](int32 A, int32 B) { return Sample.Ages[A] < Sample.Ages[B]; });
		FFrameSample Sorted;
		for (int32 Index : Order)
		{
			Sorted.Ages.Add(Sample.Ages[Index]);
			Sorted.Positions.Add(Sample.Positions[Index]);
		}
		Sample = MoveTemp(Sorted);
	}

	FFrameSample SampleCascade(UParticleSystemComponent* Component)
	{
		FFrameSample Sample;
		for (const FParticleEmitterInstance* Instance : Component->EmitterInstances)
		{
			if (Instance == nullptr || Instance->ParticleData == nullptr || Instance->ParticleIndices == nullptr)
			{
				continue;
			}
			for (int32 ParticleIndex = 0; ParticleIndex < Instance->ActiveParticles; ++ParticleIndex)
			{
				const FBaseParticle& Particle = *reinterpret_cast<const FBaseParticle*>(Instance->ParticleData + Instance->ParticleStride * Instance->ParticleIndices[ParticleIndex]);
				Sample.Ages.Add(Particle.OneOverMaxLifetime > 0.0f ? Particle.RelativeTime / Particle.OneOverMaxLifetime : 0.0f);
				Sample.Positions.Add(Particle.Location.X);
			}
		}
		SortByAge(Sample);
		return Sample;
	}

	FFrameSample SampleNiagara(UNiagaraComponent* Component)
	{
		FFrameSample Sample;
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (!UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, DeltaSeconds) || CapturedCache == nullptr)
		{
			return Sample;
		}
		CapturedCache->ReadFloatAttribute(Sample.Ages, TEXT("Age"), TEXT("Sparks"));
		TArray<FVector> Positions;
		CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), TEXT("Sparks"));
		for (const FVector& Position : Positions)
		{
			Sample.Positions.Add(Position.X);
		}
		Sample.Positions.SetNum(Sample.Ages.Num());
		SortByAge(Sample);
		return Sample;
	}

	FString Describe(const TArray<float>& Values)
	{
		TArray<FString> Parts;
		for (float Value : Values)
		{
			Parts.Add(FString::Printf(TEXT("%.4f"), Value));
		}
		return FString::Join(Parts, TEXT(", "));
	}

	UParticleSystem* MakeSource(const FString& Folder, const FSpawnCase& Case)
	{
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Sparks = NewObject<UParticleSpriteEmitter>(Source);
		Sparks->SetEmitterName(TEXT("Sparks"));
		Sparks->CreateLODLevel(0);
		UParticleLODLevel* Lod = Sparks->GetLODLevel(0);
		UDistributionFloatConstant* Rate = NewObject<UDistributionFloatConstant>(Lod->SpawnModule);
		Rate->Constant = Case.Rate;
		Lod->SpawnModule->Rate.Distribution = Rate;
		if (Case.BurstCount > 0)
		{
			FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
			Burst.Count = Case.BurstCount;
			Burst.CountLow = -1;
			Burst.Time = Case.BurstTime;
		}
		Lod->RequiredModule->EmitterLoops = 0;
		Lod->RequiredModule->EmitterDuration = 1.0f;

		UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
		UDistributionFloatConstant* Lifetime = NewObject<UDistributionFloatConstant>(LifetimeModule);
		Lifetime->Constant = Case.Lifetime;
		LifetimeModule->Lifetime.Distribution = Lifetime;
		Lod->Modules.Add(LifetimeModule);

		UParticleModuleVelocity* VelocityModule = NewObject<UParticleModuleVelocity>(Source);
		UDistributionVectorConstant* Velocity = NewObject<UDistributionVectorConstant>(VelocityModule);
		Velocity->Constant = FVector(Speed, 0.0, 0.0);
		VelocityModule->StartVelocity.Distribution = Velocity;
		UDistributionFloatConstant* Radial = NewObject<UDistributionFloatConstant>(VelocityModule);
		Radial->Constant = 0.0f;
		VelocityModule->StartVelocityRadial.Distribution = Radial;
		Lod->Modules.Add(VelocityModule);

		Source->Emitters.Add(Sparks);
		Source->UpdateAllModuleLists();
		return Source;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSpawnFrameMatchesCascadeTest, "CascadeConvV2.Lifecycle.SpawnFrameMatchesCascade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSpawnFrameMatchesCascadeTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSpawnTimingTestsPrivate;

	// Cascade starts a particle at the age it reached within its spawn frame (zero for a burst) and moves it by its velocity over
	// that time, then draws it for one frame past its lifetime, as it kills before ageing. Every frame must match Cascade's count,
	// ages and positions. Niagara starts a mid-frame burst at its time within the frame, where Cascade starts it at age zero.
	// Lifetimes stay off whole frames and spawn intervals, where either side's kill test is down to rounding. The mid-frame burst's
	// head start also ends it a frame early when its lifetime is within that head start past a whole frame, so its lifetime avoids that.
	const FSpawnCase Cases[] = {
		{ TEXT("burst"), 0.0f, 4, 0.105f, ENiagaraInterpolatedSpawnMode::RunUpdateScript },
		{ TEXT("mid-loop burst"), 0.0f, 4, 0.12f, ENiagaraInterpolatedSpawnMode::RunUpdateScript, 0.51f, 0.0101f },
		{ TEXT("spawn rate"), 90.0f, 0, 0.105f, ENiagaraInterpolatedSpawnMode::Interpolation },
	};
	for (const FSpawnCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeSource(Folder, Case);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_SpawnFrame"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Label), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s: full delta time on spawn"), Case.Label), Converted->UsesFullDeltaTimeOnSpawn());
		TestEqual(FString::Printf(TEXT("%s: interpolated spawn mode"), Case.Label), static_cast<int32>(Converted->GetEmitterHandles()[0].GetEmitterData()->InterpolatedSpawnMode), static_cast<int32>(Case.ExpectedMode));
		Converted->WaitForCompilationComplete(true);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UParticleSystemComponent* CascadeComponent = NewObject<UParticleSystemComponent>();
		CascadeComponent->SetTemplate(Source);
		PreviewScene.AddComponent(CascadeComponent, FTransform::Identity);
		CascadeComponent->ActivateSystem(true);
		CascadeComponent->ResetBurstLists();
		CascadeComponent->SetComponentTickEnabled(false);

		UNiagaraComponent* NiagaraComponent = NewObject<UNiagaraComponent>();
		NiagaraComponent->SetAllowScalability(false);
		NiagaraComponent->SetAsset(Converted);
		NiagaraComponent->SetForceSolo(true);
		PreviewScene.AddComponent(NiagaraComponent, FTransform::Identity);
		NiagaraComponent->Activate(true);
		NiagaraComponent->SetComponentTickEnabled(false);

		for (int32 Frame = 0; Frame < 24; ++Frame)
		{
			CascadeComponent->TickComponent(DeltaSeconds, LEVELTICK_All, nullptr);
			const FFrameSample CascadeSample = SampleCascade(CascadeComponent);
			const FFrameSample NiagaraSample = SampleNiagara(NiagaraComponent);
			if (CascadeSample.Ages.IsEmpty() && NiagaraSample.Ages.IsEmpty())
			{
				continue;
			}
			const FString Context = FString::Printf(TEXT("%s frame %d (Cascade ages [%s], Niagara ages [%s])"), Case.Label, Frame, *Describe(CascadeSample.Ages), *Describe(NiagaraSample.Ages));
			if (!TestEqual(FString::Printf(TEXT("%s: particle count"), *Context), NiagaraSample.Ages.Num(), CascadeSample.Ages.Num()))
			{
				continue;
			}
			float MaxAgeError = 0.0f;
			float MaxPositionError = 0.0f;
			for (int32 Index = 0; Index < CascadeSample.Ages.Num(); ++Index)
			{
				MaxAgeError = FMath::Max(MaxAgeError, FMath::Abs(NiagaraSample.Ages[Index] - CascadeSample.Ages[Index]));
				MaxPositionError = FMath::Max(MaxPositionError, FMath::Abs(NiagaraSample.Positions[Index] - CascadeSample.Positions[Index]));
			}
			TestTrue(FString::Printf(TEXT("%s: ages match (max error %g)"), *Context, MaxAgeError), MaxAgeError < Case.AgeTolerance);
			TestTrue(FString::Printf(TEXT("%s: positions match (max error %g)"), *Context, MaxPositionError), MaxPositionError < Case.AgeTolerance * Speed + 0.5f);
		}

		PreviewScene.RemoveComponent(NiagaraComponent);
		PreviewScene.RemoveComponent(CascadeComponent);
		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
