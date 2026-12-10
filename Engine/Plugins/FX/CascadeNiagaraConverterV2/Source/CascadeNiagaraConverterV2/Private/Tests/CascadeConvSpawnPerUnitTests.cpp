// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Spawn/ParticleModuleSpawnPerUnit.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvSpawnPerUnitTestsPrivate
{
	UDistributionFloatConstant* MakeConstant(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	// One particle per 50 units travelled, with the Movement Tolerance a grenade trail uses and a 100 unit per frame cap.
	UParticleSystem* MakeSpawnPerUnitSource(const FString& Folder, float SpawnRate, bool bIgnoreSpawnRateWhenMoving)
	{
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
		Emitter->SetEmitterName(TEXT("Trail"));
		Emitter->CreateLODLevel(0);
		UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, SpawnRate);

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 5.0f);
		UParticleModuleSpawnPerUnit* PerUnit = NewObject<UParticleModuleSpawnPerUnit>(Source);
		PerUnit->SpawnPerUnit.Distribution = MakeConstant(PerUnit, 1.0f);
		PerUnit->UnitScalar = 50.0f;
		PerUnit->MovementTolerance = bIgnoreSpawnRateWhenMoving ? 0.1f : 30.0f;
		PerUnit->MaxFrameDistance = 100.0f;
		PerUnit->bIgnoreSpawnRateWhenMoving = bIgnoreSpawnRateWhenMoving;
		Lod->Modules.Append({ Lifetime, PerUnit });
		Source->Emitters.Add(Emitter);
		return Source;
	}

	// Moves a component by Step every 60 Hz frame and returns the live Trail particle count after Frames frames, or
	// INDEX_NONE when a capture fails.
	int32 CountAfterMoving(UNiagaraSystem* System, const FVector& Step, int32 Frames)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		TArray<FVector> Positions;
		bool bCaptured = true;
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Component->SetWorldLocation(Step * double(Frame + 1));
			Positions.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 60.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), TEXT("Trail"));
			}
			else
			{
				bCaptured = false;
			}
		}

		PreviewScene.RemoveComponent(Component);
		Component->DestroyComponent();
		return bCaptured ? Positions.Num() : INDEX_NONE;
	}

	UNiagaraSystem* Convert(FAutomationTestBase& Test, const FString& Folder, float SpawnRate, bool bIgnoreSpawnRateWhenMoving)
	{
		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(MakeSpawnPerUnitSource(Folder, SpawnRate, bIgnoreSpawnRateWhenMoving), TEXT("_SpawnPerUnit"), &Report, FCascadeConvOptions());
		if (Test.TestNotNull(TEXT("System created"), Converted))
		{
			Converted->RequestCompile(false);
			Converted->WaitForCompilationComplete(true);
		}
		return Converted;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSpawnPerUnitDistanceTest, "CascadeConvV2.Spawn.SpawnPerUnitDistance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSpawnPerUnitDistanceTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSpawnPerUnitTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UNiagaraSystem* Converted = Convert(*this, Folder, 0.0f, false);
	if (Converted == nullptr)
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	// 600 units/s moves 10 units a frame, under the tolerance of 30 x 50; Cascade still spawns one particle per 50 units.
	const int32 SlowCount = CountAfterMoving(Converted, FVector(10.0, 0.0, 0.0), 60);
	TestTrue(FString::Printf(TEXT("600 units over a second spawns about 12 (%d)"), SlowCount), SlowCount >= 10 && SlowCount <= 13);

	// 90 units a frame is under the 100 unit cap; 200 a frame is over it, and Cascade drops those frames.
	const int32 FastCount = CountAfterMoving(Converted, FVector(90.0, 0.0, 0.0), 10);
	TestTrue(FString::Printf(TEXT("900 units under the cap spawns about 18 (%d)"), FastCount), FastCount >= 15 && FastCount <= 19);
	const int32 OverCapCount = CountAfterMoving(Converted, FVector(200.0, 0.0, 0.0), 10);
	AddInfo(FString::Printf(TEXT("Counts: slow %d, fast %d, over the cap %d"), SlowCount, FastCount, OverCapCount));
	TestEqual(TEXT("Frames over the cap spawn nothing"), OverCapCount, 0);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSpawnPerUnitIgnoreRateWhenMovingTest, "CascadeConvV2.Spawn.SpawnPerUnitIgnoreRateWhenMoving",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSpawnPerUnitIgnoreRateWhenMovingTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSpawnPerUnitTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UNiagaraSystem* Converted = Convert(*this, Folder, 60.0f, true);
	if (Converted == nullptr)
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	// Standing still, the 60/s rate runs. Moving 10 units a frame is over 0.1 x 50, so only the per-unit particles spawn.
	const int32 StillCount = CountAfterMoving(Converted, FVector::ZeroVector, 30);
	TestTrue(FString::Printf(TEXT("Standing still spawns at the rate, about 30 (%d)"), StillCount), StillCount >= 27 && StillCount <= 31);
	const int32 MovingCount = CountAfterMoving(Converted, FVector(10.0, 0.0, 0.0), 30);
	// Frames over the 100 unit cap count as no travel, so the rate runs and nothing spawns per unit.
	const int32 TeleportCount = CountAfterMoving(Converted, FVector(200.0, 0.0, 0.0), 30);
	AddInfo(FString::Printf(TEXT("Counts: still %d, moving %d, over the cap %d"), StillCount, MovingCount, TeleportCount));
	TestTrue(FString::Printf(TEXT("Over the cap spawns at the rate, about 30 (%d)"), TeleportCount), TeleportCount >= 27 && TeleportCount <= 31);
	TestTrue(FString::Printf(TEXT("Moving spawns only per unit, about 6 (%d)"), MovingCount), MovingCount >= 4 && MovingCount <= 8);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
