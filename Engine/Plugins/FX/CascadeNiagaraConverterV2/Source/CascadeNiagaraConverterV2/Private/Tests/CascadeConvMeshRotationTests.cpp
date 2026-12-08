// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionVectorConstant.h"
#include "Distributions/DistributionVectorUniform.h"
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
#include "Particles/Rotation/ParticleModuleMeshRotation.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRate.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRateMultiplyLife.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRateOverLife.h"
#include "Particles/RotationRate/ParticleModuleRotationRate.h"
#include "Particles/RotationRate/ParticleModuleRotationRateMultiplyLife.h"
#include "Particles/Spawn/ParticleModuleSpawn.h"
#include "Particles/TypeData/ParticleModuleTypeDataMesh.h"
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace CascadeConvMeshRotationTestsPrivate
{
	UDistributionFloatConstant* MakeConstant(UObject* Outer, float Value)
	{
		UDistributionFloatConstant* Distribution = NewObject<UDistributionFloatConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	UDistributionVectorConstant* MakeVectorConstant(UObject* Outer, const FVector& Value)
	{
		UDistributionVectorConstant* Distribution = NewObject<UDistributionVectorConstant>(Outer);
		Distribution->Constant = Value;
		return Distribution;
	}

	struct FSpinSample
	{
		int32 NumParticles = 0;
		double MaxAngle = 0.0;
	};

	// The largest turn of any Debris particle from where it started, after half a second at 30 frames a second.
	FSpinSample SimulateSpin(UNiagaraSystem* System, bool bMesh)
	{
		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(System);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		FSpinSample Sample;
		for (int32 Frame = 0; Frame < 15; ++Frame)
		{
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (!UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) || CapturedCache == nullptr)
			{
				continue;
			}
			Sample = FSpinSample();
			// With nothing turning them the converted particles may have no orientation attribute at all.
			TArray<FVector> Positions;
			CapturedCache->ReadPositionAttribute(Positions, TEXT("Position"), TEXT("Debris"));
			Sample.NumParticles = Positions.Num();
			if (bMesh)
			{
				TArray<FQuat> Orientations;
				CapturedCache->ReadQuatAttribute(Orientations, TEXT("MeshOrientation"), TEXT("Debris"), false);
				for (const FQuat& Orientation : Orientations)
				{
					Sample.MaxAngle = FMath::Max(Sample.MaxAngle, Orientation.GetNormalized().AngularDistance(FQuat::Identity));
				}
			}
			else
			{
				TArray<float> Rotations;
				CapturedCache->ReadFloatAttribute(Rotations, TEXT("SpriteRotation"), TEXT("Debris"));
				for (const float Rotation : Rotations)
				{
					Sample.MaxAngle = FMath::Max(Sample.MaxAngle, FMath::Abs(FMath::DegreesToRadians(static_cast<double>(Rotation))));
				}
			}
		}
		PreviewScene.RemoveComponent(Component);
		Component->DestroyComponent();
		return Sample;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMeshRotationRateDisabledBaseTest, "CascadeConvV2.Rotation.RotationRateDisabledBase",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMeshRotationRateDisabledBaseTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvMeshRotationTestsPrivate;

	// With the base rate module disabled the rate starts at zero: the over-life rate modules must still compile, an additive
	// over-life rate still spins the mesh through a later multiplier, and a multiplier alone spins nothing.
	struct FCase
	{
		const TCHAR* Name;
		bool bMesh;
		bool bOverLife;
		bool bScaleOverLife;
		bool bExpectSpin;
	};
	const FCase Cases[] = {
		{ TEXT("Mesh scaling over life then multiply"), true, true, true, false },
		{ TEXT("Mesh multiply only"), true, false, false, false },
		{ TEXT("Mesh additive over life then multiply"), true, true, false, true },
		{ TEXT("Sprite multiply only"), false, false, false, false },
	};

	for (const FCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Debris = NewObject<UParticleSpriteEmitter>(Source);
		Debris->SetEmitterName(TEXT("Debris"));
		Debris->CreateLODLevel(0);
		UParticleLODLevel* Lod = Debris->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 30.0f);

		if (Case.bMesh)
		{
			Lod->TypeDataModule = NewObject<UParticleModuleTypeDataMesh>(Source);
			UParticleModuleMeshRotationRate* RotationRate = NewObject<UParticleModuleMeshRotationRate>(Source);
			RotationRate->StartRotationRate.Distribution = MakeVectorConstant(RotationRate, FVector(1.0, 0.0, 0.0));
			RotationRate->bEnabled = false;
			Lod->Modules.Add(RotationRate);
			if (Case.bOverLife)
			{
				UParticleModuleMeshRotationRateOverLife* OverLife = NewObject<UParticleModuleMeshRotationRateOverLife>(Source);
				OverLife->RotRate.Distribution = MakeVectorConstant(OverLife, FVector(2.0, 2.0, 2.0));
				OverLife->bScaleRotRate = Case.bScaleOverLife;
				Lod->Modules.Add(OverLife);
			}
			UParticleModuleMeshRotationRateMultiplyLife* MultiplyLife = NewObject<UParticleModuleMeshRotationRateMultiplyLife>(Source);
			MultiplyLife->LifeMultiplier.Distribution = MakeVectorConstant(MultiplyLife, FVector(0.5, 0.5, 0.5));
			Lod->Modules.Add(MultiplyLife);
		}
		else
		{
			UParticleModuleRotationRate* RotationRate = NewObject<UParticleModuleRotationRate>(Source);
			RotationRate->StartRotationRate.Distribution = MakeConstant(RotationRate, 1.0f);
			RotationRate->bEnabled = false;
			UParticleModuleRotationRateMultiplyLife* MultiplyLife = NewObject<UParticleModuleRotationRateMultiplyLife>(Source);
			MultiplyLife->LifeMultiplier.Distribution = MakeConstant(MultiplyLife, 1.0f);
			Lod->Modules.Append({ RotationRate, MultiplyLife });
		}
		Source->Emitters.Add(Debris);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_RotationRate"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Name), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		TestEqual(FString::Printf(TEXT("%s: one emitter"), Case.Name), Converted->GetEmitterHandles().Num(), 1);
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

		const FSpinSample Spin = SimulateSpin(Converted, Case.bMesh);
		TestTrue(FString::Printf(TEXT("%s: Debris simulated (%d)"), Case.Name, Spin.NumParticles), Spin.NumParticles > 5);
		if (Case.bExpectSpin)
		{
			TestTrue(FString::Printf(TEXT("%s: the mesh spins (%.3f rad)"), Case.Name, Spin.MaxAngle), Spin.MaxAngle > 0.005);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("%s: nothing spins (%.5f rad)"), Case.Name, Spin.MaxAngle), Spin.MaxAngle < 0.0001);
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMeshRotationCameraFacingTest, "CascadeConvV2.Rotation.MeshRotationIgnoredWhenCameraFacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMeshRotationCameraFacingTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvMeshRotationTestsPrivate;

	// Cascade draws a camera-facing mesh from its facing alone, so a start rotation must not tip it out of the camera plane;
	// without camera facing the same start rotation still applies.
	for (const bool bCameraFacing : { true, false })
	{
		const TCHAR* CaseName = bCameraFacing ? TEXT("Camera facing") : TEXT("Not camera facing");
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Debris = NewObject<UParticleSpriteEmitter>(Source);
		Debris->SetEmitterName(TEXT("Debris"));
		Debris->CreateLODLevel(0);
		UParticleLODLevel* Lod = Debris->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 30.0f);
		UParticleModuleTypeDataMesh* MeshTypeData = NewObject<UParticleModuleTypeDataMesh>(Source);
		MeshTypeData->bCameraFacing = bCameraFacing;
		MeshTypeData->CameraFacingOption = XAxisFacing_ZUp;
		Lod->TypeDataModule = MeshTypeData;

		// A quarter turn of pitch, which would turn the mesh's camera-facing X axis straight up.
		UParticleModuleMeshRotation* MeshRotation = NewObject<UParticleModuleMeshRotation>(Source);
		MeshRotation->StartRotation.Distribution = MakeVectorConstant(MeshRotation, FVector(0.0, 0.25, 0.0));
		Lod->Modules.Add(MeshRotation);
		Source->Emitters.Add(Debris);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_MeshFacing"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), CaseName), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			return false;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		bool bReportedSkip = false;
		for (const FCascadeConvEmitterReport& EmitterReport : Report.Emitters)
		{
			for (const FCascadeConvMessage& Message : EmitterReport.Messages)
			{
				bReportedSkip |= Message.Message.Contains(TEXT("ignores mesh rotation"));
			}
		}
		TestEqual(FString::Printf(TEXT("%s: skip reported"), CaseName), bReportedSkip, bCameraFacing);

		const FSpinSample Turn = SimulateSpin(Converted, true);
		TestTrue(FString::Printf(TEXT("%s: Debris simulated (%d)"), CaseName, Turn.NumParticles), Turn.NumParticles > 5);
		if (bCameraFacing)
		{
			TestTrue(FString::Printf(TEXT("%s: the mesh keeps no start rotation (%.3f rad)"), CaseName, Turn.MaxAngle), Turn.MaxAngle < 0.0001);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("%s: the start rotation applies (%.3f rad)"), CaseName, Turn.MaxAngle), Turn.MaxAngle > 1.0);
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMeshRotationInheritParentTest, "CascadeConvV2.Rotation.MeshRotationInheritParentRoll",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMeshRotationInheritParentTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvMeshRotationTestsPrivate;

	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	UParticleSpriteEmitter* Streak = NewObject<UParticleSpriteEmitter>(Source);
	Streak->SetEmitterName(TEXT("Streak"));
	Streak->CreateLODLevel(0);
	UParticleLODLevel* Lod = Streak->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 30.0f);
	Lod->TypeDataModule = NewObject<UParticleModuleTypeDataMesh>(Source);

	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
	// A random roll about the mesh's X axis on top of the owner's rotation, as a muzzle streak has.
	UParticleModuleMeshRotation* MeshRotation = NewObject<UParticleModuleMeshRotation>(Source);
	UDistributionVectorUniform* Roll = NewObject<UDistributionVectorUniform>(MeshRotation);
	Roll->Min = FVector::ZeroVector;
	Roll->Max = FVector(1.0, 0.0, 0.0);
	MeshRotation->StartRotation.Distribution = Roll;
	MeshRotation->bInheritParent = true;
	Lod->Modules.Append({ Lifetime, MeshRotation });
	Source->Emitters.Add(Streak);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_MeshRotation"), &Report, FCascadeConvOptions());
	if (!TestNotNull(TEXT("System created"), Converted))
	{
		CascadeConvMaterialTests::CleanupAssets(Folder);
		return false;
	}
	Converted->RequestCompile(false);
	Converted->WaitForCompilationComplete(true);

	const FRotator OwnerRotation(30.0, 90.0, 0.0);
	FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
	UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
	Component->SetAllowScalability(false);
	Component->SetAsset(Converted);
	Component->SetForceSolo(true);
	PreviewScene.AddComponent(Component, FTransform(OwnerRotation));
	Component->Activate(true);
	Component->SetComponentTickEnabled(false);

	TArray<FQuat> Orientations;
	for (int32 Frame = 0; Frame < 15; ++Frame)
	{
		Orientations.Reset();
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
		{
			CapturedCache->ReadQuatAttribute(Orientations, TEXT("MeshOrientation"), TEXT("Streak"), false);
		}
	}
	PreviewScene.RemoveComponent(Component);
	Component->DestroyComponent();

	// Cascade adds the owner's euler angles to the roll, so the roll never moves the mesh's X axis off the owner's.
	const FVector OwnerForward = OwnerRotation.Quaternion().GetAxisX();
	TestTrue(FString::Printf(TEXT("Streak has particles (%d)"), Orientations.Num()), Orientations.Num() > 5);
	const FVector OwnerUp = OwnerRotation.Quaternion().GetAxisZ();
	int32 NumRolled = 0;
	for (const FQuat& Orientation : Orientations)
	{
		const FVector Forward = Orientation.GetAxisX();
		TestTrue(FString::Printf(TEXT("Streak X axis %s follows the owner's %s"), *Forward.ToString(), *OwnerForward.ToString()), Forward.Equals(OwnerForward, 0.001));
		NumRolled += Orientation.GetAxisZ().Equals(OwnerUp, 0.1) ? 0 : 1;
	}
	// The random roll turns the other axes about X, so most particles' Z axes leave the owner's.
	TestTrue(FString::Printf(TEXT("The start roll is applied (%d of %d rolled)"), NumRolled, Orientations.Num()), NumRolled * 2 > Orientations.Num());

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

#endif
