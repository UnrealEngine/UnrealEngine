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
#include "Particles/Location/ParticleModuleLocation.h"
#include "Particles/Location/ParticleModuleLocationPrimitiveCylinder.h"
#include "Particles/Location/ParticleModuleLocationPrimitiveSphere.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvCylinderTestsPrivate
{
	UDistributionFloatConstant* MakeConstant(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	// Simulates two frames on a rotated component and reads Dust's positions and velocities in simulation space. The emitters
	// use a small velocity scale, so particles have barely moved off their spawn positions.
	void SimulateDust(UNiagaraSystem* System, const FTransform& OwnerTransform, TArray<FVector>& OutPositions, TArray<FVector>& OutVelocities)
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

		for (int32 Frame = 0; Frame < 2; ++Frame)
		{
			// Reads append, so keep only the last frame.
			OutPositions.Reset();
			OutVelocities.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadPositionAttribute(OutPositions, TEXT("Position"), TEXT("Dust"), false);
				CapturedCache->ReadVectorAttribute(OutVelocities, TEXT("Velocity"), TEXT("Dust"));
			}
		}
		PreviewScene.RemoveComponent(Component);
		Component->DestroyComponent();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvCylinderRadialVelocityTest, "CascadeConvV2.Location.CylinderRadialVelocityRotatedOwner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvCylinderRadialVelocityTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvCylinderTestsPrivate;

	const FRotator OwnerRotation(30.0, 90.0, 0.0);
	for (const bool bLocalSpace : { false, true })
	{
		for (const CylinderHeightAxis HeightAxis : { PMLPC_HEIGHTAXIS_X, PMLPC_HEIGHTAXIS_Z })
		{
			const FString Label = FString::Printf(TEXT("%s, height axis %s"), bLocalSpace ? TEXT("local space") : TEXT("world space"), HeightAxis == PMLPC_HEIGHTAXIS_X ? TEXT("X") : TEXT("Z"));
			const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
			UParticleSpriteEmitter* Dust = NewObject<UParticleSpriteEmitter>(Source);
			Dust->SetEmitterName(TEXT("Dust"));
			Dust->CreateLODLevel(0);
			UParticleLODLevel* Lod = Dust->GetLODLevel(0);
			Lod->RequiredModule->bUseLocalSpace = bLocalSpace;
			Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 600.0f);

			UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
			Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
			UParticleModuleLocationPrimitiveCylinder* Cylinder = NewObject<UParticleModuleLocationPrimitiveCylinder>(Source);
			Cylinder->HeightAxis = HeightAxis;
			Cylinder->StartRadius.Distribution = MakeConstant(Cylinder, 50.0f);
			Cylinder->StartHeight.Distribution = MakeConstant(Cylinder, 100.0f);
			Cylinder->Velocity = true;
			Cylinder->RadialVelocity = true;
			Cylinder->VelocityScale.Distribution = MakeConstant(Cylinder, 0.1f);
			Lod->Modules.Append({ Lifetime, Cylinder });
			Source->Emitters.Add(Dust);

			FCascadeConvConversionReport Report;
			UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_Cylinder"), &Report, FCascadeConvOptions());
			if (!TestNotNull(FString::Printf(TEXT("%s: system created"), *Label), Converted))
			{
				CascadeConvMaterialTests::CleanupAssets(Folder);
				continue;
			}
			TArray<FVector> Positions;
			TArray<FVector> Velocities;
			SimulateDust(Converted, FTransform(OwnerRotation), Positions, Velocities);

			// Cascade zeroes the velocity along the cylinder's own height axis, then moves it into simulation space. In world
			// space that is the owner's rotated axis; in local space positions and velocities stay in the component's frame.
			const FVector LocalAxis = HeightAxis == PMLPC_HEIGHTAXIS_X ? FVector::XAxisVector : FVector::ZAxisVector;
			const FVector Axis = bLocalSpace ? LocalAxis : OwnerRotation.RotateVector(LocalAxis);
			TestTrue(FString::Printf(TEXT("%s: Dust has particles (%d)"), *Label, Positions.Num()), Positions.Num() > 5 && Positions.Num() == Velocities.Num());
			int32 NumNearAxis = 0;
			for (int32 Index = 0; Index < FMath::Min(Positions.Num(), Velocities.Num()); ++Index)
			{
				const FVector Radial = Positions[Index] - Axis * FVector::DotProduct(Positions[Index], Axis);
				const FVector& Velocity = Velocities[Index];
				TestTrue(FString::Printf(TEXT("%s: velocity %s has no part along the height axis %s"), *Label, *Velocity.ToString(), *Axis.ToString()), FMath::Abs(FVector::DotProduct(Velocity, Axis)) < 0.01);
				// Too close to the axis for a direction; a collapsed shape shows up in the count below.
				if (Radial.Size() < 2.0)
				{
					++NumNearAxis;
					continue;
				}
				TestTrue(FString::Printf(TEXT("%s: velocity %s points out along %s"), *Label, *Velocity.ToString(), *Radial.ToString()), Velocity.Size() > 0.1 && Velocity.GetSafeNormal().Equals(Radial.GetSafeNormal(), 0.01));
			}
			TestTrue(FString::Printf(TEXT("%s: few particles sit on the axis (%d of %d)"), *Label, NumNearAxis, Positions.Num()), NumNearAxis * 10 < Positions.Num());

			CascadeConvMaterialTests::CleanupAssets(Folder);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvCylinderRestrictedRotatedOwnerTest, "CascadeConvV2.Location.CylinderRestrictedAxisRotatedOwner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvCylinderRestrictedRotatedOwnerTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvCylinderTestsPrivate;

	// Cascade restricts the cylinder's own +Y half, then adds StartLocation, then moves both into simulation space.
	const FRotator OwnerRotation(30.0, 90.0, 0.0);
	const FVector StartLocation(20.0, 0.0, 0.0);
	for (const bool bLocalSpace : { false, true })
	{
		const TCHAR* Label = bLocalSpace ? TEXT("local space") : TEXT("world space");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Dust = NewObject<UParticleSpriteEmitter>(Source);
		Dust->SetEmitterName(TEXT("Dust"));
		Dust->CreateLODLevel(0);
		UParticleLODLevel* Lod = Dust->GetLODLevel(0);
		Lod->RequiredModule->bUseLocalSpace = bLocalSpace;
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 600.0f);

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
		UParticleModuleLocationPrimitiveCylinder* Cylinder = NewObject<UParticleModuleLocationPrimitiveCylinder>(Source);
		Cylinder->HeightAxis = PMLPC_HEIGHTAXIS_Z;
		Cylinder->Negative_Y = false;
		Cylinder->StartRadius.Distribution = MakeConstant(Cylinder, 50.0f);
		Cylinder->StartHeight.Distribution = MakeConstant(Cylinder, 100.0f);
		UDistributionVectorConstant* Offset = NewObject<UDistributionVectorConstant>(Cylinder);
		Offset->Constant = StartLocation;
		Cylinder->StartLocation.Distribution = Offset;
		Cylinder->Velocity = true;
		Cylinder->RadialVelocity = true;
		Cylinder->VelocityScale.Distribution = MakeConstant(Cylinder, 0.1f);
		Lod->Modules.Append({ Lifetime, Cylinder });
		Source->Emitters.Add(Dust);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_CylinderHalf"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Label), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}

		TArray<FVector> Positions;
		TArray<FVector> Velocities;
		SimulateDust(Converted, FTransform(OwnerRotation), Positions, Velocities);

		const FVector Up = bLocalSpace ? FVector::ZAxisVector : OwnerRotation.RotateVector(FVector::ZAxisVector);
		const FVector KeptSide = bLocalSpace ? FVector::YAxisVector : OwnerRotation.RotateVector(FVector::YAxisVector);
		const FVector Centre = bLocalSpace ? StartLocation : OwnerRotation.RotateVector(StartLocation);
		TestTrue(FString::Printf(TEXT("%s: Dust has particles (%d)"), Label, Positions.Num()), Positions.Num() > 5 && Positions.Num() == Velocities.Num());
		int32 NumNearAxis = 0;
		for (int32 Index = 0; Index < FMath::Min(Positions.Num(), Velocities.Num()); ++Index)
		{
			const FVector FromCentre = Positions[Index] - Centre;
			const FVector Radial = FromCentre - Up * FVector::DotProduct(FromCentre, Up);
			const FVector& Velocity = Velocities[Index];
			TestTrue(FString::Printf(TEXT("%s: %s is on the kept half"), Label, *FromCentre.ToString()), FVector::DotProduct(FromCentre, KeptSide) > -0.5);
			TestTrue(FString::Printf(TEXT("%s: velocity %s has no part along the height axis"), Label, *Velocity.ToString()), FMath::Abs(FVector::DotProduct(Velocity, Up)) < 0.01);
			if (Radial.Size() < 2.0)
			{
				++NumNearAxis;
				continue;
			}
			TestTrue(FString::Printf(TEXT("%s: velocity %s points out along %s"), Label, *Velocity.ToString(), *Radial.ToString()), Velocity.Size() > 0.1 && Velocity.GetSafeNormal().Equals(Radial.GetSafeNormal(), 0.02));
		}
		TestTrue(FString::Printf(TEXT("%s: few particles sit on the axis (%d of %d)"), Label, NumNearAxis, Positions.Num()), NumNearAxis * 10 < Positions.Num());

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSphereRadialVelocityTest, "CascadeConvV2.Location.SphereVelocityRotatedOwner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSphereRadialVelocityTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvCylinderTestsPrivate;

	const FRotator OwnerRotation(30.0, 90.0, 0.0);
	for (const bool bLocalSpace : { false, true })
	{
		const TCHAR* Label = bLocalSpace ? TEXT("local space") : TEXT("world space");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Dust = NewObject<UParticleSpriteEmitter>(Source);
		Dust->SetEmitterName(TEXT("Dust"));
		Dust->CreateLODLevel(0);
		UParticleLODLevel* Lod = Dust->GetLODLevel(0);
		Lod->RequiredModule->bUseLocalSpace = bLocalSpace;
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 600.0f);

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
		UParticleModuleLocationPrimitiveSphere* Sphere = NewObject<UParticleModuleLocationPrimitiveSphere>(Source);
		Sphere->StartRadius.Distribution = MakeConstant(Sphere, 50.0f);
		Sphere->Velocity = true;
		Sphere->VelocityScale.Distribution = MakeConstant(Sphere, 0.1f);
		Lod->Modules.Append({ Lifetime, Sphere });
		Source->Emitters.Add(Dust);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_Sphere"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Label), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}

		TArray<FVector> Positions;
		TArray<FVector> Velocities;
		SimulateDust(Converted, FTransform(OwnerRotation), Positions, Velocities);

		// Cascade's sphere velocity points away from the centre, however the owner is rotated.
		TestTrue(FString::Printf(TEXT("%s: Dust has particles (%d)"), Label, Positions.Num()), Positions.Num() > 5 && Positions.Num() == Velocities.Num());
		int32 NumNearCentre = 0;
		for (int32 Index = 0; Index < FMath::Min(Positions.Num(), Velocities.Num()); ++Index)
		{
			if (Positions[Index].Size() < 2.0)
			{
				++NumNearCentre;
				continue;
			}
			TestTrue(FString::Printf(TEXT("%s: velocity %s points out along %s"), Label, *Velocities[Index].ToString(), *Positions[Index].ToString()), Velocities[Index].Size() > 0.1 && Velocities[Index].GetSafeNormal().Equals(Positions[Index].GetSafeNormal(), 0.01));
		}
		TestTrue(FString::Printf(TEXT("%s: few particles sit on the centre (%d of %d)"), Label, NumNearCentre, Positions.Num()), NumNearCentre * 10 < Positions.Num());

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvShapeLocationOwnerScaleTest, "CascadeConvV2.Location.ShapeLocationOwnerScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvShapeLocationOwnerScaleTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvCylinderTestsPrivate;

	// Cascade's emitter-to-simulation transform has no scale, so a scaled owner leaves Initial Location and sphere offsets
	// and the sphere velocity at their authored size, in world and local space. Ignore keeps Niagara's scaled world-space offsets.
	const FTransform OwnerTransform(FRotator(0.0, 35.0, 0.0), FVector(1700.0, -2300.0, 450.0), FVector(3.0));
	const FVector InitialOffset(50.0, 0.0, 0.0);
	const double Radius = 30.0;
	const double VelocityScale = 0.1;
	const TPair<bool, bool> LocalSpaceAndEmulateCases[] = { { false, true }, { true, true }, { false, false } };
	for (const TPair<bool, bool>& Case : LocalSpaceAndEmulateCases)
	{
		const bool bLocalSpace = Case.Key;
		const bool bEmulate = Case.Value;
		const double OffsetScale = bEmulate ? 1.0 : OwnerTransform.GetScale3D().X;
		const FString Label = FString::Printf(TEXT("%s, %s"), bLocalSpace ? TEXT("local space") : TEXT("world space"), bEmulate ? TEXT("emulate") : TEXT("ignore"));
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Dust = NewObject<UParticleSpriteEmitter>(Source);
		Dust->SetEmitterName(TEXT("Dust"));
		Dust->CreateLODLevel(0);
		UParticleLODLevel* Lod = Dust->GetLODLevel(0);
		Lod->RequiredModule->bUseLocalSpace = bLocalSpace;
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 600.0f);

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
		UParticleModuleLocation* Initial = NewObject<UParticleModuleLocation>(Source);
		UDistributionVectorConstant* InitialValue = NewObject<UDistributionVectorConstant>(Initial);
		InitialValue->Constant = InitialOffset;
		Initial->StartLocation.Distribution = InitialValue;
		UParticleModuleLocationPrimitiveSphere* Sphere = NewObject<UParticleModuleLocationPrimitiveSphere>(Source);
		Sphere->StartRadius.Distribution = MakeConstant(Sphere, float(Radius));
		Sphere->Velocity = true;
		Sphere->VelocityScale.Distribution = MakeConstant(Sphere, float(VelocityScale));
		Lod->Modules.Append({ Lifetime, Initial, Sphere });
		Source->Emitters.Add(Dust);

		FCascadeConvOptions Options;
		Options.OwnerScaleMode = bEmulate ? ECascadeConvOwnerScaleMode::EmulateCascade : ECascadeConvOwnerScaleMode::Ignore;
		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_OwnerScale"), &Report, Options);
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), *Label), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}

		TArray<FVector> Positions;
		TArray<FVector> Velocities;
		SimulateDust(Converted, OwnerTransform, Positions, Velocities);
		TestTrue(FString::Printf(TEXT("%s: Dust has particles (%d)"), *Label, Positions.Num()), Positions.Num() > 5 && Positions.Num() == Velocities.Num());

		// Positions are in simulation space: world space places Cascade's unscaled offset on the owner, rotated.
		const FVector Centre = bLocalSpace ? InitialOffset : OwnerTransform.GetLocation() + OwnerTransform.GetRotation().RotateVector(InitialOffset);
		double MaxOffset = 0.0;
		double MaxSpeed = 0.0;
		for (int32 Index = 0; Index < FMath::Min(Positions.Num(), Velocities.Num()); ++Index)
		{
			MaxOffset = FMath::Max(MaxOffset, FVector::Dist(Positions[Index], Centre));
			MaxSpeed = FMath::Max(MaxSpeed, Velocities[Index].Size());
		}
		// Two frames of travel at the largest speed add well under a unit.
		const double ExpectedSpeed = Radius * VelocityScale * OffsetScale;
		if (bEmulate)
		{
			TestTrue(FString::Printf(TEXT("%s: offsets reach the authored radius %.1f (largest %.2f)"), *Label, Radius, MaxOffset), MaxOffset > 0.75 * Radius && MaxOffset < Radius + 1.0);
		}
		else
		{
			// Niagara scales the offsets, so particles leave Cascade's sphere.
			TestTrue(FString::Printf(TEXT("%s: offsets pass the authored radius %.1f (largest %.2f)"), *Label, Radius, MaxOffset), MaxOffset > 1.5 * Radius);
		}
		TestTrue(FString::Printf(TEXT("%s: speeds reach the expected %.2f (largest %.2f)"), *Label, ExpectedSpeed, MaxSpeed), MaxSpeed > 0.75 * ExpectedSpeed && MaxSpeed < ExpectedSpeed + 0.1);

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
