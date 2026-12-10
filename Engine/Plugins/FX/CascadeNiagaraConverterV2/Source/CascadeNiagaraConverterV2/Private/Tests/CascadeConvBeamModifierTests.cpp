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
#include "Particles/Beam/ParticleModuleBeamModifier.h"
#include "Particles/Beam/ParticleModuleBeamSource.h"
#include "Particles/Beam/ParticleModuleBeamTarget.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvBeamModifierTestsPrivate
{
	UDistributionVectorConstant* MakeConstantVector(UObject* Outer, const FVector& Value)
	{
		UDistributionVectorConstant* Distribution = NewObject<UDistributionVectorConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	// A beam from the component to an absolute world target, its start moved by a world-space Source Beam Modifier. With
	// bSourceModule false there is no Beam Source module, and with bSourceEnabled false it is disabled; either way Cascade
	// starts the beam at the component's position. An inert Source modifier after the real one changes nothing.
	UParticleSystem* MakeBeamSource(const FString& Folder, bool bSourceModule, bool bSourceEnabled, const FVector& TargetWorld, const FVector& StartChange)
	{
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Beam = NewObject<UParticleSpriteEmitter>(Source);
		Beam->SetEmitterName(TEXT("Beam"));
		Beam->CreateLODLevel(0);
		UParticleLODLevel* Lod = Beam->GetLODLevel(0);
		UDistributionFloatConstant* Rate = NewObject<UDistributionFloatConstant>(Lod->SpawnModule);
		Rate->Constant = 10.0f;
		Lod->SpawnModule->Rate.Distribution = Rate;
		Lod->TypeDataModule = NewObject<UParticleModuleTypeDataBeam2>(Source);

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		UDistributionFloatConstant* LifetimeValue = NewObject<UDistributionFloatConstant>(Lifetime);
		LifetimeValue->Constant = 1.0f;
		Lifetime->Lifetime.Distribution = LifetimeValue;
		Lod->Modules.Add(Lifetime);

		if (bSourceModule)
		{
			UParticleModuleBeamSource* BeamSource = NewObject<UParticleModuleBeamSource>(Source);
			BeamSource->Source.Distribution = MakeConstantVector(BeamSource, FVector::ZeroVector);
			BeamSource->bSourceAbsolute = false;
			BeamSource->bEnabled = bSourceEnabled;
			Lod->Modules.Add(BeamSource);
		}

		UParticleModuleBeamTarget* BeamTarget = NewObject<UParticleModuleBeamTarget>(Source);
		BeamTarget->Target.Distribution = MakeConstantVector(BeamTarget, TargetWorld);
		BeamTarget->bTargetAbsolute = true;
		Lod->Modules.Add(BeamTarget);

		UParticleModuleBeamModifier* Modifier = NewObject<UParticleModuleBeamModifier>(Source);
		Modifier->ModifierType = PEB2MT_Source;
		Modifier->PositionOptions.bModify = true;
		Modifier->PositionOptions.bScale = false;
		Modifier->Position.Distribution = MakeConstantVector(Modifier, StartChange);
		Lod->Modules.Add(Modifier);

		UParticleModuleBeamModifier* InertModifier = NewObject<UParticleModuleBeamModifier>(Source);
		InertModifier->ModifierType = PEB2MT_Source;
		InertModifier->PositionOptions.bModify = false;
		InertModifier->TangentOptions.bModify = false;
		InertModifier->StrengthOptions.bModify = false;
		Lod->Modules.Add(InertModifier);

		Source->Emitters.Add(Beam);
		return Source;
	}

	// The Beam particles' simulation-space positions after half a second at 30 frames a second, from a component at Transform.
	TArray<FVector> SimulateBeam(UNiagaraSystem* System, const FTransform& Transform)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, Transform);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		TArray<FVector> Positions;
		for (int32 Frame = 0; Frame < 15; ++Frame)
		{
			Positions.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), TEXT("Beam"));
			}
		}
		Component->DestroyComponent();
		return Positions;
	}

	double ClosestDistance(TConstArrayView<FVector> Positions, const FVector& Point)
	{
		double Closest = TNumericLimits<double>::Max();
		for (const FVector& Position : Positions)
		{
			Closest = FMath::Min(Closest, FVector::Dist(Position, Point));
		}
		return Closest;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvBeamModifierWorldSpaceTest, "CascadeConvV2.Beam.ModifierWorldSpace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvBeamModifierWorldSpaceTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvBeamModifierTestsPrivate;

	// Cascade places the start in world space and then adds the modifier, so a component turned a quarter about Z still moves
	// the start along world X; adding it before the transform would move it along world Y.
	const FTransform ComponentTransform(FRotator(0.0, 90.0, 0.0), FVector(1000.0, 0.0, 0.0));
	const FVector TargetWorld(1000.0, 0.0, 500.0);
	const FVector StartChange(50.0, 0.0, 0.0);
	const FVector ExpectedStart = ComponentTransform.GetLocation() + StartChange;
	const FVector RotatedStart = ComponentTransform.GetLocation() + ComponentTransform.TransformVector(StartChange);

	struct FCase
	{
		const TCHAR* Name;
		bool bSourceModule;
		bool bSourceEnabled;
	};
	const FCase Cases[] = {
		{ TEXT("Relative Beam Source"), true, true },
		{ TEXT("No Beam Source"), false, false },
		{ TEXT("Disabled Beam Source"), true, false },
	};

	for (const FCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeBeamSource(Folder, Case.bSourceModule, Case.bSourceEnabled, TargetWorld, StartChange);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_BeamModifier"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Name), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		const TArray<FVector> Positions = SimulateBeam(Converted, ComponentTransform);
		const double ToExpected = ClosestDistance(Positions, ExpectedStart);
		const double ToRotated = ClosestDistance(Positions, RotatedStart);
		AddInfo(FString::Printf(TEXT("%s: %d beam particles; closest to the expected start %.2f, to the rotated start %.2f"), Case.Name, Positions.Num(), ToExpected, ToRotated));
		TestTrue(FString::Printf(TEXT("%s: the beam has particles"), Case.Name), Positions.Num() > 0);
		TestTrue(FString::Printf(TEXT("%s: the beam starts at the component plus the world-space change"), Case.Name), ToExpected < 1.0);
		TestTrue(FString::Printf(TEXT("%s: the change is not turned with the component"), Case.Name), ToRotated > 10.0);

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvBeamRelativeTargetTest, "CascadeConvV2.Beam.RelativeTargetInComponentFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvBeamRelativeTargetTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvBeamModifierTestsPrivate;

	// Cascade places a relative target at ComponentTransform.TransformPosition(Target): turned, scaled and moved with the component.
	const FTransform ComponentTransform(FRotator(0.0, 90.0, 0.0), FVector(1000.0, 200.0, 0.0), FVector(2.0));
	const FVector TargetLocal(300.0, 0.0, 100.0);
	const FVector ExpectedEnd = ComponentTransform.TransformPosition(TargetLocal);

	for (const bool bLocalSpace : { false, true })
	{
		const TCHAR* SpaceName = bLocalSpace ? TEXT("Local space") : TEXT("World space");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeBeamSource(Folder, true, true, TargetLocal, FVector::ZeroVector);
		UParticleLODLevel* Lod = Source->Emitters[0]->GetLODLevel(0);
		Lod->RequiredModule->bUseLocalSpace = bLocalSpace;
		// The converted ribbon spreads a burst along the beam; rate-spawned points all sit at its start.
		CastChecked<UDistributionFloatConstant>(Lod->SpawnModule->Rate.Distribution)->Constant = 0.0f;
		FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
		Burst.Count = 10;
		Burst.CountLow = -1;
		Burst.Time = 0.0f;
		for (UParticleModule* Module : Lod->Modules)
		{
			if (UParticleModuleBeamTarget* BeamTarget = Cast<UParticleModuleBeamTarget>(Module))
			{
				BeamTarget->bTargetAbsolute = false;
			}
			if (UParticleModuleBeamModifier* Modifier = Cast<UParticleModuleBeamModifier>(Module))
			{
				Modifier->bEnabled = false;
			}
		}

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_BeamTarget"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), SpaceName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		const TArray<FVector> Positions = SimulateBeam(Converted, ComponentTransform);
		const double ToExpected = ClosestDistance(Positions, ExpectedEnd);
		const double ToStart = ClosestDistance(Positions, ComponentTransform.GetLocation());
		FVector Farthest = ComponentTransform.GetLocation();
		for (const FVector& Position : Positions)
		{
			Farthest = FVector::Dist(Position, ComponentTransform.GetLocation()) > FVector::Dist(Farthest, ComponentTransform.GetLocation()) ? Position : Farthest;
		}
		TestTrue(FString::Printf(TEXT("%s: the beam has particles"), SpaceName), Positions.Num() > 0);
		TestTrue(FString::Printf(TEXT("%s: the beam starts at the component"), SpaceName), ToStart < 1.0);
		TestTrue(FString::Printf(TEXT("%s: the beam ends at the target in the component frame %s, not %s"), SpaceName, *ExpectedEnd.ToString(), *Farthest.ToString()), ToExpected < 1.0 && FVector::Dist(Farthest, ExpectedEnd) < 1.0);

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
