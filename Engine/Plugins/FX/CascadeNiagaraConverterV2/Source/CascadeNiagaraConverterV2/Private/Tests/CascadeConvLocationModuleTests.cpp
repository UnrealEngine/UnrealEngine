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
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/Location/ParticleModuleLocationEmitterDirect.h"
#include "Particles/Location/ParticleModuleLocationPrimitiveTriangle.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/Velocity/ParticleModuleVelocity.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvLocationModuleTestsPrivate
{
	UDistributionFloatConstant* MakeConstant(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	UDistributionVectorConstant* MakeConstantVector(UObject* Outer, const FVector& Value)
	{
		UDistributionVectorConstant* Distribution = NewObject<UDistributionVectorConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	UParticleSpriteEmitter* AddEmitter(UParticleSystem* Source, const TCHAR* Name, float SpawnRate, float Lifetime)
	{
		UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
		Emitter->SetEmitterName(Name);
		Emitter->CreateLODLevel(0);
		UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, SpawnRate);
		UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
		LifetimeModule->Lifetime.Distribution = MakeConstant(LifetimeModule, Lifetime);
		Lod->Modules.Add(LifetimeModule);
		Source->Emitters.Add(Emitter);
		return Emitter;
	}

	UNiagaraSystem* Convert(FAutomationTestBase& Test, UParticleSystem* Source, const TCHAR* Suffix, const TCHAR* ModuleClassName)
	{
		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, Suffix, &Report, FCascadeConvOptions());
		if (Converted == nullptr)
		{
			return nullptr;
		}
		for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : EmitterReport.Messages)
			{
				Test.TestFalse(FString::Printf(TEXT("%s converts: %s"), ModuleClassName, *Message.Message), Message.Message.Contains(ModuleClassName));
			}
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);
		return Converted;
	}

	// Each named emitter's positions, velocities and normalized ages after a second at 30 frames a second.
	void Simulate(UNiagaraSystem* System, TConstArrayView<FName> Emitters, TArray<TArray<FVector>>& OutPositions, TArray<TArray<FVector>>& OutVelocities, TArray<TArray<float>>& OutNormalizedAges)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		OutPositions.SetNum(Emitters.Num());
		OutVelocities.SetNum(Emitters.Num());
		OutNormalizedAges.SetNum(Emitters.Num());
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			const bool bCaptured = UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr;
			for (int32 EmitterIndex = 0; EmitterIndex < Emitters.Num(); ++EmitterIndex)
			{
				OutPositions[EmitterIndex].Reset();
				OutVelocities[EmitterIndex].Reset();
				OutNormalizedAges[EmitterIndex].Reset();
				if (bCaptured)
				{
					CapturedCache->ReadPositionAttribute(OutPositions[EmitterIndex], TEXT("Position"), Emitters[EmitterIndex]);
					CapturedCache->ReadVectorAttribute(OutVelocities[EmitterIndex], TEXT("Velocity"), Emitters[EmitterIndex]);
					CapturedCache->ReadFloatAttribute(OutNormalizedAges[EmitterIndex], TEXT("NormalizedAge"), Emitters[EmitterIndex]);
				}
			}
		}
		Component->DestroyComponent();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvTriangleLocationTest, "CascadeConvV2.Location.Triangle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvTriangleLocationTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLocationModuleTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	// A 100 high, 90 degree triangle 20 thick, offset 30 along X and 50 up; Cascade drops the offset's Z for the thickness.
	UParticleSpriteEmitter* Points = AddEmitter(Source, TEXT("Points"), 300.0f, 5.0f);
	UParticleModuleLocationPrimitiveTriangle* Triangle = NewObject<UParticleModuleLocationPrimitiveTriangle>(Source);
	Triangle->StartOffset.Distribution = MakeConstantVector(Triangle, FVector(30.0, 0.0, 50.0));
	Triangle->Height.Distribution = MakeConstant(Triangle, 100.0f);
	Triangle->Angle.Distribution = MakeConstant(Triangle, 90.0f);
	Triangle->Thickness.Distribution = MakeConstant(Triangle, 20.0f);
	Points->GetLODLevel(0)->Modules.Add(Triangle);

	UNiagaraSystem* Converted = Convert(*this, Source, TEXT("_Triangle"), TEXT("ParticleModuleLocationPrimitiveTriangle"));
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	const FName Emitters[] = { TEXT("Points") };
	TArray<TArray<FVector>> Positions;
	TArray<TArray<FVector>> Velocities;
	TArray<TArray<float>> NormalizedAges;
	Simulate(Converted, Emitters, Positions, Velocities, NormalizedAges);

	// Corners at X = 80 and X = -20 with Y = +-100 (the base is Height * tan(Angle / 2) each side), so a point's half width is 80 - X.
	int32 NumOutside = 0;
	FBox Bounds(ForceInit);
	for (const FVector& Position : Positions[0])
	{
		Bounds += Position;
		const double HalfWidth = 80.0 - Position.X;
		NumOutside += (Position.X < -20.01 || Position.X > 80.01 || FMath::Abs(Position.Y) > HalfWidth + 0.01 || FMath::Abs(Position.Z) > 10.01) ? 1 : 0;
	}
	AddInfo(FString::Printf(TEXT("%d points in %s"), Positions[0].Num(), *Bounds.ToString()));
	TestTrue(TEXT("Points spawned"), Positions[0].Num() > 200);
	TestEqual(TEXT("Every point is in the triangle's slab"), NumOutside, 0);
	TestTrue(TEXT("Points fill the triangle and its thickness"), Bounds.Min.X < 0.0 && Bounds.Max.X > 60.0 && Bounds.Max.Y > 30.0 && Bounds.Min.Y < -30.0 && Bounds.Max.Z > 5.0 && Bounds.Min.Z < -5.0);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvEmitterDirectLocationTest, "CascadeConvV2.Location.EmitterDirect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvEmitterDirectLocationTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvLocationModuleTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	// Leader particles move at 100 along X; Follower spawns at the same rate and copies the Leader particle at its index every frame,
	// relative time included, so its shorter lifetime doesn't change how far through life it is.
	UParticleSpriteEmitter* Leader = AddEmitter(Source, TEXT("Leader"), 30.0f, 5.0f);
	UParticleModuleVelocity* Velocity = NewObject<UParticleModuleVelocity>(Source);
	Velocity->StartVelocity.Distribution = MakeConstantVector(Velocity, FVector(100.0, 0.0, 0.0));
	Velocity->StartVelocityRadial.Distribution = MakeConstant(Velocity, 0.0f);
	Leader->GetLODLevel(0)->Modules.Add(Velocity);

	UParticleSpriteEmitter* Follower = AddEmitter(Source, TEXT("Follower"), 30.0f, 2.0f);
	UParticleModuleLocationEmitterDirect* Direct = NewObject<UParticleModuleLocationEmitterDirect>(Source);
	Direct->EmitterName = TEXT("Leader");
	Follower->GetLODLevel(0)->Modules.Add(Direct);

	UNiagaraSystem* Converted = Convert(*this, Source, TEXT("_EmitterDirect"), TEXT("ParticleModuleLocationEmitterDirect"));
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	const FName Emitters[] = { TEXT("Leader"), TEXT("Follower") };
	TArray<TArray<FVector>> Positions;
	TArray<TArray<FVector>> Velocities;
	TArray<TArray<float>> NormalizedAges;
	Simulate(Converted, Emitters, Positions, Velocities, NormalizedAges);

	// Cascade copies the Leader particle at the same index after the Leader has moved this frame, then integrates the copied velocity,
	// so an existing Follower is a frame of motion ahead of its Leader; a new one is at most that far ahead.
	TestTrue(FString::Printf(TEXT("Both emitters spawned (%d Leader, %d Follower)"), Positions[0].Num(), Positions[1].Num()), Positions[0].Num() > 20 && Positions[1].Num() > 20);
	TestEqual(TEXT("The Follower has a particle for each Leader particle"), Positions[1].Num(), Positions[0].Num());
	const double FrameStep = 100.0 / 30.0;
	const int32 NumCompared = FMath::Min(Positions[0].Num(), Positions[1].Num());
	int32 NumApart = 0;
	int32 NumAFrameAhead = 0;
	double MaxFollowerX = 0.0;
	for (int32 Index = 0; Index < NumCompared; ++Index)
	{
		const FVector Offset = Positions[1][Index] - Positions[0][Index];
		if (Offset.X < -0.01 || Offset.X > FrameStep + 0.01 || FMath::Abs(Offset.Y) > 0.01 || FMath::Abs(Offset.Z) > 0.01)
		{
			++NumApart;
			AddInfo(FString::Printf(TEXT("Follower %d of %d at %s, Leader at %s"), Index, NumCompared, *Positions[1][Index].ToString(), *Positions[0][Index].ToString()));
		}
		NumAFrameAhead += FMath::IsNearlyEqual(Offset.X, FrameStep, 0.01) ? 1 : 0;
		MaxFollowerX = FMath::Max(MaxFollowerX, Positions[1][Index].X);
	}
	TestEqual(TEXT("Each Follower particle is on or just ahead of the Leader particle at its index"), NumApart, 0);
	TestTrue(FString::Printf(TEXT("Existing Followers are a frame of motion ahead (%d of %d)"), NumAFrameAhead, NumCompared), NumAFrameAhead >= NumCompared - 2);
	TestTrue(FString::Printf(TEXT("Followers move with the Leader (furthest at %.1f)"), MaxFollowerX), MaxFollowerX > 80.0);
	int32 NumWrongVelocity = 0;
	for (const FVector& FollowerVelocity : Velocities[1])
	{
		NumWrongVelocity += FollowerVelocity.Equals(FVector(100.0, 0.0, 0.0), 0.01) ? 0 : 1;
	}
	TestTrue(TEXT("Followers have velocities"), Velocities[1].Num() > 0);
	TestEqual(TEXT("Every Follower takes the Leader's velocity"), NumWrongVelocity, 0);
	int32 NumWrongAge = 0;
	const int32 NumAgesCompared = FMath::Min(NormalizedAges[0].Num(), NormalizedAges[1].Num());
	for (int32 Index = 0; Index < NumAgesCompared; ++Index)
	{
		NumWrongAge += FMath::IsNearlyEqual(NormalizedAges[1][Index], NormalizedAges[0][Index], 0.0001f) ? 0 : 1;
	}
	TestTrue(TEXT("Normalized ages were read"), NumAgesCompared > 20);
	TestEqual(TEXT("Every Follower is as far through its life as its Leader"), NumWrongAge, 0);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
