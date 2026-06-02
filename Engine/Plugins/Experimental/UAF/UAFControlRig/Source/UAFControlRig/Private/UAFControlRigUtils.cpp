// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFControlRigUtils.h"

#include "AnimationDataSource.h"
#include "Animation/Skeleton.h"
#include "Components/SceneComponent.h"
#include "ControlRig.h"
#include "Engine/SkeletalMesh.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFMeshTransformComponent.h"
#include "RigVMCore/RigVMWorldTransformDataSource.h"

namespace UE::UAF::ControlRig::Utils
{
	static USkeleton* ResolveFallbackOwnerSkeleton(FAnimNextModuleInstance* ModuleInstance, USkeleton* PreferredSkeleton)
	{
		if (PreferredSkeleton != nullptr)
		{
			return PreferredSkeleton;
		}
		if (ModuleInstance == nullptr)
		{
			return nullptr;
		}
		FUAFSystemOutputComponent* OutputComponent = ModuleInstance->TryGetComponent<FUAFSystemOutputComponent>();
		if (OutputComponent == nullptr)
		{
			return nullptr;
		}
		USkeletalMesh* Mesh = OutputComponent->GetSkeletalMesh();
		return Mesh != nullptr ? Mesh->GetSkeleton() : nullptr;
	}

	bool TryRegisterFallbackOwnerSkeleton(UControlRig* ControlRig, FAnimNextModuleInstance* ModuleInstance, USkeleton* PreferredSkeleton)
	{
		if (ControlRig == nullptr)
		{
			return false;
		}
		UAnimationDataSourceRegistry* Registry = ControlRig->GetDataSourceRegistry();
		if (Registry == nullptr || Registry->ContainsSource(UControlRig::OwnerComponent))
		{
			return false;
		}
		USkeleton* FallbackSkeleton = ResolveFallbackOwnerSkeleton(ModuleInstance, PreferredSkeleton);
		if (FallbackSkeleton == nullptr)
		{
			return false;
		}
		return Registry->RegisterDataSource(UControlRig::OwnerComponent, FallbackSkeleton);
	}

	bool TryRegisterOwnerWorldTransform(UControlRig* ControlRig, FAnimNextModuleInstance* ModuleInstance)
	{
		if (ControlRig == nullptr || ModuleInstance == nullptr)
		{
			return false;
		}
		UAnimationDataSourceRegistry* Registry = ControlRig->GetDataSourceRegistry();
		if (Registry == nullptr || Registry->ContainsSource(URigVMWorldTransformDataSource::Key))
		{
			return false;
		}
		FUAFMeshTransformComponent* MeshTransformComponent = ModuleInstance->TryGetComponent<FUAFMeshTransformComponent>();
		if (MeshTransformComponent == nullptr)
		{
			return false;
		}

		// Actor flow: the mesh component is whatever the rig binder registered under OwnerComponent;
		// subscribe to its TransformUpdated so the data source mirrors the mesh's world transform.
		// Verse flow: no scene component registered, FEntityWorldTransformModuleComponent pushes each tick.
		if (USceneComponent* MeshComponent = Registry->RequestSource<USceneComponent>(UControlRig::OwnerComponent))
		{
			MeshTransformComponent->BindToMeshComponent(MeshComponent);
		}

		URigVMWorldTransformDataSource* WorldTransformDataSource = MeshTransformComponent->GetWorldTransformDataSource();
		if (WorldTransformDataSource == nullptr)
		{
			return false;
		}
		return Registry->RegisterDataSource(URigVMWorldTransformDataSource::Key, WorldTransformDataSource);
	}
}
