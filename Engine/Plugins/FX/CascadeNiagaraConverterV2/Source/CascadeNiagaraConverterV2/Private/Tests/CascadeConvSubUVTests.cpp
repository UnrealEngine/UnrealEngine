// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/SubUV/ParticleModuleSubUV.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvSubUVTestsPrivate
{
	UDistributionFloatConstant* MakeFloat(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	// The live Sprite particles' values of a float attribute after half a second.
	TArray<float> SimulateAttribute(UNiagaraSystem* System, const TCHAR* AttributeName)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		TArray<float> Values;
		for (int32 Frame = 0; Frame < 15; ++Frame)
		{
			Values.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadFloatAttribute(Values, AttributeName, TEXT("Sprite"));
			}
		}

		PreviewScene.RemoveComponent(Component);
		return Values;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSubUVImageIndexTest, "CascadeConvV2.SubUV.ImageIndexModes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSubUVImageIndexTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSubUVTestsPrivate;

	struct FSubUVCase
	{
		const TCHAR* Label;
		EParticleSubUVInterpMethod Method;
		int32 RandomImageChanges;
	};

	// Cascade picks a random image on a particle's first update even with no image changes; linear modes read the curve.
	const int32 TotalSubImages = 4;
	const float CurveIndex = 2.7f;
	const FSubUVCase Cases[] = {
		{ TEXT("random, no changes"), PSUVIM_Random, 0 },
		{ TEXT("random blend, 3 changes"), PSUVIM_Random_Blend, 3 },
		{ TEXT("linear"), PSUVIM_Linear, 0 },
		{ TEXT("linear blend"), PSUVIM_Linear_Blend, 0 },
	};
	for (const FSubUVCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Sprite = NewObject<UParticleSpriteEmitter>(Source);
		Sprite->SetEmitterName(TEXT("Sprite"));
		Sprite->CreateLODLevel(0);
		UParticleLODLevel* Lod = Sprite->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 60.0f);
		Lod->RequiredModule->InterpolationMethod = Case.Method;
		Lod->RequiredModule->SubImages_Horizontal = 2;
		Lod->RequiredModule->SubImages_Vertical = 2;
		Lod->RequiredModule->RandomImageChanges = Case.RandomImageChanges;

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 1.0f);
		UParticleModuleSubUV* SubUV = NewObject<UParticleModuleSubUV>(Source);
		SubUV->SubImageIndex.Distribution = MakeFloat(SubUV, CurveIndex);
		Lod->Modules.Append({ Lifetime, SubUV });
		Source->Emitters.Add(Sprite);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_SubUV"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Label), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		// Fixed seeds, so only an unwritten index can differ between runs.
		for (FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
		{
			if (FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData())
			{
				Data->DeterminismMode = ENiagaraDeterminismMode::Unique;
				Data->RandomSeed = 7;
			}
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		const TArray<float> Indices = SimulateAttribute(Converted, TEXT("SubImageIndex"));
		TestTrue(FString::Printf(TEXT("%s: has live particles (%d)"), Case.Label, Indices.Num()), Indices.Num() > 10);
		// An index nothing wrote reads leftover particle memory, so a second run differs.
		TestTrue(FString::Printf(TEXT("%s: a second run gives the same indices"), Case.Label), SimulateAttribute(Converted, TEXT("SubImageIndex")) == Indices);
		TSet<float> Distinct;
		for (const float Index : Indices)
		{
			Distinct.Add(Index);
		}
		if (Case.Method == PSUVIM_Random || Case.Method == PSUVIM_Random_Blend)
		{
			for (const float Index : Indices)
			{
				TestTrue(FString::Printf(TEXT("%s: index %f is a whole sub-image in [0, %d)"), Case.Label, Index, TotalSubImages), Index >= 0.0f && Index < float(TotalSubImages) && FMath::IsNearlyZero(FMath::Frac(Index), 0.0001f));
			}
			// Without the first-update pick every particle keeps its unset index.
			TestTrue(FString::Printf(TEXT("%s: particles pick different images (%d distinct)"), Case.Label, Distinct.Num()), Distinct.Num() > 1);

			// The oldest particles are halfway through life: with 3 changes (one per 0.2475) they have re-picked since their
			// first update; with none they have not.
			const TArray<float> PickTimes = SimulateAttribute(Converted, TEXT("CascadeSubUVRandomImageTime"));
			const float LatestPick = PickTimes.Num() > 0 ? FMath::Max(PickTimes) : 0.0f;
			if (Case.RandomImageChanges > 0)
			{
				TestTrue(FString::Printf(TEXT("%s: images change during life (latest pick at age %f)"), Case.Label, LatestPick), LatestPick > 0.2f);
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s: images stay after the first pick (latest pick at age %f)"), Case.Label, LatestPick), PickTimes.Num() > 0 && LatestPick < 0.05f);
			}
		}
		else
		{
			const float Expected = Case.Method == PSUVIM_Linear ? FMath::TruncToFloat(CurveIndex) : CurveIndex;
			for (const float Index : Indices)
			{
				TestTrue(FString::Printf(TEXT("%s: index %f is %f"), Case.Label, Index, Expected), FMath::IsNearlyEqual(Index, Expected, 0.001f));
			}
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
