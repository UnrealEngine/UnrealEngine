// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Distributions/DistributionVectorConstantCurve.h"
#include "Distributions/DistributionVectorParticleParameter.h"
#include "Distributions/DistributionVectorUniform.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Color/ParticleModuleColor.h"
#include "Particles/Color/ParticleModuleColorScaleOverLife.h"
#include "Particles/Event/ParticleModuleEventGenerator.h"
#include "Particles/Event/ParticleModuleEventReceiverSpawn.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvColorTestsPrivate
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

	UParticleLODLevel* AddBurstEmitter(UParticleSystem* Source, const TCHAR* Name, const FVector& StartColor, float LifetimeSeconds = 5.0f)
	{
		UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
		Emitter->SetEmitterName(Name);
		Emitter->CreateLODLevel(0);
		UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeFloat(Lod->SpawnModule, 0.0f);
		FParticleBurst& Burst = Lod->SpawnModule->BurstList.AddDefaulted_GetRef();
		Burst.Count = 4;
		Burst.CountLow = -1;
		Burst.Time = 0.0f;

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeFloat(Lifetime, LifetimeSeconds);
		UParticleModuleColor* Color = NewObject<UParticleModuleColor>(Source);
		Color->StartColor.Distribution = MakeVector(Color, StartColor);
		Color->StartAlpha.Distribution = MakeFloat(Color, 1.0f);
		Lod->Modules.Append({ Lifetime, Color });
		Source->Emitters.Add(Emitter);
		return Lod;
	}

	UParticleModuleColorScaleOverLife* AddColorScale(UParticleSystem* Source, UParticleLODLevel* Lod, UDistributionVector* Scale)
	{
		UParticleModuleColorScaleOverLife* Module = NewObject<UParticleModuleColorScaleOverLife>(Source);
		Scale->Rename(nullptr, Module);
		Module->ColorScaleOverLife.Distribution = Scale;
		Module->AlphaScaleOverLife.Distribution = MakeFloat(Module, 1.0f);
		Lod->Modules.Add(Module);
		return Module;
	}

	// Colours of each named emitter after NumFrames frames.
	TMap<FName, TArray<FLinearColor>> SimulateColors(UNiagaraSystem* Converted, TConstArrayView<FName> EmitterNames, int32 NumFrames)
	{
		TMap<FName, TArray<FLinearColor>> Colors;
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(Converted);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);
		for (int32 Frame = 0; Frame < NumFrames; ++Frame)
		{
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr && Frame == NumFrames - 1)
			{
				for (FName EmitterName : EmitterNames)
				{
					CapturedCache->ReadColorAttribute(Colors.FindOrAdd(EmitterName), TEXT("Color"), EmitterName);
				}
			}
		}
		PreviewScene.RemoveComponent(Component);
		Component->DestroyComponent();
		return Colors;
	}

	void TestColors(FAutomationTestBase& Test, const TMap<FName, TArray<FLinearColor>>& Colors, FName EmitterName, const FLinearColor& Expected)
	{
		const TArray<FLinearColor>* EmitterColors = Colors.Find(EmitterName);
		Test.TestTrue(FString::Printf(TEXT("%s has its burst"), *EmitterName.ToString()), EmitterColors != nullptr && EmitterColors->Num() == 4);
		if (EmitterColors == nullptr)
		{
			return;
		}
		for (const FLinearColor& Color : *EmitterColors)
		{
			Test.TestTrue(FString::Printf(TEXT("%s colour %s matches Cascade's %s"), *EmitterName.ToString(), *Color.ToString(), *Expected.ToString()), Color.Equals(Expected, 0.001f));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvColorScaleChainTest, "CascadeConvV2.Color.ColorScaleChainAndCoincidentKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvColorScaleChainTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvColorTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	const FVector Orange(1.0, 0.33, 0.0);
	UParticleLODLevel* Chain = AddBurstEmitter(Source, TEXT("Chain"), Orange);
	AddColorScale(Source, Chain, MakeVector(Source, FVector(6.0)));
	UDistributionVectorParticleParameter* Parameter = NewObject<UDistributionVectorParticleParameter>(Source);
	Parameter->ParameterName = TEXT("ColorScale");
	Parameter->ParamModes[0] = DPM_Direct;
	Parameter->ParamModes[1] = DPM_Direct;
	Parameter->ParamModes[2] = DPM_Direct;
	Parameter->Constant = FVector(2.0, 1.0, 1.0);
	AddColorScale(Source, Chain, Parameter);

	// Cascade's curve returns the later of two keys at the same time.
	UParticleLODLevel* Coincident = AddBurstEmitter(Source, TEXT("Coincident"), FVector::OneVector);
	UDistributionVectorConstantCurve* Curve = NewObject<UDistributionVectorConstantCurve>(Source);
	Curve->ConstantCurve.Points.Emplace(0.0f, FVector(2.0));
	Curve->ConstantCurve.Points.Emplace(0.0f, FVector(0.2, 0.046, 0.0));
	AddColorScale(Source, Coincident, Curve);

	// Before a mid-curve step, Cascade still interpolates toward the step's first key.
	UParticleLODLevel* Step = AddBurstEmitter(Source, TEXT("Step"), FVector::OneVector, 1.0f);
	UDistributionVectorConstantCurve* StepCurve = NewObject<UDistributionVectorConstantCurve>(Source);
	StepCurve->ConstantCurve.Points.Emplace(0.0f, FVector(0.0));
	StepCurve->ConstantCurve.Points.Emplace(0.5f, FVector(2.0));
	StepCurve->ConstantCurve.Points.Emplace(0.5f, FVector(4.0));
	StepCurve->ConstantCurve.Points.Emplace(1.0f, FVector(4.0));
	AddColorScale(Source, Step, StepCurve);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_ColorScale"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("Converted"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	Converted->WaitForCompilationComplete(true);

	const FName Names[] = { TEXT("Chain"), TEXT("Coincident"), TEXT("Step") };
	const TMap<FName, TArray<FLinearColor>> Colors = SimulateColors(Converted, Names, 10);
	TestColors(*this, Colors, TEXT("Chain"), FLinearColor(12.0f, 1.98f, 0.0f, 1.0f));
	TestColors(*this, Colors, TEXT("Coincident"), FLinearColor(0.2f, 0.046f, 0.0f, 1.0f));

	// About a third of the way through life, so Cascade's ramp is near 4 * 0.33.
	const TArray<FLinearColor>* StepColors = Colors.Find(TEXT("Step"));
	if (StepColors == nullptr)
	{
		AddError(TEXT("Step has no particles"));
	}
	else if (TestEqual(TEXT("Step burst count"), StepColors->Num(), 4))
	{
		for (const FLinearColor& Color : *StepColors)
		{
			TestTrue(FString::Printf(TEXT("Step colour %f is on the ramp into the step"), Color.R), Color.R > 1.0f && Color.R < 1.6f);
		}
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvColorScaleOnDeathEventTest, "CascadeConvV2.Color.ColorScaleOnDeathEventSpawn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvColorScaleOnDeathEventTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvColorTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleLODLevel* Streaks = AddBurstEmitter(Source, TEXT("Streaks"), FVector::OneVector, 0.1f);
	UParticleModuleEventGenerator* Generator = NewObject<UParticleModuleEventGenerator>(Source);
	FParticleEvent_GenerateInfo& EventInfo = Generator->Events.AddDefaulted_GetRef();
	EventInfo.Type = EPET_Death;
	EventInfo.CustomName = TEXT("Pop");
	Streaks->Modules.Add(Generator);

	UParticleLODLevel* Popped = AddBurstEmitter(Source, TEXT("Popped"), FVector(1.0, 0.33, 0.0));
	Popped->SpawnModule->BurstList.Reset();
	UParticleModuleEventReceiverSpawn* Receiver = NewObject<UParticleModuleEventReceiverSpawn>(Source);
	Receiver->EventName = TEXT("Pop");
	Receiver->EventGeneratorType = EPET_Death;
	Receiver->SpawnCount.Distribution = MakeFloat(Receiver, 1.0f);
	Popped->Modules.Insert(Receiver, 0);
	AddColorScale(Source, Popped, MakeVector(Source, FVector(6.0)));
	UDistributionVectorParticleParameter* Parameter = NewObject<UDistributionVectorParticleParameter>(Source);
	Parameter->ParameterName = TEXT("ColorScale");
	Parameter->ParamModes[0] = DPM_Direct;
	Parameter->ParamModes[1] = DPM_Direct;
	Parameter->ParamModes[2] = DPM_Direct;
	Parameter->Constant = FVector(2.0, 1.0, 1.0);
	AddColorScale(Source, Popped, Parameter);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_ColorScaleEvent"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("Converted"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	Converted->WaitForCompilationComplete(true);

	const FName Names[] = { TEXT("Popped") };
	const TMap<FName, TArray<FLinearColor>> Colors = SimulateColors(Converted, Names, 15);
	TestColors(*this, Colors, TEXT("Popped"), FLinearColor(12.0f, 1.98f, 0.0f, 1.0f));

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvColorGpuStartColorTest, "CascadeConvV2.Color.GpuStartColorIsCompiledConstant",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvColorGpuStartColorTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvColorTestsPrivate;

	// A ranged start color is per particle on CPU, but Cascade's GPU sim draws one at compile time for every particle.
	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	UParticleModuleColor* GpuColor = nullptr;
	for (const TCHAR* Name : { TEXT("CpuRange"), TEXT("GpuRange") })
	{
		UParticleLODLevel* Lod = AddBurstEmitter(Source, Name, FVector::OneVector);
		UParticleModuleColor* Color = CastChecked<UParticleModuleColor>(Lod->Modules.Last());
		UDistributionVectorUniform* Range = NewObject<UDistributionVectorUniform>(Color);
		Range->Min = FVector(0.5, 0.0, 0.0);
		Range->Max = FVector(1.0, 1.0, 0.5);
		Color->StartColor.Distribution = Range;
		if (FCString::Strcmp(Name, TEXT("GpuRange")) == 0)
		{
			Lod->TypeDataModule = NewObject<UParticleModuleTypeDataGpu>(Source);
			GpuColor = Color;
		}
	}

	if (GpuColor == nullptr)
	{
		AddError(TEXT("The GPU emitter has no Color module."));
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_GpuStartColor"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("Converted"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	Converted->WaitForCompilationComplete(true);

	const FName Names[] = { TEXT("CpuRange"), TEXT("GpuRange") };
	const TMap<FName, TArray<FLinearColor>> Colors = SimulateColors(Converted, Names, 5);

	// UParticleModuleColor::CompileModule's draw.
	FRandomStream RandomStream(GetTypeHash(GpuColor->GetName()));
	const FVector CompiledColor = GpuColor->StartColor.GetValue(0.0f, nullptr, 0, &RandomStream);
	const float CompiledAlpha = GpuColor->StartAlpha.GetValue(0.0f, nullptr, &RandomStream);
	TestColors(*this, Colors, TEXT("GpuRange"), FLinearColor(CompiledColor.X, CompiledColor.Y, CompiledColor.Z, CompiledAlpha));

	const TArray<FLinearColor>* CpuColors = Colors.Find(TEXT("CpuRange"));
	TSet<FLinearColor> Distinct;
	if (CpuColors != nullptr)
	{
		Distinct.Append(*CpuColors);
	}
	TestTrue(FString::Printf(TEXT("CPU start colors stay per particle (%d distinct)"), Distinct.Num()), Distinct.Num() > 1);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
