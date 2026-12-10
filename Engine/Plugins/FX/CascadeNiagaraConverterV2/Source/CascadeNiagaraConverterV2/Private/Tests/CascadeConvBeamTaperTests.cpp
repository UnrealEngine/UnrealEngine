// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionFloatConstantCurve.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Beam/ParticleModuleBeamSource.h"
#include "Particles/Beam/ParticleModuleBeamTarget.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Size/ParticleModuleSize.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataBeam2.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvBeamTaperTestsPrivate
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvBeamTaperTest, "CascadeConvV2.Beam.TaperScalesWidthAlongBeam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvBeamTaperTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvBeamTaperTestsPrivate;

	// Cascade samples TaperFactor(u) * TaperScale(u) at InterpolationPoints + 1 places along a beam and scales Size.X either side by it, straight between samples.
	const FVector TargetWorld(1000.0, 0.0, 0.0);
	const float TaperScale = 2.0f;
	const float SizeX = 5.0f;
	const FVector2D TaperKeys[] = { FVector2D(0.0, 1.0), FVector2D(0.5, 0.25), FVector2D(1.0, 1.0) };
	struct FTaperCase
	{
		const TCHAR* Name;
		int32 InterpolationPoints;
	};
	const FTaperCase Cases[] = {
		{ TEXT("Interpolated"), 2 },
		{ TEXT("Ends only"), 0 },
	};
	for (const FTaperCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Beam = NewObject<UParticleSpriteEmitter>(Source);
		Beam->SetEmitterName(TEXT("Beam"));
		Beam->CreateLODLevel(0);
		UParticleLODLevel* Lod = Beam->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 0.0f);
		FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
		Burst.Count = 11;
		Burst.CountLow = -1;
		Burst.Time = 0.0f;

		UParticleModuleTypeDataBeam2* BeamTypeData = NewObject<UParticleModuleTypeDataBeam2>(Source);
		BeamTypeData->TaperMethod = PEBTM_Full;
		BeamTypeData->InterpolationPoints = Case.InterpolationPoints;
		UDistributionFloatConstantCurve* TaperFactor = NewObject<UDistributionFloatConstantCurve>(BeamTypeData);
		for (const FVector2D& Key : TaperKeys)
		{
			const int32 KeyIndex = TaperFactor->ConstantCurve.AddPoint(static_cast<float>(Key.X), static_cast<float>(Key.Y));
			TaperFactor->ConstantCurve.Points[KeyIndex].InterpMode = CIM_Linear;
		}
		BeamTypeData->TaperFactor.Distribution = TaperFactor;
		BeamTypeData->TaperScale.Distribution = MakeFloat(BeamTypeData, TaperScale);
		Lod->TypeDataModule = BeamTypeData;

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 1.0f);
		UParticleModuleBeamSource* BeamSource = NewObject<UParticleModuleBeamSource>(Source);
		BeamSource->Source.Distribution = MakeVector(BeamSource, FVector::ZeroVector);
		UParticleModuleBeamTarget* BeamTarget = NewObject<UParticleModuleBeamTarget>(Source);
		BeamTarget->Target.Distribution = MakeVector(BeamTarget, TargetWorld);
		BeamTarget->bTargetAbsolute = true;
		UParticleModuleSize* Size = NewObject<UParticleModuleSize>(Source);
		Size->StartSize.Distribution = MakeVector(Size, FVector(SizeX));
		Lod->Modules.Append({ Lifetime, BeamSource, BeamTarget, Size });
		Source->Emitters.Add(Beam);

		const int32 TaperCount = Case.InterpolationPoints > 0 ? Case.InterpolationPoints + 1 : 2;
		TArray<float> TaperSamples;
		for (int32 TaperIndex = 0; TaperIndex < TaperCount; ++TaperIndex)
		{
			TaperSamples.Add(TaperFactor->GetValue(static_cast<float>(TaperIndex) / static_cast<float>(TaperCount - 1)) * TaperScale);
		}

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_BeamTaper"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Name), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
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

		TArray<FVector> Positions;
		TArray<float> Widths;
		for (int32 Frame = 0; Frame < 10; ++Frame)
		{
			Positions.Reset();
			Widths.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), TEXT("Beam"));
				CapturedCache->ReadFloatAttribute(Widths, TEXT("RibbonWidth"), TEXT("Beam"));
			}
		}
		PreviewScene.RemoveComponent(Component);
		Component->DestroyComponent();

		const bool bSampled = Positions.Num() == 11 && Widths.Num() == Positions.Num();
		TestTrue(FString::Printf(TEXT("%s: the beam has its points (%d, %d widths)"), Case.Name, Positions.Num(), Widths.Num()), bSampled);
		for (int32 Index = 0; bSampled && Index < Positions.Num(); ++Index)
		{
			const double Place = FVector::Dist(Positions[Index], FVector::ZeroVector) / TargetWorld.Size();
			// The curve's lookup table rounds off the corner at a taper sample.
			const double Step = FMath::Clamp(Place, 0.0, 1.0) * (TaperCount - 1);
			const int32 Lower = FMath::Min(FMath::FloorToInt32(Step), TaperCount - 2);
			const double Expected = 2.0 * SizeX * FMath::Lerp(TaperSamples[Lower], TaperSamples[Lower + 1], Step - Lower);
			TestTrue(FString::Printf(TEXT("%s: point %d at %.2f along the beam is %f wide, expected %f"), Case.Name, Index, Place, Widths[Index], Expected), FMath::IsNearlyEqual(Widths[Index], Expected, Expected * 0.05));
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
