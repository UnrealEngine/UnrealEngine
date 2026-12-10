// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Converters/IFXConverters.h"
#include "Converters/Modules/CascadeSizeShared.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Distributions/DistributionVectorUniform.h"
#include "Distributions/DistributionVectorUniformCurve.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Size/ParticleModuleSize.h"
#include "Particles/Size/ParticleModuleSizeMultiplyLife.h"
#include "Particles/Size/ParticleModuleSizeScale.h"
#include "Particles/Size/ParticleModuleSizeScaleBySpeed.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"
#include "Particles/TypeData/ParticleModuleTypeDataRibbon.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvSizeTestsPrivate
{
	UDistributionFloatConstant* MakeFloat(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	UDistributionVectorConstant* MakeVector(UObject* Outer, float Value)
	{
		UDistributionVectorConstant* Distribution = NewObject<UDistributionVectorConstant>(Outer);
		Distribution->Constant = FVector(Value);
		return Distribution;
	}

	// The live particles' values of a float or vector attribute on the named emitter after half a second.
	TArray<float> SimulateAttribute(UNiagaraSystem* System, const TCHAR* EmitterName, const TCHAR* AttributeName, const FTransform& OwnerTransform = FTransform::Identity)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, OwnerTransform);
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
				TArray<FFloat16> Halfs;
				TArray<int32> Ints;
				CapturedCache->ReadAttribute(Values, Halfs, Ints, AttributeName, EmitterName);
			}
		}

		PreviewScene.RemoveComponent(Component);
		return Values;
	}

	// The live Trail particles' drawn ScaledRibbonWidth after half a second, on an unscaled owner. The renderer binds the drawn
	// copy, so ScaledRibbonWidth itself is trimmed from the particle data.
	TArray<float> SimulateScaledRibbonWidth(UNiagaraSystem* System)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		TArray<float> Widths;
		for (int32 Frame = 0; Frame < 15; ++Frame)
		{
			Widths.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadFloatAttribute(Widths, TEXT("CascadeDrawnScaledRibbonWidth"), TEXT("Trail"));
			}
		}

		Component->DestroyComponent();
		return Widths;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvRibbonSizeScaleThenLifeTest, "CascadeConvV2.Size.RibbonSizeScaleThenLife",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvRibbonSizeScaleThenLifeTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSizeTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleSpriteEmitter* Trail = NewObject<UParticleSpriteEmitter>(Source);
	Trail->SetEmitterName(TEXT("Trail"));
	Trail->CreateLODLevel(0);
	UParticleLODLevel* Lod = Trail->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 30.0f);
	Lod->TypeDataModule = NewObject<UParticleModuleTypeDataRibbon>(Source);

	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 2.0f);
	UParticleModuleSizeScale* SizeScale = NewObject<UParticleModuleSizeScale>(Source);
	SizeScale->SizeScale.Distribution = MakeVector(SizeScale, 2.0f);
	UParticleModuleSizeMultiplyLife* SizeByLife = NewObject<UParticleModuleSizeMultiplyLife>(Source);
	SizeByLife->LifeMultiplier.Distribution = MakeVector(SizeByLife, 3.0f);
	UParticleModuleSize* Size = NewObject<UParticleModuleSize>(Source);
	Size->StartSize.Distribution = MakeVector(Size, 10.0f);
	// Size Scale ahead of Size By Life, with the initial Size last.
	Lod->Modules.Append({ Lifetime, SizeScale, SizeByLife, Size });
	Source->Emitters.Add(Trail);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_RibbonSize"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);
	for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
	{
		TArray<UNiagaraScript*> Scripts;
		Handle.GetEmitterData()->GetScripts(Scripts, false);
		for (const UNiagaraScript* Script : Scripts)
		{
			TestTrue(FString::Printf(TEXT("%s script %s compiles"), *Handle.GetName().ToString(), *Script->GetName()), Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);
		}
	}

	// Cascade: Size = 10 * 2 (Size Scale), then * 3 (Size By Life) = 60 half-width, so a 120 wide ribbon.
	const TArray<float> Widths = SimulateScaledRibbonWidth(Converted);
	TestTrue(FString::Printf(TEXT("Trail has live particles (%d)"), Widths.Num()), Widths.Num() > 0);
	for (int32 Index = 0; Index < Widths.Num(); ++Index)
	{
		TestTrue(FString::Printf(TEXT("Trail particle %d ScaledRibbonWidth %f is 120"), Index, Widths[Index]), FMath::IsNearlyEqual(Widths[Index], 120.0f, 0.01f));
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSizeByLifeTwiceTest, "CascadeConvV2.Size.SizeByLifeTwice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSizeByLifeTwiceTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSizeTestsPrivate;

	// Sprites scale SpriteSize, meshes Scale; both stack through their module's Transient factor.
	for (const bool bMesh : { false, true })
	{
		const TCHAR* AttributeName = bMesh ? TEXT("Scale") : TEXT("SpriteSize");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Puffs = NewObject<UParticleSpriteEmitter>(Source);
		Puffs->SetEmitterName(TEXT("Puffs"));
		Puffs->CreateLODLevel(0);
		UParticleLODLevel* Lod = Puffs->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 30.0f);
		if (bMesh)
		{
			Lod->TypeDataModule = NewObject<UParticleModuleTypeDataMesh>(Source);
		}

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 2.0f);
		UParticleModuleSize* Size = NewObject<UParticleModuleSize>(Source);
		Size->StartSize.Distribution = MakeVector(Size, 10.0f);
		UParticleModuleSizeMultiplyLife* FirstByLife = NewObject<UParticleModuleSizeMultiplyLife>(Source);
		FirstByLife->LifeMultiplier.Distribution = MakeVector(FirstByLife, 2.0f);
		UParticleModuleSizeMultiplyLife* SecondByLife = NewObject<UParticleModuleSizeMultiplyLife>(Source);
		SecondByLife->LifeMultiplier.Distribution = MakeVector(SecondByLife, 3.0f);
		Lod->Modules.Append({ Lifetime, Size, FirstByLife, SecondByLife });
		Source->Emitters.Add(Puffs);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_SizeByLife"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), AttributeName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		// Cascade: Size = 10 * 2 * 3 = 60 on every axis.
		const TArray<float> Sizes = SimulateAttribute(Converted, TEXT("Puffs"), AttributeName);
		TestTrue(FString::Printf(TEXT("%s: Puffs has live particles (%d values)"), AttributeName, Sizes.Num()), Sizes.Num() > 0);
		for (int32 Index = 0; Index < Sizes.Num(); ++Index)
		{
			TestTrue(FString::Printf(TEXT("%s: Puffs component %d is %f, expected 60"), AttributeName, Index, Sizes[Index]), FMath::IsNearlyEqual(Sizes[Index], 60.0f, 0.01f));
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvSizeByLifeThenSizeScaleTest, "CascadeConvV2.Size.SizeByLifeThenSizeScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvSizeByLifeThenSizeScaleTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSizeTestsPrivate;

	for (const bool bMesh : { false, true })
	{
		const TCHAR* AttributeName = bMesh ? TEXT("Scale") : TEXT("SpriteSize");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Puffs = NewObject<UParticleSpriteEmitter>(Source);
		Puffs->SetEmitterName(TEXT("Puffs"));
		Puffs->CreateLODLevel(0);
		UParticleLODLevel* Lod = Puffs->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 30.0f);
		if (bMesh)
		{
			Lod->TypeDataModule = NewObject<UParticleModuleTypeDataMesh>(Source);
		}

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 2.0f);
		UParticleModuleSize* Size = NewObject<UParticleModuleSize>(Source);
		Size->StartSize.Distribution = MakeVector(Size, 10.0f);
		UParticleModuleSizeMultiplyLife* SizeByLife = NewObject<UParticleModuleSizeMultiplyLife>(Source);
		SizeByLife->LifeMultiplier.Distribution = MakeVector(SizeByLife, 3.0f);
		UParticleModuleSizeScale* SizeScale = NewObject<UParticleModuleSizeScale>(Source);
		SizeScale->SizeScale.Distribution = MakeVector(SizeScale, 2.0f);
		Lod->Modules.Append({ Lifetime, Size, SizeByLife, SizeScale });
		Source->Emitters.Add(Puffs);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_SizeByLifeThenScale"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), AttributeName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		// Cascade: Size Scale runs last and sets Size = base size 10 * 2, discarding Size By Life's * 3.
		const TArray<float> Sizes = SimulateAttribute(Converted, TEXT("Puffs"), AttributeName);
		TestTrue(FString::Printf(TEXT("%s: Puffs has live particles (%d values)"), AttributeName, Sizes.Num()), Sizes.Num() > 0);
		for (int32 Index = 0; Index < Sizes.Num(); ++Index)
		{
			TestTrue(FString::Printf(TEXT("%s: Puffs component %d is %f, expected 20"), AttributeName, Index, Sizes[Index]), FMath::IsNearlyEqual(Sizes[Index], 20.0f, 0.01f));
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvLockedRectangleSizeTest, "CascadeConvV2.Size.LockedRectangleSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvLockedRectangleSizeTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSizeTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	UParticleSpriteEmitter* Glow = NewObject<UParticleSpriteEmitter>(Source);
	Glow->SetEmitterName(TEXT("Glow"));
	Glow->CreateLODLevel(0);
	UParticleLODLevel* Lod = Glow->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 30.0f);
	Lod->RequiredModule->ScreenAlignment = PSA_Rectangle;

	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 2.0f);
	UParticleModuleSize* Size = NewObject<UParticleModuleSize>(Source);
	UDistributionVectorUniform* SizeRange = NewObject<UDistributionVectorUniform>(Size);
	SizeRange->Min = FVector(1.0, 1.0, 20.0);
	SizeRange->Max = FVector(5.0, 4.0, 20.0);
	SizeRange->LockedAxes = EDVLF_XY;
	Size->StartSize.Distribution = SizeRange;
	Lod->Modules.Append({ Lifetime, Size });
	Source->Emitters.Add(Glow);

	// An XZ lock leaves X and Y free, so the uniform curve converts as a plain Vec2 range.
	UParticleSpriteEmitter* Streak = NewObject<UParticleSpriteEmitter>(Source);
	Streak->SetEmitterName(TEXT("Streak"));
	Streak->CreateLODLevel(0);
	UParticleLODLevel* StreakLod = Streak->GetLODLevel(0);
	StreakLod->SpawnModule->Rate.Distribution = MakeFloat(StreakLod->SpawnModule, 30.0f);
	StreakLod->RequiredModule->ScreenAlignment = PSA_Rectangle;
	UParticleModuleLifetime* StreakLifetime = NewObject<UParticleModuleLifetime>(Source);
	StreakLifetime->Lifetime.Distribution = MakeFloat(StreakLifetime, 2.0f);
	UParticleModuleSize* StreakSize = NewObject<UParticleModuleSize>(Source);
	UDistributionVectorUniformCurve* StreakRange = NewObject<UDistributionVectorUniformCurve>(StreakSize);
	const int32 KeyIndex = StreakRange->ConstantCurve.AddPoint(0.0f, FTwoVectors(FVector(4.0, 6.0, 9.0), FVector(2.0, 3.0, 9.0)));
	StreakRange->ConstantCurve.Points[KeyIndex].InterpMode = CIM_Constant;
	StreakRange->LockedAxes[0] = EDVLF_XZ;
	StreakRange->LockedAxes[1] = EDVLF_XZ;
	StreakSize->StartSize.Distribution = StreakRange;
	StreakLod->Modules.Append({ StreakLifetime, StreakSize });
	Source->Emitters.Add(Streak);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_LockedSize"), &Report, FCascadeConvOptions());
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

	TArray<FVector2D> Sizes;
	TArray<FVector2D> StreakSizes;
	for (int32 Frame = 0; Frame < 15; ++Frame)
	{
		Sizes.Reset();
		StreakSizes.Reset();
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
		{
			CapturedCache->ReadVector2Attribute(Sizes, TEXT("SpriteSize"), TEXT("Glow"));
			CapturedCache->ReadVector2Attribute(StreakSizes, TEXT("SpriteSize"), TEXT("Streak"));
		}
	}
	PreviewScene.RemoveComponent(Component);
	Component->DestroyComponent();

	// Cascade draws X from 1..5 and copies it to Y; the Vec2 sprite size must keep that pairing rather than fall back to a default.
	TestTrue(FString::Printf(TEXT("Glow has live particles (%d)"), Sizes.Num()), Sizes.Num() > 5);
	double SmallestX = UE_BIG_NUMBER;
	double LargestX = -UE_BIG_NUMBER;
	for (int32 Index = 0; Index < Sizes.Num(); ++Index)
	{
		const FVector2D& Sample = Sizes[Index];
		TestTrue(FString::Printf(TEXT("Glow particle %d size (%f, %f) has Y locked to X"), Index, Sample.X, Sample.Y), FMath::IsNearlyEqual(Sample.X, Sample.Y, 0.001));
		TestTrue(FString::Printf(TEXT("Glow particle %d size X %f is within 1..5"), Index, Sample.X), Sample.X >= 0.999 && Sample.X <= 5.001);
		SmallestX = FMath::Min(SmallestX, Sample.X);
		LargestX = FMath::Max(LargestX, Sample.X);
	}
	TestTrue(FString::Printf(TEXT("Glow sizes spread over the range (%f..%f)"), SmallestX, LargestX), LargestX - SmallestX > 1.0);

	TestTrue(FString::Printf(TEXT("Streak has live particles (%d)"), StreakSizes.Num()), StreakSizes.Num() > 5);
	FVector2D SmallestStreak(UE_BIG_NUMBER);
	FVector2D LargestStreak(-UE_BIG_NUMBER);
	bool bAnyUntied = false;
	for (int32 Index = 0; Index < StreakSizes.Num(); ++Index)
	{
		const FVector2D& Sample = StreakSizes[Index];
		TestTrue(FString::Printf(TEXT("Streak particle %d size (%f, %f) is within (2..4, 3..6)"), Index, Sample.X, Sample.Y), Sample.X >= 1.999 && Sample.X <= 4.001 && Sample.Y >= 2.999 && Sample.Y <= 6.001);
		SmallestStreak = FVector2D::Min(SmallestStreak, Sample);
		LargestStreak = FVector2D::Max(LargestStreak, Sample);
		bAnyUntied |= !FMath::IsNearlyEqual(Sample.Y, Sample.X * 1.5, 0.01);
	}
	TestTrue(FString::Printf(TEXT("Streak sizes spread over both ranges (%s..%s)"), *SmallestStreak.ToString(), *LargestStreak.ToString()), LargestStreak.X - SmallestStreak.X > 0.5 && LargestStreak.Y - SmallestStreak.Y > 0.75);
	TestTrue(TEXT("Streak X and Y are drawn independently"), bAnyUntied);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvGpuSizeOverrideTest, "CascadeConvV2.Size.GpuSizeOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvGpuSizeOverrideTest::RunTest(const FString& Parameters)
{
	UParticleSystem* Source = NewObject<UParticleSystem>(GetTransientPackage());
	UParticleModuleTypeDataGpu* Gpu = NewObject<UParticleModuleTypeDataGpu>(Source);
	UParticleModuleSizeScale* SizeScale = NewObject<UParticleModuleSizeScale>(Source);
	UParticleModuleSizeMultiplyLife* SizeByLife = NewObject<UParticleModuleSizeMultiplyLife>(Source);
	UParticleModuleSizeScaleBySpeed* BySpeed = NewObject<UParticleModuleSizeScaleBySpeed>(Source);

	// The module that overrides Modules[Index] on a GPU emitter, or nullptr.
	const TFunction<const UParticleModule*(TArray<UParticleModule*>, int32)> Overriding = [Gpu](TArray<UParticleModule*> Modules, int32 Index)
	{
		FFXModuleConverterArgs Args;
		Args.CascadeModule = Modules[Index];
		Args.TypeDataModule = Gpu;
		Args.AllModules = Modules;
		Args.ModuleIndex = Index;
		return CascadeConvSize::FindOverridingSizeModule(Args);
	};

	// GPU Size By Life and Size Scale each replace the compiled size curve, so the last one wins.
	TestTrue(TEXT("Size Scale before Size By Life is replaced"), Overriding({ SizeScale, SizeByLife }, 0) == SizeByLife);
	TestNull(TEXT("Size By Life after Size Scale is kept"), Overriding({ SizeScale, SizeByLife }, 1));
	// Initial Size resets the compiled GPU size curve.
	UParticleModuleSize* InitialSize = NewObject<UParticleModuleSize>(Source);
	TestTrue(TEXT("Size By Life before Initial Size is reset"), Overriding({ SizeByLife, InitialSize }, 0) == InitialSize);
	// Size Scale By Speed is a separate GPU factor that multiplies in.
	TestNull(TEXT("Size By Life before Size Scale By Speed is kept"), Overriding({ SizeByLife, BySpeed }, 0));
	TestNull(TEXT("Size Scale By Speed before Size Scale is kept"), Overriding({ BySpeed, SizeScale }, 0));
	// The same module object listed twice applies once, from its last entry.
	TestTrue(TEXT("First entry of a repeated Size Scale is replaced"), Overriding({ SizeScale, SizeScale }, 0) == SizeScale);
	TestNull(TEXT("Last entry of a repeated Size Scale is kept"), Overriding({ SizeScale, SizeScale }, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvOwnerScaleDrawnSizeTest, "CascadeConvV2.Size.OwnerScaleDrawnSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvOwnerScaleDrawnSizeTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvSizeTestsPrivate;

	struct FDrawnCase
	{
		const TCHAR* EmitterName;
		const TCHAR* SourceAttribute;
		const TCHAR* DrawnAttribute;
		// Per component; empty when the renderer already draws Cascade's size.
		TArray<float> Factors;
	};

	// Negative Y checks that sprites take the absolute scale while meshes keep its sign.
	const FTransform OwnerTransform(FRotator(0.0, 40.0, 0.0), FVector(-1500.0, 2700.0, 420.0), FVector(2.0, -3.0, 4.0));
	const TArray<FDrawnCase> Cases = {
		{ TEXT("Sprite"), TEXT("SpriteSize"), TEXT("CascadeDrawnSpriteSize"), { 2.0f, 3.0f } },
		{ TEXT("SquareSprite"), TEXT("SpriteSize"), TEXT("CascadeDrawnSpriteSize"), { 2.0f, 2.0f } },
		{ TEXT("WorldMesh"), TEXT("Scale"), TEXT("CascadeDrawnScale"), { 2.0f, -3.0f, 4.0f } },
		{ TEXT("LocalMesh"), TEXT("Scale"), TEXT("CascadeDrawnScale"), {} },
		{ TEXT("Ribbon"), TEXT("RibbonWidth"), TEXT("CascadeDrawnRibbonWidth"), { 2.0f } },
	};

	for (const ECascadeConvOwnerScaleMode Mode : { ECascadeConvOwnerScaleMode::EmulateCascade, ECascadeConvOwnerScaleMode::Ignore })
	{
		const bool bEmulate = Mode == ECascadeConvOwnerScaleMode::EmulateCascade;
		const TCHAR* ModeLabel = bEmulate ? TEXT("emulate") : TEXT("ignore");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		for (const FDrawnCase& Case : Cases)
		{
			UParticleSpriteEmitter* CascadeEmitter = NewObject<UParticleSpriteEmitter>(Source);
			CascadeEmitter->SetEmitterName(Case.EmitterName);
			CascadeEmitter->CreateLODLevel(0);
			UParticleLODLevel* Lod = CascadeEmitter->GetLODLevel(0);
			Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 30.0f);
			const FString EmitterName = Case.EmitterName;
			Lod->RequiredModule->ScreenAlignment = EmitterName == TEXT("Sprite") ? PSA_Rectangle : PSA_Square;
			Lod->RequiredModule->bUseLocalSpace = EmitterName == TEXT("LocalMesh");
			if (EmitterName.EndsWith(TEXT("Mesh")))
			{
				Lod->TypeDataModule = NewObject<UParticleModuleTypeDataMesh>(Source);
			}
			else if (EmitterName == TEXT("Ribbon"))
			{
				Lod->TypeDataModule = NewObject<UParticleModuleTypeDataRibbon>(Source);
			}

			UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
			Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, 2.0f);
			UParticleModuleSize* Size = NewObject<UParticleModuleSize>(Source);
			UDistributionVectorConstant* SizeValue = NewObject<UDistributionVectorConstant>(Size);
			SizeValue->Constant = FVector(10.0, 20.0, 30.0);
			Size->StartSize.Distribution = SizeValue;
			Lod->Modules.Append({ Lifetime, Size });
			Source->Emitters.Add(CascadeEmitter);
		}

		FCascadeConvOptions Options;
		Options.OwnerScaleMode = Mode;
		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_OwnerScaleDrawn"), &Report, Options);
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), ModeLabel), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		for (const FDrawnCase& Case : Cases)
		{
			const bool bExpectDrawn = bEmulate && Case.Factors.Num() > 0;
			const TArray<float> SourceValues = SimulateAttribute(Converted, Case.EmitterName, Case.SourceAttribute, OwnerTransform);
			const TArray<float> DrawnValues = SimulateAttribute(Converted, Case.EmitterName, Case.DrawnAttribute, OwnerTransform);
			TestTrue(FString::Printf(TEXT("%s %s: has live particles (%d values)"), ModeLabel, Case.EmitterName, SourceValues.Num()), SourceValues.Num() > 0);
			if (!bExpectDrawn)
			{
				TestEqual(FString::Printf(TEXT("%s %s: no %s attribute"), ModeLabel, Case.EmitterName, Case.DrawnAttribute), DrawnValues.Num(), 0);
				continue;
			}

			// Both reads are component-major and come from identical, deterministic simulations.
			if (!TestEqual(FString::Printf(TEXT("%s %s: %s matches %s in count"), ModeLabel, Case.EmitterName, Case.DrawnAttribute, Case.SourceAttribute), DrawnValues.Num(), SourceValues.Num()))
			{
				continue;
			}
			const int32 NumParticles = SourceValues.Num() / Case.Factors.Num();
			for (int32 Index = 0; Index < SourceValues.Num(); ++Index)
			{
				const float Expected = SourceValues[Index] * Case.Factors[Index / NumParticles];
				TestTrue(FString::Printf(TEXT("%s %s: %s value %d is %f, expected %f"), ModeLabel, Case.EmitterName, Case.DrawnAttribute, Index, DrawnValues[Index], Expected), FMath::IsNearlyEqual(DrawnValues[Index], Expected, 0.01f) && Expected != 0.0f);
			}
		}

		// Each renderer draws the drawn attribute when emulating and its own otherwise.
		for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
		{
			const FString EmitterName = Handle.GetName().ToString();
			const FDrawnCase* Case = Cases.FindByPredicate([&EmitterName](const FDrawnCase& Candidate) { return EmitterName == Candidate.EmitterName; });
			if (Case == nullptr)
			{
				continue;
			}
			const FString Expected = FString(TEXT("Particles.")) + (bEmulate && Case->Factors.Num() > 0 ? Case->DrawnAttribute : Case->SourceAttribute);
			int32 NumBindingsChecked = 0;
			for (const UNiagaraRendererProperties* Renderer : Handle.GetEmitterData()->GetRenderers())
			{
				const FNiagaraVariableAttributeBinding* Binding = nullptr;
				if (const UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(Renderer))
				{
					Binding = &Sprite->SpriteSizeBinding;
				}
				else if (const UNiagaraMeshRendererProperties* Mesh = Cast<UNiagaraMeshRendererProperties>(Renderer))
				{
					Binding = &Mesh->ScaleBinding;
				}
				else if (const UNiagaraRibbonRendererProperties* Ribbon = Cast<UNiagaraRibbonRendererProperties>(Renderer))
				{
					Binding = &Ribbon->RibbonWidthBinding;
				}
				if (Binding != nullptr)
				{
					const FString Bound = Binding->GetParamMapBindableVariable().GetName().ToString();
					TestEqual(FString::Printf(TEXT("%s %s: renderer binds %s"), ModeLabel, *EmitterName, *Expected), Bound, Expected);
					++NumBindingsChecked;
				}
			}
			TestEqual(FString::Printf(TEXT("%s %s: one size renderer"), ModeLabel, *EmitterName), NumBindingsChecked, 1);
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
