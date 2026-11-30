// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/Location/ParticleModuleLocationPrimitiveCylinder.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvLocationTestsPrivate
{
	UDistributionFloatConstant* MakeConstant(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	// Compiles and runs the system for a second, returning the emitter's particle positions and velocities on the last frame.
	void SimulateParticles(UNiagaraSystem* System, FName EmitterName, TArray<FVector>& OutPositions, TArray<FVector>& OutVelocities)
	{
		System->RequestCompile(false);
		System->WaitForCompilationComplete(true);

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
			// Reads append, so keep only the last frame.
			OutPositions.Reset();
			OutVelocities.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadPositionAttribute(OutPositions, TEXT("Position"), EmitterName);
				CapturedCache->ReadVectorAttribute(OutVelocities, TEXT("Velocity"), EmitterName);
			}
		}
		Component->DestroyComponent();
	}

	TArray<FVector> SimulatePositions(UNiagaraSystem* System, FName EmitterName)
	{
		TArray<FVector> Positions;
		TArray<FVector> Velocities;
		SimulateParticles(System, EmitterName, Positions, Velocities);
		return Positions;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvCylinderZeroHeightSurfaceTest, "CascadeConvV2.Location.CylinderZeroHeightSurfaceOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvCylinderZeroHeightSurfaceTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLocationTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
	Emitter->SetEmitterName(TEXT("Disc"));
	Emitter->CreateLODLevel(0);
	UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 300.0f);
	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 5.0f);
	Lod->Modules.Add(Lifetime);

	// Cascade counts every zero-height sample as a cap hit, so Surface Only spawns across the whole disc.
	UParticleModuleLocationPrimitiveCylinder* Cylinder = NewObject<UParticleModuleLocationPrimitiveCylinder>(Source);
	Cylinder->StartRadius.Distribution = MakeConstant(Cylinder, 100.0f);
	Cylinder->StartHeight.Distribution = MakeConstant(Cylinder, 0.0f);
	Cylinder->VelocityScale.Distribution = MakeConstant(Cylinder, 1.0f);
	Cylinder->StartLocation.Distribution = NewObject<UDistributionVectorConstant>(Cylinder);
	Cylinder->SurfaceOnly = true;
	Lod->Modules.Add(Cylinder);
	Source->Emitters.Add(Emitter);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_Cylinder"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	const TArray<FVector> Positions = SimulatePositions(Converted, TEXT("Disc"));

	// A filled disc puts 81% of particles inside 90% of the radius; the rim puts none there.
	int32 Inside = 0;
	for (const FVector& Position : Positions)
	{
		TestTrue(FString::Printf(TEXT("Particle at %s lies in the disc"), *Position.ToString()), FMath::Abs(Position.Z) < 0.01 && Position.Size2D() <= 100.01);
		Inside += Position.Size2D() < 90.0 ? 1 : 0;
	}
	AddInfo(FString::Printf(TEXT("%d of %d particles inside 90 units"), Inside, Positions.Num()));
	TestTrue(TEXT("Particles spawned"), Positions.Num() > 100);
	TestTrue(FString::Printf(TEXT("Particles fill the disc (%d of %d inside 90 units)"), Inside, Positions.Num()), Inside > Positions.Num() / 2);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvCylinderRestrictedAxisOffsetTest, "CascadeConvV2.Location.CylinderRestrictedAxisKeepsOffset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvCylinderRestrictedAxisOffsetTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLocationTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
	Emitter->SetEmitterName(TEXT("Ring"));
	Emitter->CreateLODLevel(0);
	UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 300.0f);
	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 5.0f);
	Lod->Modules.Add(Lifetime);

	// Neither Z direction allowed flattens the cylinder onto its centre plane; StartLocation still lifts it.
	UParticleModuleLocationPrimitiveCylinder* Cylinder = NewObject<UParticleModuleLocationPrimitiveCylinder>(Source);
	Cylinder->StartRadius.Distribution = MakeConstant(Cylinder, 100.0f);
	Cylinder->StartHeight.Distribution = MakeConstant(Cylinder, 10.0f);
	Cylinder->VelocityScale.Distribution = MakeConstant(Cylinder, 1.0f);
	UDistributionVectorConstant* StartLocation = NewObject<UDistributionVectorConstant>(Cylinder);
	StartLocation->Constant = FVector(0.0, 0.0, 290.0);
	Cylinder->StartLocation.Distribution = StartLocation;
	Cylinder->Positive_Z = false;
	Cylinder->Negative_Z = false;
	Cylinder->SurfaceOnly = true;
	Lod->Modules.Add(Cylinder);
	Source->Emitters.Add(Emitter);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_Cylinder"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	const TArray<FVector> Positions = SimulatePositions(Converted, TEXT("Ring"));

	TestTrue(TEXT("Particles spawned"), Positions.Num() > 100);
	for (const FVector& Position : Positions)
	{
		TestTrue(FString::Printf(TEXT("Particle at %s lies on the ring at Z 290"), *Position.ToString()), FMath::Abs(Position.Z - 290.0) < 0.01 && FMath::Abs(Position.Size2D() - 100.0) < 0.5);
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvCylinderRestrictedAxisVelocityTest, "CascadeConvV2.Location.CylinderRestrictedAxisVelocity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvCylinderRestrictedAxisVelocityTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLocationTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
	Emitter->SetEmitterName(TEXT("HalfRing"));
	Emitter->CreateLODLevel(0);
	UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 300.0f);
	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 5.0f);
	Lod->Modules.Add(Lifetime);

	// Cascade restricts the direction before deriving velocity, so a +X-only half ring moves away from its offset centre.
	UParticleModuleLocationPrimitiveCylinder* Cylinder = NewObject<UParticleModuleLocationPrimitiveCylinder>(Source);
	Cylinder->StartRadius.Distribution = MakeConstant(Cylinder, 100.0f);
	Cylinder->StartHeight.Distribution = MakeConstant(Cylinder, 0.0f);
	Cylinder->VelocityScale.Distribution = MakeConstant(Cylinder, 1.0f);
	UDistributionVectorConstant* StartLocation = NewObject<UDistributionVectorConstant>(Cylinder);
	StartLocation->Constant = FVector(100.0, 0.0, 0.0);
	Cylinder->StartLocation.Distribution = StartLocation;
	Cylinder->Negative_X = false;
	Cylinder->Velocity = true;
	Cylinder->SurfaceOnly = true;
	Lod->Modules.Add(Cylinder);
	Source->Emitters.Add(Emitter);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_Cylinder"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	TArray<FVector> Positions;
	TArray<FVector> Velocities;
	SimulateParticles(Converted, TEXT("HalfRing"), Positions, Velocities);

	TestTrue(TEXT("Particles spawned"), Positions.Num() > 100);
	TestEqual(TEXT("Every particle has a velocity"), Velocities.Num(), Positions.Num());
	for (int32 Index = 0; Index < FMath::Min(Positions.Num(), Velocities.Num()); ++Index)
	{
		TestTrue(FString::Printf(TEXT("Particle at %s with velocity %s stays on the +X side of the offset"), *Positions[Index].ToString(), *Velocities[Index].ToString()), Positions[Index].X > 99.99 && Velocities[Index].X > -0.01);
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
