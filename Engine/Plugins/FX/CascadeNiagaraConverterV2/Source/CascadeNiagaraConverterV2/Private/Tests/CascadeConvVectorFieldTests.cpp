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
#include "NiagaraScript.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Particles/VectorField/ParticleModuleVectorFieldLocal.h"
#include "Particles/VectorField/ParticleModuleVectorFieldRotation.h"
#include "Particles/VectorField/ParticleModuleVectorFieldRotationRate.h"
#include "Particles/VectorField/ParticleModuleVectorFieldScale.h"
#include "Particles/VectorField/ParticleModuleVectorFieldScaleOverLife.h"
#include "PreviewScene.h"
#include "UObject/Package.h"
#include "VectorField/VectorFieldStatic.h"

namespace CascadeConvVectorFieldTestsPrivate
{
	UDistributionFloatConstant* MakeConstant(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	// Cascade's GPU update of a particle at rest in a uniform field for a number of frames at 30 a second: velocity lerps toward the
	// field speed by Tightness (EvaluateVectorFields' weighted target), then the field force adds a frame's worth.
	double CascadeFieldSpeed(double FieldSpeed, double Tightness, int32 Frames)
	{
		const double Target = FieldSpeed * Tightness / (Tightness + 0.001);
		double Speed = 0.0;
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Speed = FMath::Lerp(Speed, Target, Tightness) + FieldSpeed / 30.0;
		}
		return Speed;
	}

	// A GPU emitter of particles at rest in a uniform +X field. A VF Rotation starts the field turned and a Rotation Rate turns it.
	// Disabled scale modules would zero the field if they were applied.
	UParticleSystem* MakeVectorFieldSource(const FString& Folder, UVectorField* Field, float TurnsPerSecond, float InitialYawTurns, double FieldScale, float Tightness, bool bDisabledScaleModules)
	{
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);

