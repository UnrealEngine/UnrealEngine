// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"
#include "Tools/CascadeConvLWEClassifier.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/Location/ParticleModuleLocation.h"
#include "Particles/Location/ParticleModuleLocationEmitter.h"
#include "Particles/Location/ParticleModuleLocationPrimitiveCylinder.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/Velocity/ParticleModuleVelocity.h"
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
	void SimulateParticles(UNiagaraSystem* System, FName EmitterName, TArray<FVector>& OutPositions, TArray<FVector>& OutVelocities, const FTransform& OwnerTransform = FTransform::Identity)
	{
		System->RequestCompile(false);
		System->WaitForCompilationComplete(true);

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, OwnerTransform);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvLocationEmitterAcrossSpacesTest, "CascadeConvV2.Location.LocationEmitterAcrossSpaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvLocationEmitterAcrossSpacesTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLocationTestsPrivate;

	// Cascade moves the source particle into the reader's space, so on a moved, rotated owner the child sits on its parent in
	// the world whichever emitter is local; a failed lookup leaves the child at its own spawn position.
	const FTransform OwnerTransform(FRotator(0.0, 90.0, 0.0), FVector(1000.0, 2000.0, 300.0));
	const FVector ParentWorld = OwnerTransform.TransformPosition(FVector(0.0, 500.0, 0.0));
	const FVector ChildOffset(0.0, 0.0, 50.0);
	const FVector ChildSpawnWorld = OwnerTransform.TransformPosition(ChildOffset);
	for (const bool bParentLocal : { false, true })
	{
		for (const bool bParentHasParticles : { true, false })
		{
			const FString Label = FString::Printf(TEXT("%s parent, %s child, %s"), bParentLocal ? TEXT("local") : TEXT("world"), bParentLocal ? TEXT("world") : TEXT("local"), bParentHasParticles ? TEXT("live parent") : TEXT("empty parent"));
			const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

			for (const bool bParent : { true, false })
			{
				UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
				Emitter->SetEmitterName(bParent ? TEXT("Parent") : TEXT("Child"));
				Emitter->CreateLODLevel(0);
				UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
				Lod->RequiredModule->bUseLocalSpace = bParent == bParentLocal;
				Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, bParent && !bParentHasParticles ? 0.0f : 30.0f);
				UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
				Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
				Lod->Modules.Add(Lifetime);
				UParticleModuleLocation* Location = NewObject<UParticleModuleLocation>(Source);
				UDistributionVectorConstant* Value = NewObject<UDistributionVectorConstant>(Location);
				Value->Constant = bParent ? FVector(0.0, 500.0, 0.0) : ChildOffset;
				Location->StartLocation.Distribution = Value;
				Lod->Modules.Add(Location);
				if (!bParent)
				{
					UParticleModuleLocationEmitter* LocationEmitter = NewObject<UParticleModuleLocationEmitter>(Source);
					LocationEmitter->EmitterName = TEXT("Parent");
					Lod->Modules.Add(LocationEmitter);
				}
				Source->Emitters.Add(Emitter);
			}

			FCascadeConvConversionReport Report;
			UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_AcrossSpaces"), &Report, FCascadeConvOptions());
			if (!TestNotNull(FString::Printf(TEXT("%s: system created"), *Label), Converted))
			{
				CascadeConvMaterialTests::CleanupAssets(Folder);
				continue;
			}

			TArray<FVector> Positions;
			TArray<FVector> Velocities;
			SimulateParticles(Converted, TEXT("Child"), Positions, Velocities, OwnerTransform);
			int32 NumOnParent = 0;
			for (const FVector& Position : Positions)
			{
				const bool bOnParent = Position.Equals(ParentWorld, 0.5);
				NumOnParent += bOnParent ? 1 : 0;
				// A first-frame child can find no parent particle yet, which keeps its own position.
				TestTrue(FString::Printf(TEXT("%s: child at %s is on the %s"), *Label, *Position.ToString(), bParentHasParticles ? TEXT("parent or its own spawn position") : TEXT("its own spawn position")), (bParentHasParticles && bOnParent) || Position.Equals(ChildSpawnWorld, 0.5));
			}
			TestTrue(FString::Printf(TEXT("%s: children spawned (%d)"), *Label, Positions.Num()), Positions.Num() >= 26);
			if (bParentHasParticles)
			{
				TestTrue(FString::Printf(TEXT("%s: only first-frame children miss the parent (%d of %d on it)"), *Label, NumOnParent, Positions.Num()), NumOnParent >= Positions.Num() - 2);
			}

			CascadeConvMaterialTests::CleanupAssets(Folder);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvLocationEmitterCpuSourceGpuReaderTest, "CascadeConvV2.Location.LocationEmitterCpuSourceGpuReader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvLocationEmitterCpuSourceGpuReaderTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLocationTestsPrivate;

	// Cascade's GPU emitters spawn on the CPU, so a GPU child reads its CPU parent's particles; Niagara's Particle Attribute
	// Reader can't cross sim targets, so this goes through Cascade Emitter Particles. Children land on the parent, in the world,
	// whichever space the parent uses. The parent rises at 100 units a second, so children only spread up its path if each
	// frame reads the parent's current particles.
	const FTransform OwnerTransform(FRotator(0.0, 90.0, 0.0), FVector(1000.0, 2000.0, 300.0));
	const double ParentRiseSpeed = 100.0;
	const FVector ParentWorld = OwnerTransform.TransformPosition(FVector(0.0, 500.0, 0.0));
	const FVector ChildSpawnWorld = OwnerTransform.TransformPosition(FVector(0.0, 0.0, 50.0));
	// With Lightweight conversion on, the parent would qualify, but a Location Emitter source stays stateful to be readable.
	struct FReaderCase
	{
		const TCHAR* Label;
		bool bParentLocal;
		bool bLightweight;
	};
	const FReaderCase Cases[] = {
		{ TEXT("world CPU parent"), false, false },
		{ TEXT("local CPU parent"), true, false },
		{ TEXT("local CPU parent, Lightweight conversion on"), true, true },
	};
	for (const FReaderCase& Case : Cases)
	{
		const bool bParentLocal = Case.bParentLocal;
		const FString Label = Case.Label;
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		for (const bool bParent : { true, false })
		{
			UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
			Emitter->SetEmitterName(bParent ? TEXT("Parent") : TEXT("Child"));
			Emitter->CreateLODLevel(0);
			UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
			Lod->RequiredModule->bUseLocalSpace = bParent && bParentLocal;
			Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 30.0f);
			if (!bParent)
			{
				Lod->TypeDataModule = NewObject<UParticleModuleTypeDataGpu>(Source);
			}
			UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
			Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
			Lod->Modules.Add(Lifetime);
			UParticleModuleLocation* Location = NewObject<UParticleModuleLocation>(Source);
			UDistributionVectorConstant* Value = NewObject<UDistributionVectorConstant>(Location);
			Value->Constant = bParent ? FVector(0.0, 500.0, 0.0) : FVector(0.0, 0.0, 50.0);
			Location->StartLocation.Distribution = Value;
			Lod->Modules.Add(Location);
			if (bParent)
			{
				UParticleModuleVelocity* Velocity = NewObject<UParticleModuleVelocity>(Source);
				UDistributionVectorConstant* Rise = NewObject<UDistributionVectorConstant>(Velocity);
				Rise->Constant = FVector(0.0, 0.0, ParentRiseSpeed);
				Velocity->StartVelocity.Distribution = Rise;
				Velocity->StartVelocityRadial.Distribution = MakeConstant(Velocity, 0.0f);
				Lod->Modules.Add(Velocity);
			}
			else
			{
				UParticleModuleLocationEmitter* LocationEmitter = NewObject<UParticleModuleLocationEmitter>(Source);
				LocationEmitter->EmitterName = TEXT("Parent");
				Lod->Modules.Add(LocationEmitter);
			}
			Source->Emitters.Add(Emitter);
		}

		FCascadeConvConversionReport Report;
		FCascadeConvOptions Options;
		Options.bConvertToLightweightEmitters = Case.bLightweight;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_CpuSourceGpuReader"), &Report, Options);
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), *Label), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		if (Case.bLightweight)
		{
			TestTrue(FString::Printf(TEXT("%s: the parent alone qualifies for Lightweight"), *Label), CascadeConvLWE::ClassifyEmitter(Source->Emitters[0]).Verdict == CascadeConvLWE::EVerdict::Eligible);
			const FNiagaraEmitterHandle* ParentHandle = Converted->GetEmitterHandles().FindByPredicate([](const FNiagaraEmitterHandle& Handle) { return Handle.GetName() == FName(TEXT("Parent")); });
			TestTrue(FString::Printf(TEXT("%s: the parent stays stateful so its particles can be read"), *Label), ParentHandle != nullptr && ParentHandle->GetEmitterMode() != ENiagaraEmitterMode::Stateless);
		}

		TArray<FVector> Positions;
		TArray<FVector> Velocities;
		SimulateParticles(Converted, TEXT("Child"), Positions, Velocities, OwnerTransform);
		int32 NumOnParent = 0;
		double LowestOnParent = TNumericLimits<double>::Max();
		double HighestOnParent = TNumericLimits<double>::Lowest();
		for (const FVector& Position : Positions)
		{
			// On the parent's rising path: its column, from its spawn height up a second's rise.
			const bool bOnParent = FVector2D(Position).Equals(FVector2D(ParentWorld), 0.5) && Position.Z > ParentWorld.Z - 0.5 && Position.Z < ParentWorld.Z + ParentRiseSpeed + 5.0;
			if (bOnParent)
			{
				++NumOnParent;
				LowestOnParent = FMath::Min(LowestOnParent, Position.Z);
				HighestOnParent = FMath::Max(HighestOnParent, Position.Z);
			}
			// A child spawned before any parent particle exists keeps its own position.
			TestTrue(FString::Printf(TEXT("%s: child at %s is on the parent's path or its own spawn position"), *Label, *Position.ToString()), bOnParent || Position.Equals(ChildSpawnWorld, 0.5));
		}
		TestTrue(FString::Printf(TEXT("%s: children spawned (%d)"), *Label, Positions.Num()), Positions.Num() >= 26);
		TestTrue(FString::Printf(TEXT("%s: only the first frames' children miss the parent (%d of %d on it)"), *Label, NumOnParent, Positions.Num()), NumOnParent >= Positions.Num() - 3);
		TestTrue(FString::Printf(TEXT("%s: children follow the rising parent (heights %f to %f)"), *Label, LowestOnParent, HighestOnParent), NumOnParent > 0 && HighestOnParent - LowestOnParent > 30.0);

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
