// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionVectorConstantCurve.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Color/ParticleModuleColor.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvEmitterTimeTestsPrivate
{
	UDistributionFloatConstant* MakeFloat(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvEmitterTimeEndOfTickTest, "CascadeConvV2.Distribution.EmitterTimeSampledAtEndOfTick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvEmitterTimeEndOfTickTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvEmitterTimeTestsPrivate;

	// Cascade samples spawn distributions at the end-of-tick emitter time; a ranged system delay puts the burst mid-frame, where interpolated spawning would not.
	const float BurstTime = 0.25f;
	const float DeltaTime = 1.0f / 30.0f;
	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	Source->bUseDelayRange = true;
	Source->DelayLow = 0.1f;
	Source->Delay = 0.35f;
	UParticleSpriteEmitter* Ring = NewObject<UParticleSpriteEmitter>(Source);
	Ring->SetEmitterName(TEXT("Ring"));
	Ring->CreateLODLevel(0);
	UParticleLODLevel* Lod = Ring->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 0.0f);
	FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
	Burst.Count = 1;
	Burst.CountLow = -1;
	Burst.Time = BurstTime;

	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 1.0f);
	UParticleModuleColor* Color = NewObject<UParticleModuleColor>(Source);
	UDistributionVectorConstantCurve* StartColor = NewObject<UDistributionVectorConstantCurve>(Color);
	for (const float Key : { 0.0f, 1.0f })
	{
		const int32 KeyIndex = StartColor->ConstantCurve.AddPoint(Key, FVector(Key));
		StartColor->ConstantCurve.Points[KeyIndex].InterpMode = CIM_Linear;
	}
	Color->StartColor.Distribution = StartColor;
	Color->StartAlpha.Distribution = MakeFloat(Color, 1.0f);
	Lod->Modules.Append({ Lifetime, Color });
	Source->Emitters.Add(Ring);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_EmitterTime"), &Report, FCascadeConvOptions());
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

	TArray<FLinearColor> Colors;
	TArray<float> Ages;
	for (int32 Frame = 0; Frame < 30 && Colors.Num() == 0; ++Frame)
	{
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, DeltaTime) && CapturedCache != nullptr)
		{
			CapturedCache->ReadColorAttribute(Colors, TEXT("Color"), TEXT("Ring"));
			CapturedCache->ReadFloatAttribute(Ages, TEXT("Age"), TEXT("Ring"));
		}
	}
	PreviewScene.RemoveComponent(Component);
	Component->DestroyComponent();

	// The start color is the emitter time it was sampled at. A burst particle's first age is the burst's offset into its tick, so the tick ends DeltaTime - Age past the burst.
	if (TestTrue(FString::Printf(TEXT("Ring spawned its burst (%d, %d)"), Colors.Num(), Ages.Num()), Colors.Num() == 1 && Ages.Num() == 1))
	{
		const float Expected = BurstTime + DeltaTime - Ages[0];
		TestTrue(FString::Printf(TEXT("Ring's start color samples emitter time %f, expected %f"), Colors[0].R, Expected), FMath::IsNearlyEqual(Colors[0].R, Expected, 2.0e-3f));
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
