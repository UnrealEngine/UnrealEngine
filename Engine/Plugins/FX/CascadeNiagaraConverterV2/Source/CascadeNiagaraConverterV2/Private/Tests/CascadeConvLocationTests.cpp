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
	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);

	TArray<FVector> Positions;
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(Converted);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			// Reads append, so keep only the last frame.
			Positions.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), TEXT("Disc"));
			}
		}
		Component->DestroyComponent();
	}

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

#endif
