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
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/Orbit/ParticleModuleOrbit.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Velocity/ParticleModuleVelocity.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvOrbitTestsPrivate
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
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvOrbitVelocityAlignedTest, "CascadeConvV2.Orbit.VelocityAlignedFollowsDrawnMotion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvOrbitVelocityAlignedTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvOrbitTestsPrivate;

	const double OrbitRadius = 100.0;
	const double TurnsPerSecond = 0.5;
	const double RiseSpeed = 50.0;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	UParticleSpriteEmitter* Swirl = NewObject<UParticleSpriteEmitter>(Source);
	Swirl->SetEmitterName(TEXT("Swirl"));
	Swirl->CreateLODLevel(0);
	UParticleLODLevel* Lod = Swirl->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 0.0f);
	FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
	Burst.Count = 4;
	Burst.CountLow = -1;
	Burst.Time = 0.0f;
	Lod->RequiredModule->ScreenAlignment = PSA_Velocity;

	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 5.0f);
	UParticleModuleVelocity* Velocity = NewObject<UParticleModuleVelocity>(Source);
	Velocity->StartVelocity.Distribution = MakeVector(Velocity, FVector(0.0, 0.0, RiseSpeed));
	Velocity->StartVelocityRadial.Distribution = MakeFloat(Velocity, 0.0f);
	UParticleModuleOrbit* Orbit = NewObject<UParticleModuleOrbit>(Source);
	Orbit->OffsetAmount.Distribution = MakeVector(Orbit, FVector(OrbitRadius, 0.0, 0.0));
	Orbit->RotationAmount.Distribution = MakeVector(Orbit, FVector::ZeroVector);
	Orbit->RotationRateAmount.Distribution = MakeVector(Orbit, FVector(0.0, 0.0, TurnsPerSecond));
	Lod->Modules.Append({ Lifetime, Velocity, Orbit });
	Source->Emitters.Add(Swirl);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_OrbitVelocity"), &Report, FCascadeConvOptions());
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
	PreviewScene.AddComponent(Component, FTransform::Identity);
	Component->Activate(true);
	Component->SetComponentTickEnabled(false);

	bool bVelocityBound = false;
	for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
	{
		const FVersionedNiagaraEmitterData* EmitterData = Handle.GetEmitterData();
		for (int32 RendererIndex = 0; EmitterData != nullptr && RendererIndex < EmitterData->GetRenderers().Num(); ++RendererIndex)
		{
			const UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(EmitterData->GetRenderers()[RendererIndex]);
			bVelocityBound |= Sprite != nullptr && Sprite->VelocityBinding.GetParamMapBindableVariable().GetName() == FName(TEXT("Particles.CascadeOrbitVelocity"));
		}
	}
	TestTrue(TEXT("Swirl's sprite renderer aligns to Particles.CascadeOrbitVelocity"), bVelocityBound);

	TArray<FVector> DrawnVelocities;
	TArray<FVector> Positions;
	TArray<FVector> OrbitPositions;
	TArray<FVector> PreviousOrbitPositions;
	for (int32 Frame = 0; Frame < 10; ++Frame)
	{
		PreviousOrbitPositions = OrbitPositions;
		DrawnVelocities.Reset();
		Positions.Reset();
		OrbitPositions.Reset();
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
		{
			CapturedCache->ReadVectorAttribute(DrawnVelocities, TEXT("CascadeOrbitVelocity"), TEXT("Swirl"));
			CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), TEXT("Swirl"));
			CapturedCache->ReadPositionAttribute(OrbitPositions, TEXT("OrbitOffsetPosition"), TEXT("Swirl"));
		}
	}
	PreviewScene.RemoveComponent(Component);
	Component->DestroyComponent();

	// Cascade's drawn motion is the rise plus the orbit's tangent sweep, 2 pi r per turn.
	const double TangentSpeed = UE_TWO_PI * OrbitRadius * TurnsPerSecond;
	const bool bSampled = DrawnVelocities.Num() == 4 && Positions.Num() == 4 && OrbitPositions.Num() == 4 && PreviousOrbitPositions.Num() == 4;
	TestTrue(FString::Printf(TEXT("Swirl has its burst (%d, %d, %d, %d)"), DrawnVelocities.Num(), Positions.Num(), OrbitPositions.Num(), PreviousOrbitPositions.Num()), bSampled);
	for (int32 Index = 0; bSampled && Index < DrawnVelocities.Num(); ++Index)
	{
		const FVector& Drawn = DrawnVelocities[Index];
		const FVector Offset = OrbitPositions[Index] - Positions[Index];
		const double Sweep = Drawn.Size2D();
		TestTrue(FString::Printf(TEXT("Swirl particle %d drawn velocity %s rises at %f"), Index, *Drawn.ToString(), RiseSpeed), FMath::IsNearlyEqual(Drawn.Z, RiseSpeed, RiseSpeed * 0.05));
		TestTrue(FString::Printf(TEXT("Swirl particle %d sweeps at %f, expected %f"), Index, Sweep, TangentSpeed), FMath::IsNearlyEqual(Sweep, TangentSpeed, TangentSpeed * 0.05));
		TestTrue(FString::Printf(TEXT("Swirl particle %d sweep is tangent to its offset %s"), Index, *Offset.ToString()), FMath::Abs(FVector::DotProduct(Drawn.GetSafeNormal2D(), Offset.GetSafeNormal2D())) < 0.1);
		const FVector Moved = OrbitPositions[Index] - PreviousOrbitPositions[Index];
		TestTrue(FString::Printf(TEXT("Swirl particle %d sweeps the way it moved, %s"), Index, *Moved.ToString()), FVector::DotProduct(Drawn.GetSafeNormal2D(), Moved.GetSafeNormal2D()) > 0.9);
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
