// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraScript.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleModuleRequired.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Rotation/ParticleModuleMeshRotation.h"
#include "Particles/Rotation/ParticleModuleRotation.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRate.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRateMultiplyLife.h"
#include "Particles/RotationRate/ParticleModuleMeshRotationRateOverLife.h"
#include "Particles/RotationRate/ParticleModuleRotationRate.h"
#include "Particles/RotationRate/ParticleModuleRotationRateMultiplyLife.h"
#include "Particles/Size/ParticleModuleSize.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMeshRotationRateEulerTest, "CascadeConvV2.Rotation.MeshRotationRateAddsToStartEuler",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMeshRotationRateEulerTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvMeshRotationTestsPrivate;

	// Cascade adds the rate to the start rotation's euler angles: a yawed start with a roll rate rolls about the mesh's own X axis.
	const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
	UParticleSpriteEmitter* Shield = NewObject<UParticleSpriteEmitter>(Source);
	Shield->SetEmitterName(TEXT("Shield"));
	Shield->CreateLODLevel(0);
	UParticleLODLevel* Lod = Shield->GetLODLevel(0);
	Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 30.0f);
	Lod->TypeDataModule = NewObject<UParticleModuleTypeDataMesh>(Source);
	UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
	Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
	UParticleModuleMeshRotation* MeshRotation = NewObject<UParticleModuleMeshRotation>(Source);
	MeshRotation->StartRotation.Distribution = MakeVectorConstant(MeshRotation, FVector(0.0, 0.0, -0.25));
	UParticleModuleMeshRotationRate* MeshRotationRate = NewObject<UParticleModuleMeshRotationRate>(Source);
	MeshRotationRate->StartRotationRate.Distribution = MakeVectorConstant(MeshRotationRate, FVector(0.25, 0.0, 0.0));
	Lod->Modules.Append({ Lifetime, MeshRotation, MeshRotationRate });
	Source->Emitters.Add(Shield);

	FCascadeConvConversionReport Report;
	UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_MeshRotationRate"), &Report, FCascadeConvOptions());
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

	TArray<FQuat> Orientations;
	TArray<float> Ages;
	for (int32 Frame = 0; Frame < 45; ++Frame)
	{
		UNiagaraSimCache* CapturedCache = nullptr;
		UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
		const bool bCaptured = UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f);
		if (!bCaptured || CapturedCache == nullptr)
		{
			AddError(FString::Printf(TEXT("Shield frame %d was not captured"), Frame));
			Orientations.Reset();
			break;
		}
		CapturedCache->ReadQuatAttribute(Orientations, TEXT("MeshOrientation"), TEXT("Shield"), false);
		CapturedCache->ReadFloatAttribute(Ages, TEXT("Age"), TEXT("Shield"));
	}
	PreviewScene.RemoveComponent(Component);
	Component->DestroyComponent();

	if (TestTrue(FString::Printf(TEXT("Shield particles carry an orientation and an age (%d, %d)"), Orientations.Num(), Ages.Num()), Orientations.Num() > 5 && Orientations.Num() == Ages.Num()))
	{
		int32 NumRolled = 0;
		for (int32 Index = 0; Index < Orientations.Num(); ++Index)
		{
			const FVector Forward = Orientations[Index].GetAxisX();
			TestTrue(FString::Printf(TEXT("Shield X axis %s stays along the start yaw (0,-1,0) at age %g"), *Forward.ToString(), Ages[Index]), Forward.Equals(FVector(0.0, -1.0, 0.0), 0.01));
			const FQuat Expected = FRotator::MakeFromEuler(FVector(0.25 * 360.0 * Ages[Index], 0.0, -90.0)).Quaternion();
			const double Error = Orientations[Index].GetNormalized().AngularDistance(Expected);
			// A frame of roll at 90 degrees a second, for the age's spawn-frame offset.
			TestTrue(FString::Printf(TEXT("Shield orientation is the start euler plus the rate at age %g (%g degrees off)"), Ages[Index], FMath::RadiansToDegrees(Error)), FMath::RadiansToDegrees(Error) < 3.5);
			NumRolled += Ages[Index] > 0.5f ? 1 : 0;
		}
		TestTrue(FString::Printf(TEXT("Some particles have rolled a long way (%d)"), NumRolled), NumRolled > 0);
	}

	CascadeConvMaterialTests::CleanupAssets(Folder);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMeshPreRotationScaleTest, "CascadeConvV2.Rotation.MeshPreRotationBeforeScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMeshPreRotationScaleTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvMeshRotationTestsPrivate;

	// Cascade draws a mesh vertex at vertex * PreRotation * Scale; Niagara at vertex * Scale * Orientation.
	const FVector Size(2.0, 3.0, 5.0);
	const FVector PreRotations[] = { FVector(90.0, 0.0, 0.0), FVector(0.0, 90.0, -90.0), FVector(180.0, 90.0, 0.0) };
	for (const FVector& PreRotation : PreRotations)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Debris = NewObject<UParticleSpriteEmitter>(Source);
		Debris->SetEmitterName(TEXT("Debris"));
		Debris->CreateLODLevel(0);
		UParticleLODLevel* Lod = Debris->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 30.0f);
		UParticleModuleTypeDataMesh* MeshTypeData = NewObject<UParticleModuleTypeDataMesh>(Source);
		MeshTypeData->RollPitchYawRange.Distribution = MakeVectorConstant(MeshTypeData, PreRotation);
		Lod->TypeDataModule = MeshTypeData;
		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
		UParticleModuleSize* SizeModule = NewObject<UParticleModuleSize>(Source);
		SizeModule->StartSize.Distribution = MakeVectorConstant(SizeModule, Size);
		Lod->Modules.Append({ Lifetime, SizeModule });
		Source->Emitters.Add(Debris);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_PreRotation"), &Report, FCascadeConvOptions());
		if (!TestNotNull(TEXT("System created"), Converted))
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

		TArray<FQuat> Orientations;
		TArray<FVector> Scales;
		for (int32 Frame = 0; Frame < 10; ++Frame)
		{
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			const bool bCaptured = UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f);
			if (!bCaptured || CapturedCache == nullptr)
			{
				AddError(FString::Printf(TEXT("%s: frame %d was not captured"), *PreRotation.ToString(), Frame));
				Orientations.Reset();
				break;
			}
			CapturedCache->ReadQuatAttribute(Orientations, TEXT("MeshOrientation"), TEXT("Debris"), false);
			CapturedCache->ReadVectorAttribute(Scales, TEXT("CascadeDrawnScale"), TEXT("Debris"));
		}

		int32 NumMeshRenderers = 0;
		for (const UNiagaraRendererProperties* Renderer : Converted->GetEmitterHandle(0).GetEmitterData()->GetRenderers())
		{
			if (const UNiagaraMeshRendererProperties* MeshRenderer = Cast<UNiagaraMeshRendererProperties>(Renderer))
			{
				TestEqual(FString::Printf(TEXT("%s: the mesh renderer draws the swizzled scale"), *PreRotation.ToString()), MeshRenderer->ScaleBinding.GetParamMapBindableVariable().GetName().ToString(), FString(TEXT("Particles.CascadeDrawnScale")));
				++NumMeshRenderers;
			}
		}
		TestEqual(FString::Printf(TEXT("%s: one mesh renderer"), *PreRotation.ToString()), NumMeshRenderers, 1);
		PreviewScene.RemoveComponent(Component);
		Component->DestroyComponent();

		const FMatrix CascadePreRotation = FRotationMatrix(FRotator::MakeFromEuler(PreRotation));
		const bool bHasParticles = TestTrue(FString::Printf(TEXT("%s: particles carry an orientation and a drawn scale (%d, %d)"), *PreRotation.ToString(), Orientations.Num(), Scales.Num()), Orientations.Num() > 0 && Orientations.Num() == Scales.Num());
		for (int32 Index = 0; bHasParticles && Index < Orientations.Num(); ++Index)
		{
			for (const FVector& Vertex : { FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector })
			{
				const FVector CascadeDrawn = CascadePreRotation.TransformVector(Vertex) * Size;
				const FVector NiagaraDrawn = Orientations[Index].RotateVector(Vertex * Scales[Index]);
				TestTrue(FString::Printf(TEXT("%s: mesh axis %s draws at %s as in Cascade (%s)"), *PreRotation.ToString(), *Vertex.ToString(), *NiagaraDrawn.ToString(), *CascadeDrawn.ToString()), NiagaraDrawn.Equals(CascadeDrawn, 0.01));
			}
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCascadeConvMeshLockedAxisTest, "CascadeConvV2.Rotation.MeshLockedAxisSpinsWithSpriteRotation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCascadeConvMeshLockedAxisTest::RunTest(const FString& Parameters)
{
	using namespace CascadeConvMeshRotationTestsPrivate;

	// Cascade draws an axis-locked mesh with FQuat(LockedAxis, Rotation) * FindBetweenNormals(X, LockedAxis), after the pre-rotation.
	struct FLockedCase
	{
		const TCHAR* Name;
		EParticleAxisLock Lock;
		FVector LockedAxis;
		FVector PreRotation;
		bool bSpin;
	};
	const FLockedCase Cases[] = {
		{ TEXT("Spin"), EPAL_Z, FVector(0.0, 0.0, 1.0), FVector::ZeroVector, true },
		{ TEXT("Tilted"), EPAL_NEGATIVE_Y, FVector(0.0, -1.0, 0.0), FVector(90.0, 0.0, 0.0), false },
	};
	for (const FLockedCase& Case : Cases)
	{
		const FString Folder = TEXT("/Game/__CascadeConvMaterialTests/") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		UParticleSystem* Source = NewObject<UParticleSystem>(CreatePackage(*(Folder / TEXT("Source"))), TEXT("Source"), RF_Public | RF_Standalone);
		UParticleSpriteEmitter* Bubble = NewObject<UParticleSpriteEmitter>(Source);
		Bubble->SetEmitterName(TEXT("Bubble"));
		Bubble->CreateLODLevel(0);
		UParticleLODLevel* Lod = Bubble->GetLODLevel(0);
		Lod->SpawnModule->Rate.Distribution = MakeConstant(Lod->SpawnModule, 30.0f);
		// The locked axis wins over velocity alignment.
		Lod->RequiredModule->ScreenAlignment = PSA_Velocity;
		UParticleModuleTypeDataMesh* MeshTypeData = NewObject<UParticleModuleTypeDataMesh>(Source);
		MeshTypeData->AxisLockOption = Case.Lock;
		if (!Case.PreRotation.IsZero())
		{
			MeshTypeData->RollPitchYawRange.Distribution = MakeVectorConstant(MeshTypeData, Case.PreRotation);
		}
		Lod->TypeDataModule = MeshTypeData;
		UParticleModuleLifetime* Lifetime = NewObject<UParticleModuleLifetime>(Source);
		Lifetime->Lifetime.Distribution = MakeConstant(Lifetime, 2.0f);
		Lod->Modules.Add(Lifetime);
		if (Case.bSpin)
		{
			UParticleModuleRotation* Rotation = NewObject<UParticleModuleRotation>(Source);
			Rotation->StartRotation.Distribution = MakeConstant(Rotation, 0.125f);
			UParticleModuleRotationRate* RotationRate = NewObject<UParticleModuleRotationRate>(Source);
			RotationRate->StartRotationRate.Distribution = MakeConstant(RotationRate, 0.25f);
			Lod->Modules.Append({ Rotation, RotationRate });
		}
		Source->Emitters.Add(Bubble);

		FCascadeConvConversionReport Report;
		UNiagaraSystem* Converted = FCascadeToNiagaraConverterV2::ConvertSystem(Source, TEXT("_LockedAxis"), &Report, FCascadeConvOptions());
		if (!TestNotNull(FString::Printf(TEXT("%s: system created"), Case.Name), Converted))
		{
			CascadeConvMaterialTests::CleanupAssets(Folder);
			continue;
		}
		Converted->RequestCompile(false);
		Converted->WaitForCompilationComplete(true);

		for (const UNiagaraRendererProperties* Renderer : Converted->GetEmitterHandle(0).GetEmitterData()->GetRenderers())
		{
			if (const UNiagaraMeshRendererProperties* MeshRenderer = Cast<UNiagaraMeshRendererProperties>(Renderer))
			{
				TestTrue(FString::Printf(TEXT("%s: the locked mesh does not face its velocity"), Case.Name), MeshRenderer->FacingMode == ENiagaraMeshFacingMode::Default);
			}
		}

		FPreviewScene PreviewScene(FPreviewScene::ConstructionValues().ForceUseMovementComponentInNonGameWorld(true));
		UNiagaraComponent* Component = NewObject<UNiagaraComponent>();
		Component->SetAllowScalability(false);
		Component->SetAsset(Converted);
		Component->SetForceSolo(true);
		PreviewScene.AddComponent(Component, FTransform::Identity);
		Component->Activate(true);
		Component->SetComponentTickEnabled(false);

		TArray<FQuat> Orientations;
		TArray<float> SpriteRotations;
		for (int32 Frame = 0; Frame < 15; ++Frame)
		{
			Orientations.Reset();
			SpriteRotations.Reset();
			UNiagaraSimCache* CapturedCache = nullptr;
			UNiagaraSimCache* SimCache = NewObject<UNiagaraSimCache>(GetTransientPackage());
			if (UNiagaraSimCacheFunctionLibrary::CaptureNiagaraSimCacheImmediate(SimCache, FNiagaraSimCacheCreateParameters(), Component, CapturedCache, true, 1.0f / 30.0f) && CapturedCache != nullptr)
			{
				CapturedCache->ReadQuatAttribute(Orientations, TEXT("MeshOrientation"), TEXT("Bubble"), false);
				if (Case.bSpin)
				{
					CapturedCache->ReadFloatAttribute(SpriteRotations, TEXT("SpriteRotation"), TEXT("Bubble"));
				}
			}
		}
		PreviewScene.RemoveComponent(Component);
		Component->DestroyComponent();

		const bool bSampled = Orientations.Num() > 5 && (!Case.bSpin || SpriteRotations.Num() == Orientations.Num());
		TestTrue(FString::Printf(TEXT("%s: particles carry an orientation (%d, %d rotations)"), Case.Name, Orientations.Num(), SpriteRotations.Num()), bSampled);
		const FQuat PointTo = FQuat::FindBetweenNormals(FVector::XAxisVector, Case.LockedAxis);
		const FQuat PreRotation = FRotator::MakeFromEuler(Case.PreRotation).Quaternion();
		float MinRotation = UE_BIG_NUMBER;
		float MaxRotation = -UE_BIG_NUMBER;
		for (int32 Index = 0; bSampled && Index < Orientations.Num(); ++Index)
		{
			const float SpriteRotation = Case.bSpin ? SpriteRotations[Index] : 0.0f;
			MinRotation = FMath::Min(MinRotation, SpriteRotation);
			MaxRotation = FMath::Max(MaxRotation, SpriteRotation);
			const FQuat Cascade = FQuat(Case.LockedAxis, FMath::DegreesToRadians(SpriteRotation)) * PointTo * PreRotation;
			for (const FVector& Axis : { FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector })
			{
				const FVector NiagaraDrawn = Orientations[Index].RotateVector(Axis);
				const FVector CascadeDrawn = Cascade.RotateVector(Axis);
				TestTrue(FString::Printf(TEXT("%s: particle %d mesh axis %s draws at %s as in Cascade (%s)"), Case.Name, Index, *Axis.ToString(), *NiagaraDrawn.ToString(), *CascadeDrawn.ToString()), NiagaraDrawn.Equals(CascadeDrawn, 0.01));
			}
		}
		if (Case.bSpin)
		{
			TestTrue(FString::Printf(TEXT("%s: the rotation rate spins the particles (%f to %f degrees)"), Case.Name, MinRotation, MaxRotation), MaxRotation - MinRotation > 10.0f);
		}

		CascadeConvMaterialTests::CleanupAssets(Folder);
	}
	return true;
}

#endif
