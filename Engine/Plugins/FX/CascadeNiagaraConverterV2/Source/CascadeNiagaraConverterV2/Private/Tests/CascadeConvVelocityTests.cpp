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
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Acceleration/ParticleModuleAcceleration.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/Location/ParticleModuleLocation.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/Velocity/ParticleModuleVelocity.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvVelocityTestsPrivate
{
	UDistributionFloatConstant* MakeFloat(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	UDistributionVectorConstant* MakeVector(UObject* Outer, const FVector& Value)
	{
		UDistributionVectorConstant* Distribution = NewObject<UDistributionVectorConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	// The largest magnitude of a vector attribute over the live Dust particles after a third of a second.
	double SimulateMaxMagnitude(UNiagaraSystem* System, const TCHAR* AttributeName, const FTransform& OwnerTransform)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, OwnerTransform);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		TArray<float> Values;
		for (int32 Frame = 0; Frame < 10; ++Frame)
		{
			Values.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				TArray<FFloat16> Halfs;
				TArray<int32> Ints;
				CapturedCache->ReadAttribute(Values, Halfs, Ints, AttributeName, TEXT("Dust"));
			}
		}
		PreviewScene.RemoveComponent(Component);

		// Component-major: every particle's X, then Y, then Z.
		const int32 NumParticles = Values.Num() / 3;
		double MaxMagnitude = 0.0;
		for (int32 Index = 0; Index < NumParticles; ++Index)
		{
			const FVector Value(Values[Index], Values[NumParticles + Index], Values[2 * NumParticles + Index]);
			MaxMagnitude = FMath::Max(MaxMagnitude, Value.Size());
		}
		return MaxMagnitude;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvVelocityApplyOwnerScaleTest, "CascadeConvV2.Velocity.ApplyOwnerScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvVelocityApplyOwnerScaleTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvVelocityTestsPrivate;

	enum class EOwnerScaleCase : uint8
	{
		StartVelocity,
		RadialVelocity,
		Acceleration,
	};
	struct FVelocityCase
	{
		const TCHAR* Label;
		EOwnerScaleCase Kind;
		const TCHAR* Attribute;
		bool bGpu;
		bool bLocalAlwaysInWorldSpace;
		double ExpectedRatio;
		// Largest magnitude without the flag; 0 skips the check.
		double ExpectedUnflagged;
	};

	// Cascade multiplies these by the component scale when Apply Owner Scale is set (UParticleModuleVelocity::SpawnEx,
	// UParticleModuleAcceleration::Spawn), whatever the converter's Owner Scale option. GPU emitters take acceleration
	// from the unscaled compiled constant instead. A local-space Always In World Space acceleration goes through the
	// scaled component's InverseTransformVector every update, so without the flag the local velocity grows at 100 / 3
	// per second: about 11.1 for the oldest particle after ten 1/30 s frames.
	const FTransform OwnerTransform(FRotator(0.0, 30.0, 0.0), FVector(1200.0, -800.0, 300.0), FVector(3.0));
	const FVelocityCase Cases[] = {
		{ TEXT("start velocity"), EOwnerScaleCase::StartVelocity, TEXT("Velocity"), false, false, 3.0, 0.0 },
		{ TEXT("radial velocity"), EOwnerScaleCase::RadialVelocity, TEXT("Velocity"), false, false, 3.0, 0.0 },
		{ TEXT("acceleration"), EOwnerScaleCase::Acceleration, TEXT("Acceleration"), false, false, 3.0, 0.0 },
		{ TEXT("GPU acceleration"), EOwnerScaleCase::Acceleration, TEXT("Acceleration"), true, false, 1.0, 0.0 },
		{ TEXT("local-space always-world acceleration"), EOwnerScaleCase::Acceleration, TEXT("Velocity"), false, true, 3.0, 100.0 / 3.0 * (10.0 / 30.0) },
	};
	for (const FVelocityCase& Case : Cases)
	{
		double Magnitudes[2] = { 0.0, 0.0 };
		for (int32 FlagIndex = 0; FlagIndex < 2; ++FlagIndex)
		{
			const bool bApplyOwnerScale = FlagIndex == 1;
			const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
			UParticleSpriteEmitter* Dust = NewObject<UParticleSpriteEmitter>(Source);
			Dust->SetEmitterName(TEXT("Dust"));
			Dust->CreateLODLevel(0);
			UParticleLODLevel* Lod = Dust->GetLODLevel(0);
			Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 60.0f);
			if (Case.bGpu)
			{
				Lod->TypeDataModule = NewObject<UParticleModuleTypeDataGpu>(Source);
			}

			UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
			Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 2.0f);
			Lod->Modules.Add(Lifetime);
			if (Case.Kind == EOwnerScaleCase::Acceleration)
			{
				UParticleModuleAcceleration* Acceleration = NewObject<UParticleModuleAcceleration>(Source);
				Acceleration->Acceleration.Distribution = MakeVector(Acceleration, FVector(0.0, 0.0, 100.0));
				Acceleration->bApplyOwnerScale = bApplyOwnerScale;
				Acceleration->bAlwaysInWorldSpace = Case.bLocalAlwaysInWorldSpace;
				Lod->RequiredModule->bUseLocalSpace = Case.bLocalAlwaysInWorldSpace;
				Lod->Modules.Add(Acceleration);
			}
			else
			{
				// Radial velocity points away from the emitter origin, so particles need an offset from it.
				UParticleModuleLocation* Location = NewObject<UParticleModuleLocation>(Source);
				Location->StartLocation.Distribution = MakeVector(Location, FVector(50.0, 0.0, 0.0));
				UParticleModuleVelocity* Velocity = NewObject<UParticleModuleVelocity>(Source);
				const bool bRadial = Case.Kind == EOwnerScaleCase::RadialVelocity;
				Velocity->StartVelocity.Distribution = MakeVector(Velocity, bRadial ? FVector::ZeroVector : FVector(100.0, 0.0, 0.0));
				Velocity->StartVelocityRadial.Distribution = MakeFloat(Velocity, bRadial ? 50.0f : 0.0f);
				Velocity->bApplyOwnerScale = bApplyOwnerScale;
				Lod->Modules.Append({ Location, Velocity });
			}
			Source->Emitters.Add(Dust);

			FCascadeConvConversionReport Report;
			UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_OwnerScaleVelocity"), &Report, FCascadeConvOptions());
			if (TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Label), Converted))
			{
				Converted->RequestCompile(false);
				Converted->WaitForCompilationComplete(true);
				Magnitudes[FlagIndex] = SimulateMaxMagnitude(Converted, Case.Attribute, OwnerTransform);
			}
			CascadeConvMaterialTests::CleanupAssets(Folder);
		}

		TestTrue(FString::Printf(TEXT("%s: has a value without the flag (%f)"), Case.Label, Magnitudes[0]), Magnitudes[0] > 1.0);
		const double Ratio = Magnitudes[0] > 1.0 ? Magnitudes[1] / Magnitudes[0] : 0.0;
		TestTrue(FString::Printf(TEXT("%s: Apply Owner Scale gives ratio %f (expected %f)"), Case.Label, Ratio, Case.ExpectedRatio), FMath::IsNearlyEqual(Ratio, Case.ExpectedRatio, 0.01));
		if (Case.ExpectedUnflagged > 0.0)
		{
			TestTrue(FString::Printf(TEXT("%s: unflagged magnitude %f is about %f"), Case.Label, Magnitudes[0], Case.ExpectedUnflagged), FMath::IsNearlyEqual(Magnitudes[0], Case.ExpectedUnflagged, Case.ExpectedUnflagged * 0.2));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvStackedAccelerationTest, "CascadeConvV2.Velocity.StackedAccelerationsAdd",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvStackedAccelerationTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvVelocityTestsPrivate;

	// A CPU emitter applies every Acceleration module, so a gravity module and an equally strong sideways one together accelerate
	// by their sum, about 1.41 times either alone; a GPU emitter compiles one constant that each module overwrites, so only the
	// sideways one applies there.
	const FVector Accelerations[] = { FVector(0.0, 0.0, -300.0), FVector(300.0, 0.0, 0.0) };
	for (const bool bGpu : { false, true })
	{
		const TCHAR* CaseName = bGpu ? TEXT("GPU") : TEXT("CPU");
		const double ExpectedAcceleration = bGpu ? Accelerations[1].Size() : (Accelerations[0] + Accelerations[1]).Size();

		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Dust = NewObject<UParticleSpriteEmitter>(Source);
		Dust->SetEmitterName(TEXT("Dust"));
		Dust->CreateLODLevel(0);
		UParticleLODLevel* Lod = Dust->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 60.0f);
		if (bGpu)
		{
			Lod->TypeDataModule = NewObject<UParticleModuleTypeDataGpu>(Source);
		}
		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 2.0f);
		Lod->Modules.Add(Lifetime);
		for (const FVector& Value : Accelerations)
		{
			UParticleModuleAcceleration* Acceleration = NewObject<UParticleModuleAcceleration>(Source);
			Acceleration->Acceleration.Distribution = MakeVector(Acceleration, Value);
			Lod->Modules.Add(Acceleration);
		}
		Source->Emitters.Add(Dust);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_StackedAcceleration"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), CaseName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		// The oldest particles have accelerated for close to the ten frames simulated.
		const double MaxSpeed = SimulateMaxMagnitude(Converted, TEXT("Velocity"), FTransform::Identity);
		const double Expected = ExpectedAcceleration * (10.0 / 30.0);
		TestTrue(FString::Printf(TEXT("%s: the fastest particle (%.2f) moves at Cascade's speed (%.2f)"), CaseName, MaxSpeed, Expected), MaxSpeed > Expected * 0.85 && MaxSpeed < Expected * 1.05);

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
