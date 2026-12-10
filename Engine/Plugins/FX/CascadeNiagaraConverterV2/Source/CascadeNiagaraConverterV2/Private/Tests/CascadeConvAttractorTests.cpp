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
#include "NiagaraEmitterHandle.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Attractor/ParticleModuleAttractorPoint.h"
#include "Particles/Attractor/ParticleModuleAttractorPointGravity.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvAttractorTestsPrivate
{
	UDistributionFloatConstant* MakeConstant(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvPointGravityTest, "CascadeConvV2.Forces.PointGravityMatchesCascadeGpu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvPointGravityTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvAttractorTestsPrivate;

	const FVector PointPosition(100.0, 0.0, 0.0);
	const float Radius = 50.0f;
	const float Strength = 1000.0f;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	UParticleSpriteEmitter* Squares = NewObject<UParticleSpriteEmitter>(Source);
	Squares->SetEmitterName(TEXT("Squares"));
	Squares->CreateLODLevel(0);
	UParticleLODLevel* Lod = Squares->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 0.0f);
	FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
	Burst.Count = 4;
	Burst.CountLow = -1;
	Burst.Time = 0.0f;
	Lod->TypeDataModule = NewObject<UParticleModuleTypeDataGpu>(Source);

	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 5.0f);
	UParticleModuleAttractorPointGravity* Gravity = NewObject<UParticleModuleAttractorPointGravity>(Source);
	Gravity->Position = PointPosition;
	Gravity->Radius = Radius;
	Gravity->StrengthRaw.Distribution = MakeConstant(Gravity, Strength);
	Lod->Modules.Append({ Lifetime, Gravity });
	Source->Emitters.Add(Squares);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_PointGravity"), &Report, FCascadeConvOptions());
	const FNiagaraEmitterHandle* Handle = Converted != nullptr ? Converted->GetEmitterHandles().FindByPredicate([](const FNiagaraEmitterHandle& Candidate) { return Candidate.GetName() == FName(TEXT("Squares")); }) : nullptr;
	FVersionedNiagaraEmitterData* EmitterData = Handle != nullptr ? Handle->GetEmitterData() : nullptr;
	if (!TestNotNull(TEXT("Squares data"), EmitterData))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	// Read back on the CPU; the force graph is the same on both targets.
	EmitterData->SimTarget = ENiagaraSimTarget::CPUSim;
	Converted->RequestCompile(true);
	Converted->WaitForCompilationComplete(true);

	FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
	Component->SetAllowScalability(false);
	Component->SetAsset(Converted);
	Component->SetForceSolo(true);
	PreviewScene.AddComponent(Component, FTransform::Identity);
	Component->Activate(true);
	Component->SetComponentTickEnabled(false);

	const int32 NumFrames = 20;
	const float DeltaTime = 1.0f / 30.0f;
	TArray<FVector> Positions;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		Positions.Reset();
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, DeltaTime) && CapturedCache != nullptr)
		{
			CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), TEXT("Squares"));
		}
	}
	PreviewScene.RemoveComponent(Component);
	Component->DestroyComponent();

	// Integrate Cascade's ComputeAttractionForce from rest at the origin, one semi-implicit Euler step per frame.
	double ExpectedX = 0.0;
	double VelocityX = 0.0;
	for (int32 Step = 0; Step < NumFrames; ++Step)
	{
		const double Distance = FMath::Max(PointPosition.X - ExpectedX, 0.0001);
		VelocityX += Strength * Radius * Radius / FMath::Max(Distance * Distance, double(Radius * Radius)) * DeltaTime;
		ExpectedX += VelocityX * DeltaTime;
	}

	TestTrue(FString::Printf(TEXT("Squares has its burst (%d)"), Positions.Num()), Positions.Num() == 4);
	for (const FVector& Position : Positions)
	{
		TestTrue(FString::Printf(TEXT("Particle at %s moved toward the point like Cascade's %f"), *Position.ToString(), ExpectedX), FMath::IsNearlyEqual(Position.X, ExpectedX, ExpectedX * 0.01) && FMath::Abs(Position.Y) < 0.01 && FMath::Abs(Position.Z) < 0.1);
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvPointAttractorTest, "CascadeConvV2.Forces.PointAttractorMatchesCascade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvPointAttractorTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvAttractorTestsPrivate;

	const FVector OwnerLocation(1000.0, 0.0, 0.0);
	const float Range = 200.0f;
	const float Strength = 300.0f;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	// Pull sits 300 above the owner, beyond its 200 range until Cascade grows the range by |Scale3D|, and keeps its pull in
	// the base velocity. Nudge is the same pull without Affect Base Velocity. Push would shove particles straight down,
	// which its cleared Negative Z blocks.
	const TCHAR* const EmitterNames[] = { TEXT("Pull"), TEXT("Nudge"), TEXT("Push") };
	for (const TCHAR* EmitterName : EmitterNames)
	{
		const bool bPush = FCString::Strcmp(EmitterName, TEXT("Push")) == 0;
		const bool bPull = FCString::Strcmp(EmitterName, TEXT("Pull")) == 0;
		UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
		Emitter->SetEmitterName(EmitterName);
		Emitter->CreateLODLevel(0);
		UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 0.0f);
		FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
		Burst.Count = 4;
		Burst.CountLow = -1;
		Burst.Time = 0.0f;

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 5.0f);
		UParticleModuleAttractorPoint* Attractor = NewObject<UParticleModuleAttractorPoint>(Source);
		UDistributionVectorConstant* Position = NewObject<UDistributionVectorConstant>(Attractor);
		Position->Constant = FVector(0.0, 0.0, bPush ? 100.0 : 300.0);
		Attractor->Position.Distribution = Position;
		Attractor->Range.Distribution = MakeConstant(Attractor, Range);
		Attractor->Strength.Distribution = MakeConstant(Attractor, bPush ? -Strength : Strength);
		Attractor->Negative_Z = !bPush;
		Attractor->bAffectBaseVelocity = bPull;
		Lod->Modules.Append({ Lifetime, Attractor });
		Source->Emitters.Add(Emitter);
	}

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_PointAttractor"), &Report, FCascadeConvOptions());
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
	PreviewScene.AddComponent(Component, FTransform(OwnerLocation));
	Component->Activate(true);
	Component->SetComponentTickEnabled(false);

	const int32 NumFrames = 20;
	const float DeltaTime = 1.0f / 30.0f;
	TArray<FVector> PullPositions;
	TArray<FVector> NudgePositions;
	TArray<FVector> PushPositions;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		PullPositions.Reset();
		NudgePositions.Reset();
		PushPositions.Reset();
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, DeltaTime) && CapturedCache != nullptr)
		{
			CapturedCache->ReadPositionAttribute(PullPositions, TEXT("Position"), TEXT("Pull"));
			CapturedCache->ReadPositionAttribute(NudgePositions, TEXT("Position"), TEXT("Nudge"));
			CapturedCache->ReadPositionAttribute(PushPositions, TEXT("Position"), TEXT("Push"));
		}
	}
	PreviewScene.RemoveComponent(Component);
	Component->DestroyComponent();

	// UParticleModuleAttractorPoint::Update on a world-space emitter: a constant Strength * |Scale3D| toward the moved point.
	// Cascade updates before it spawns, so the burst misses the first frame's step.
	const double Acceleration = Strength * FVector::OneVector.Size();
	double ExpectedZ = 0.0;
	double VelocityZ = 0.0;
	for (int32 Step = 1; Step < NumFrames; ++Step)
	{
		VelocityZ += Acceleration * DeltaTime;
		ExpectedZ += VelocityZ * DeltaTime;
	}

	TestTrue(FString::Printf(TEXT("Pull has its burst (%d)"), PullPositions.Num()), PullPositions.Num() == 4);
	for (const FVector& Particle : PullPositions)
	{
		TestTrue(FString::Printf(TEXT("Pull particle at %s rose toward the point like Cascade's %f"), *Particle.ToString(), ExpectedZ), FMath::IsNearlyEqual(Particle.Z, ExpectedZ, ExpectedZ * 0.01) && FMath::IsNearlyEqual(Particle.X, OwnerLocation.X, 0.1) && FMath::Abs(Particle.Y) < 0.1);
	}
	// Without Affect Base Velocity, Cascade's per-update velocity reset leaves only Acceleration * DeltaTime^2 per update.
	const double ExpectedNudgeZ = Acceleration * DeltaTime * DeltaTime * (NumFrames - 1);
	TestTrue(FString::Printf(TEXT("Nudge has its burst (%d)"), NudgePositions.Num()), NudgePositions.Num() == 4);
	for (const FVector& Particle : NudgePositions)
	{
		TestTrue(FString::Printf(TEXT("Nudge particle at %s rose without accumulating, like Cascade's %f"), *Particle.ToString(), ExpectedNudgeZ), FMath::IsNearlyEqual(Particle.Z, ExpectedNudgeZ, ExpectedNudgeZ * 0.01) && FMath::IsNearlyEqual(Particle.X, OwnerLocation.X, 0.1) && FMath::Abs(Particle.Y) < 0.1);
	}
	TestTrue(FString::Printf(TEXT("Push has its burst (%d)"), PushPositions.Num()), PushPositions.Num() == 4);
	for (const FVector& Particle : PushPositions)
	{
		TestTrue(FString::Printf(TEXT("Push particle at %s stayed on the owner"), *Particle.ToString()), Particle.Equals(OwnerLocation, 0.1));
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