		UParticleSpriteEmitter* Embers = NewObject<UParticleSpriteEmitter>(Source);
		Embers->SetEmitterName(TEXT("Embers"));
		Embers->CreateLODLevel(0);
		UParticleLODLevel* Lod = Embers->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 30.0f);
		Lod->TypeDataModule = NewObject<UParticleModuleTypeDataGpu>(Source);

		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
		Lod->Modules.Add(Lifetime);

		UParticleModuleVectorFieldLocal* VectorField = NewObject<UParticleModuleVectorFieldLocal>(Source);
		VectorField->VectorField = Field;
		VectorField->Intensity = 100.0f;
		VectorField->Tightness = Tightness;
		VectorField->RelativeScale3D = FVector(FieldScale);
		Lod->Modules.Add(VectorField);

		if (TurnsPerSecond != 0.0f)
		{
			UParticleModuleVectorFieldRotationRate* RotationRate = NewObject<UParticleModuleVectorFieldRotationRate>(Source);
			RotationRate->RotationRate = FVector(0.0, 0.0, TurnsPerSecond);
			Lod->Modules.Add(RotationRate);
		}

		if (InitialYawTurns != 0.0f)
		{
			UParticleModuleVectorFieldRotation* Rotation = NewObject<UParticleModuleVectorFieldRotation>(Source);
			Rotation->MinInitialRotation = FVector(0.0, 0.0, InitialYawTurns);
			Rotation->MaxInitialRotation = Rotation->MinInitialRotation;
			Lod->Modules.Add(Rotation);
		}

		if (bDisabledScaleModules)
		{
			UParticleModuleVectorFieldScale* Scale = NewObject<UParticleModuleVectorFieldScale>(Source);
			Scale->VectorFieldScaleRaw.Distribution = MakeConstant(Scale, 0.0f);
			Scale->bEnabled = false;
			Lod->Modules.Add(Scale);

			UParticleModuleVectorFieldScaleOverLife* ScaleOverLife = NewObject<UParticleModuleVectorFieldScaleOverLife>(Source);
			ScaleOverLife->VectorFieldScaleOverLifeRaw.Distribution = MakeConstant(ScaleOverLife, 0.0f);
			ScaleOverLife->bEnabled = false;
			Lod->Modules.Add(ScaleOverLife);
		}

		Source->Emitters.Add(Embers);
		return Source;
	}

	// Each Embers velocity after a second at 30 frames a second.
	TArray<FVector> SimulateEmbers(UNiagaraSystem* System)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		TArray<FVector> Velocities;
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			Velocities.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadVectorAttribute(Velocities, TEXT("Velocity"), TEXT("Embers"));
			}
		}

		Component->DestroyComponent();
		return Velocities;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvVectorFieldTightnessTest, "CascadeConvV2.VectorField.TightnessFollowsField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvVectorFieldTightnessTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvVectorFieldTestsPrivate;

	UVectorFieldStatic* Field = LoadObject<UVectorFieldStatic>(nullptr, TEXT("/Niagara/VectorFields/Assets/VectorFieldTestX.VectorFieldTestX"));
	if (!TestNotNull(TEXT("Uniform +X test field"), Field))
	{
		return false;
	}
	Field->SetCPUAccessEnabled();
	const double FieldSpeed = 100.0 * Field->Sample(FIntVector::ZeroValue).Size();

	// The field's scale doesn't change its strength; a quarter turn a second turns +X to +Y in a second, and a quarter turn
	// starting rotation turns it to +Y from the start.
	struct FCase
	{
		const TCHAR* Name;
		float TurnsPerSecond;
		float InitialYawTurns;
		double FieldScale;
		float Tightness;
		FVector ExpectedDirection;
		bool bDisabledScaleModules;
	};
	const FCase Cases[] = {
		{ TEXT("Still field"), 0.0f, 0.0f, 100.0, 1.0f, FVector::XAxisVector, false },
		{ TEXT("Small field"), 0.0f, 0.0f, 10.0, 1.0f, FVector::XAxisVector, false },
		{ TEXT("Low tightness"), 0.0f, 0.0f, 100.0, 0.1f, FVector::XAxisVector, false },
		{ TEXT("No tightness"), 0.0f, 0.0f, 100.0, 0.0f, FVector::XAxisVector, false },
		{ TEXT("Rotation Rate"), 0.25f, 0.0f, 100.0, 1.0f, FVector::YAxisVector, false },
		{ TEXT("Initial Rotation"), 0.0f, 0.25f, 100.0, 1.0f, FVector::YAxisVector, false },
		{ TEXT("Disabled scale modules"), 0.0f, 0.0f, 100.0, 1.0f, FVector::XAxisVector, true },
	};

	for (const FCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = MakeVectorFieldSource(Folder, Field, Case.TurnsPerSecond, Case.InitialYawTurns, Case.FieldScale, Case.Tightness, Case.bDisabledScaleModules);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_VectorField"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Name), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}

		for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : EmitterReport.Messages)
			{
				TestFalse(FString::Printf(TEXT("%s: Rotation Rate converts: %s"), Case.Name, *Message.Message), Message.Message.Contains(TEXT("VectorFieldRotationRate")));
			}
		}

		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);
		for (const FNiagaraEmitterHandle& Handle : Converted->GetEmitterHandles())
		{
			TArray<UNiagaraScript*> Scripts;
			Handle.GetEmitterData()->GetScripts(Scripts, false);
			for (const UNiagaraScript* Script : Scripts)
			{
				for (const FNiagaraCompileEvent& Event : Script->GetVMExecutableData().LastCompileEvents)
				{
					AddInfo(FString::Printf(TEXT("%s: %s compile: %s"), Case.Name, *Script->GetName(), *Event.Message));
				}
				TestTrue(FString::Printf(TEXT("%s: %s compiles"), Case.Name, *Script->GetName()), Script->GetLastCompileStatus() != ENiagaraScriptCompileStatus::NCS_Error);
			}
		}

		const TArray<FVector> Velocities = SimulateEmbers(Converted);
		double MaxSpeed = 0.0;
		for (const FVector& Velocity : Velocities)
		{
			MaxSpeed = FMath::Max(MaxSpeed, Velocity.Size());
		}
		// The oldest Embers have been updated for close to the full second.
		const double LowestExpected = CascadeFieldSpeed(FieldSpeed, Case.Tightness, 27);
		const double HighestExpected = CascadeFieldSpeed(FieldSpeed, Case.Tightness, 30);
		AddInfo(FString::Printf(TEXT("%s: %d Embers, fastest %.2f, Cascade %.2f to %.2f"), Case.Name, Velocities.Num(), MaxSpeed, LowestExpected, HighestExpected));
		TestTrue(FString::Printf(TEXT("%s: Embers simulated"), Case.Name), Velocities.Num() > 10 && FieldSpeed > 1.0);
		TestTrue(FString::Printf(TEXT("%s: the fastest Ember (%.2f) is as fast as Cascade's (%.2f to %.2f)"), Case.Name, MaxSpeed, LowestExpected, HighestExpected), MaxSpeed > LowestExpected * 0.95 && MaxSpeed < HighestExpected * 1.05);
		// Only the Ember spawned at the very end of the frame has had no update yet, as on Cascade.
		int32 NumUnmoved = 0;
		for (const FVector& Velocity : Velocities)
		{
			const double Speed = Velocity.Size();
			if (Speed == 0.0 && NumUnmoved++ == 0)
			{
				continue;
			}
			const double Alignment = Speed > UE_KINDA_SMALL_NUMBER ? FVector::DotProduct(Velocity / Speed, Case.ExpectedDirection) : 0.0;
			TestTrue(FString::Printf(TEXT("%s: velocity %s follows the field"), Case.Name, *Velocity.ToString()), Speed > UE_KINDA_SMALL_NUMBER && Speed < HighestExpected * 1.05 && Alignment > 0.98);
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
