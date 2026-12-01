// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CascadeToNiagaraConverterV2.h"
#include "Tests/CascadeConvMaterialTestUtils.h"
#include "Tools/CascadeConvConversionReport.h"

#include "Distributions/DistributionFloatConstant.h"
#include "Distributions/DistributionVectorUniform.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraSimCache.h"
#include "NiagaraSimCacheFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Particles/Lifetime/ParticleModuleLifetime.h"
#include "Particles/ParticleLODLevel.h"
#include "Particles/ParticleSpriteEmitter.h"
#include "Particles/ParticleSystem.h"
#include "Particles/Rotation/ParticleModuleMeshRotation.h"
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
