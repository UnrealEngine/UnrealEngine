// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionFloatParticleParameter.h"
#include "Distributions/DistributionVectorParticleParameter.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraSystemInstanceController.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/Location/ParticleModuleLocation.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvParameterTestsPrivate
{
	struct FParameterOverrides
	{
		const FVector* Location = nullptr;
		const FVector* LocationLow = nullptr;
		const float* Life = nullptr;
		const float* LifeLow = nullptr;
		bool bUseRange = false;
	};

	FBox SimulateBounds(UNiagaraSystem* System, const FParameterOverrides& Overrides, int32* OutNumParticles = nullptr)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		if (Overrides.Location != nullptr)
		{
			Component->SetVariableVec3(TEXT("Location"), *Overrides.Location);
		}
		if (Overrides.LocationLow != nullptr)
		{
			Component->SetVariableVec3(TEXT("Location_Low"), *Overrides.LocationLow);
		}
		if (Overrides.Life != nullptr)
		{
			Component->SetVariableFloat(TEXT("Life"), *Overrides.Life);
		}
		if (Overrides.LifeLow != nullptr)
		{
			Component->SetVariableFloat(TEXT("Life_Low"), *Overrides.LifeLow);
		}
		if (Overrides.bUseRange)
		{
			Component->SetVariableBool(TEXT("Location_UseRange"), true);
			Component->SetVariableBool(TEXT("Life_UseRange"), true);
		}
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);
		Component->AdvanceSimulation(30, 1.0f / 30.0f);

		FBox Bounds(ForceInit);
		int32 NumParticles = 0;
		FNiagaraSystemInstanceControllerPtr Controller = Component->GetSystemInstanceController();
		if (FNiagaraSystemInstance* Instance = Controller.IsValid() ? Controller->GetSystemInstance_Unsafe() : nullptr)
		{
			for (const FNiagaraEmitterInstanceRef& EmitterInstance : Instance->GetEmitters())
			{
				NumParticles += EmitterInstance->GetNumParticles();
				if (EmitterInstance->GetNumParticles() > 0)
				{
					Bounds += EmitterInstance->GetBounds();
				}
			}
		}
		if (OutNumParticles != nullptr)
		{
			*OutNumParticles = NumParticles;
		}
		Component->DestroyComponent();
		return Bounds;
	}

	bool HasUserParameter(const UNiagaraSystem* System, const FNiagaraTypeDefinition& Type, const TCHAR* Name)
	{
		return System->GetExposedParameters().FindParameterOffset(FNiagaraVariable(Type, Name)) != nullptr;
	}

	bool HasEmitterMessage(const FCascadeConvConversionReport& Report, const FString& Text, ENiagaraMessageSeverity Severity)
	{
		for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : EmitterReport.Messages)
			{
				if (Message.Message.Contains(Text) && Message.MessageSeverity == Severity)
				{
					return true;
				}
			}
		}
		return false;
	}

	// Emitter bounds are padded to at least 1 unit per side.
	bool IsPoint(const FBox& Bounds, const FVector& Point)
	{
		return Bounds.IsValid && Bounds.GetCenter().Equals(Point, 1.0) && Bounds.GetExtent().GetMax() < 2.0;
	}

	bool IsSpread(const FBox& Bounds, const FVector& Low, const FVector& High)
	{
		return Bounds.IsValid && Bounds.GetExtent().GetMin() > 50.0 && Bounds.Max.GetMax() <= High.GetMax() + 1.0 && Bounds.Min.GetMin() >= Low.GetMin() - 1.0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvRandomInstanceParameterTest, "CascadeConvV2.Parameters.RandomInstanceParameter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvRandomInstanceParameterTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvParameterTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
	Emitter->SetEmitterName(TEXT("Sparkles"));
	Emitter->CreateLODLevel(0);
	UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
	UDistributionFloatConstant* Rate = NewObject<UDistributionFloatConstant>(Lod->SpawnModule);
	Rate->Constant = 100.0f;
	Lod->SpawnModule->Rate.Distribution = Rate;

	UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
	UDistributionFloatParticleParameter* Lifetime = NewObject<UDistributionFloatParticleParameter>(LifetimeModule);
	Lifetime->ParameterName = TEXT("Life");
	Lifetime->Constant = 5.0f;
	Lifetime->ParamMode = DPM_Direct;
	LifetimeModule->Lifetime.Distribution = Lifetime;
	Lod->Modules.Add(LifetimeModule);

	UParticleModuleLocation* LocationModule = NewObject<UParticleModuleLocation>(Source);
	UDistributionVectorParticleParameter* Location = NewObject<UDistributionVectorParticleParameter>(LocationModule);
	Location->ParameterName = TEXT("Location");
	Location->Constant = FVector::ZeroVector;
	Location->ParamModes[0] = DPM_Direct;
	Location->ParamModes[1] = DPM_Direct;
	Location->ParamModes[2] = DPM_Direct;
	LocationModule->StartLocation.Distribution = Location;
	Lod->Modules.Add(LocationModule);
	Source->Emitters.Add(Emitter);

	const FVector High(100.0, 100.0, 100.0);
	const FVector Low(-100.0, -100.0, -100.0);
	const ECascadeConvRandomParameterMode Modes[] = { ECascadeConvRandomParameterMode::IgnoreAndWarn, ECascadeConvRandomParameterMode::LowWithMarkerValue, ECascadeConvRandomParameterMode::LowWithBoolGate };
	const TCHAR* ModeNames[] = { TEXT("IgnoreAndWarn"), TEXT("LowWithMarkerValue"), TEXT("LowWithBoolGate") };
	for (int32 ModeIndex = 0; ModeIndex < UE_ARRAY_COUNT(Modes); ++ModeIndex)
	{
		const ECascadeConvRandomParameterMode Mode = Modes[ModeIndex];
		const FString Prefix = ModeNames[ModeIndex];

		FCascadeConvOptions Options;
		Options.RandomParameterMode = Mode;
		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, FString::Printf(TEXT("_%s"), *Prefix), &Report, Options);
		if (!TestNotNull(*FString::Printf(TEXT("%s: system created"), *Prefix), Converted))
		{
			continue;
		}

		const bool bHasLow = Mode != ECascadeConvRandomParameterMode::IgnoreAndWarn;
		const bool bHasGate = Mode == ECascadeConvRandomParameterMode::LowWithBoolGate;
		TestEqual(*FString::Printf(TEXT("%s: User.Location_Low exposed"), *Prefix), HasUserParameter(Converted, FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.Location_Low")), bHasLow);
		TestEqual(*FString::Printf(TEXT("%s: User.Life_Low exposed"), *Prefix), HasUserParameter(Converted, FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Life_Low")), bHasLow);
		TestEqual(*FString::Printf(TEXT("%s: User.Location_UseRange exposed"), *Prefix), HasUserParameter(Converted, FNiagaraTypeDefinition::GetBoolDef(), TEXT("User.Location_UseRange")), bHasGate);
		TestTrue(*FString::Printf(TEXT("%s: emitter message names the parameters"), *Prefix), HasEmitterMessage(Report, bHasLow ? TEXT("User.Location also read") : TEXT("User.Location only read"), bHasLow ? ENiagaraMessageSeverity::Info : ENiagaraMessageSeverity::Warning));

		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);
		for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
		{
			TArray<UNiagaraScript*> Scripts;
			if (const FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData())
			{
				Data->GetScripts(Scripts, false);
			}
			for (const UNiagaraScript* Script : Scripts)
			{
				TestTrue(*FString::Printf(TEXT("%s: script %s compiles"), *Prefix, *Script->GetName()), Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);
			}
		}

		const FBox DefaultBounds = SimulateBounds(Converted, FParameterOverrides());
		TestTrue(*FString::Printf(TEXT("%s: no override spawns at the default (bounds %s)"), *Prefix, *DefaultBounds.ToString()), IsPoint(DefaultBounds, FVector::ZeroVector));

		FParameterOverrides Plain;
		Plain.Location = &High;
		const FBox PlainBounds = SimulateBounds(Converted, Plain);
		TestTrue(*FString::Printf(TEXT("%s: plain Vector spawns at the value (bounds %s)"), *Prefix, *PlainBounds.ToString()), IsPoint(PlainBounds, High));

		FParameterOverrides Rand;
		Rand.Location = &High;
		Rand.LocationLow = &Low;
		Rand.bUseRange = bHasGate;
		const FBox RandBounds = SimulateBounds(Converted, Rand);
		if (bHasLow)
		{
			TestTrue(*FString::Printf(TEXT("%s: Vector Rand spreads between Low and High (bounds %s)"), *Prefix, *RandBounds.ToString()), IsSpread(RandBounds, Low, High));
		}
		else
		{
			TestTrue(*FString::Printf(TEXT("%s: Vector Rand uses the upper bound (bounds %s)"), *Prefix, *RandBounds.ToString()), IsPoint(RandBounds, High));
		}

		// 100 particles/s over 1s: live count tracks the lifetime (about 100 for the 5s default, 50 for 0.5s, 30 for a 0.1-0.5s range).
		int32 DefaultCount = 0;
		SimulateBounds(Converted, FParameterOverrides(), &DefaultCount);
		TestTrue(*FString::Printf(TEXT("%s: unset Life keeps the default lifetime (%d particles)"), *Prefix, DefaultCount), DefaultCount >= 90);

		const float LifeHigh = 0.5f;
		const float LifeLow = 0.1f;
		FParameterOverrides PlainLife;
		PlainLife.Life = &LifeHigh;
		int32 PlainCount = 0;
		SimulateBounds(Converted, PlainLife, &PlainCount);
		TestTrue(*FString::Printf(TEXT("%s: plain Scalar Life is constant (%d particles)"), *Prefix, PlainCount), PlainCount >= 44 && PlainCount <= 56);

		FParameterOverrides RandLife;
		RandLife.Life = &LifeHigh;
		RandLife.LifeLow = &LifeLow;
		RandLife.bUseRange = bHasGate;
		int32 RandCount = 0;
		SimulateBounds(Converted, RandLife, &RandCount);
		if (bHasLow)
		{
			TestTrue(*FString::Printf(TEXT("%s: Scalar Rand Life picks between Low and High (%d particles)"), *Prefix, RandCount), RandCount >= 18 && RandCount <= 42);
		}
		else
		{
			TestTrue(*FString::Printf(TEXT("%s: Scalar Rand Life uses the upper bound (%d particles)"), *Prefix, RandCount), RandCount >= 44 && RandCount <= 56);
		}

		if (bHasGate)
		{
			FParameterOverrides LowWithoutGate;
			LowWithoutGate.Location = &High;
			LowWithoutGate.LocationLow = &Low;
			const FBox UngatedBounds = SimulateBounds(Converted, LowWithoutGate);
			TestTrue(*FString::Printf(TEXT("%s: _Low without _UseRange is ignored (bounds %s)"), *Prefix, *UngatedBounds.ToString()), IsPoint(UngatedBounds, High));
		}
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvFloatAndVectorParameterTest, "CascadeConvV2.Parameters.FloatAndVectorShareName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvFloatAndVectorParameterTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvParameterTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
	Emitter->SetEmitterName(TEXT("Spray"));
	Emitter->CreateLODLevel(0);
	UParticleLODLevel* Lod = Emitter->GetLODLevel(0);

	// Cascade reads "Amount" as a float for the spawn rate and, separately, as a vector for the location.
	UParticleModuleLocation* LocationModule = NewObject<UParticleModuleLocation>(Source);
	UDistributionVectorParticleParameter* Location = NewObject<UDistributionVectorParticleParameter>(LocationModule);
	Location->ParameterName = TEXT("Amount");
	Location->Constant = FVector::ZeroVector;
	Location->ParamModes[0] = DPM_Direct;
	Location->ParamModes[1] = DPM_Direct;
	Location->ParamModes[2] = DPM_Direct;
	LocationModule->StartLocation.Distribution = Location;
	Lod->Modules.Add(LocationModule);

	UDistributionFloatParticleParameter* Rate = NewObject<UDistributionFloatParticleParameter>(Lod->SpawnModule);
	Rate->ParameterName = TEXT("Amount");
	Rate->Constant = 50.0f;
	Rate->ParamMode = DPM_Direct;
	Lod->SpawnModule->Rate.Distribution = Rate;

	UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
	UDistributionFloatConstant* Lifetime = NewObject<UDistributionFloatConstant>(LifetimeModule);
	Lifetime->Constant = 5.0f;
	LifetimeModule->Lifetime.Distribution = Lifetime;
	Lod->Modules.Add(LifetimeModule);
	Source->Emitters.Add(Emitter);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_SharedName"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);

	TestTrue(TEXT("The float parameter keeps its name"), HasUserParameter(Converted, FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Amount")));
	TestTrue(TEXT("The vector parameter has its own name"), HasUserParameter(Converted, FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.Amount_Vector")));

	// The unset float falls back to its constant, 50 per second, for one second.
	int32 NumParticles = 0;
	SimulateBounds(Converted, FParameterOverrides(), &NumParticles);
	TestTrue(FString::Printf(TEXT("The spawn rate reads the float parameter (%d particles)"), NumParticles), NumParticles >= 45 && NumParticles <= 55);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvUnsetParameterFallbackTest, "CascadeConvV2.Parameters.UnsetParameterUsesEachFallback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvUnsetParameterFallbackTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvParameterTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

	// Two emitters read "Life" for their spawn rate; while it is unset each falls back to its own Constant.
	const float Fallbacks[] = { 20.0f, 60.0f };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Fallbacks); ++Index)
	{
		UParticleSpriteEmitter* Emitter = NewObject<UParticleSpriteEmitter>(Source);
		Emitter->SetEmitterName(*FString::Printf(TEXT("Spray%d"), Index));
		Emitter->CreateLODLevel(0);
		UParticleLODLevel* Lod = Emitter->GetLODLevel(0);
		UDistributionFloatParticleParameter* Rate = NewObject<UDistributionFloatParticleParameter>(Lod->SpawnModule);
		Rate->ParameterName = TEXT("Life");
		Rate->Constant = Fallbacks[Index];
		Rate->ParamMode = DPM_Direct;
		Lod->SpawnModule->Rate.Distribution = Rate;

		UParticleModuleLifetime* LifetimeModule = NewObject<UParticleModuleLifetime>(Source);
		UDistributionFloatConstant* Lifetime = NewObject<UDistributionFloatConstant>(LifetimeModule);
		Lifetime->Constant = 5.0f;
		LifetimeModule->Lifetime.Distribution = Lifetime;
		Lod->Modules.Add(LifetimeModule);
		Source->Emitters.Add(Emitter);
	}

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_Fallbacks"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);

	// One second at 20 + 60 per second; a single shared default would give 40 or 120.
	int32 UnsetCount = 0;
	SimulateBounds(Converted, FParameterOverrides(), &UnsetCount);
	TestTrue(FString::Printf(TEXT("Unset, each emitter spawns at its own fallback (%d particles)"), UnsetCount), UnsetCount >= 72 && UnsetCount <= 88);

	const float Rate = 10.0f;
	FParameterOverrides SetRate;
	SetRate.Life = &Rate;
	int32 SetCount = 0;
	SimulateBounds(Converted, SetRate, &SetCount);
	TestTrue(FString::Printf(TEXT("Set, both emitters read the parameter (%d particles)"), SetCount), SetCount >= 16 && SetCount <= 24);

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
