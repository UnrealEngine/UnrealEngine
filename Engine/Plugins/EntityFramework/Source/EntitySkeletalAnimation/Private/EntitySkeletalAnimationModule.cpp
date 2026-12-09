// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletalAnimation.h"
#include "MeshEntityComponent.h"
#include "Modules/ModuleManager.h"
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "Engine/SkeletalMesh.h"

#if WITH_EDITORONLY_DATA
#include "MetaData/MeshMaterialSlots.h"
#endif // WITH_EDITORONLY_DATA

class FEntitySkeletalAnimationModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override
	{
		SkeletalMeshClassName = USkeletalMesh::StaticClass()->GetFName();
		SkinnedMeshComponentImplementer = ISkinnedMeshComponent::AddImplementer({verse::mesh_component::StaticClass(), [](UObject* Obj) -> TArray<ISkinnedMeshComponent*>
		{
			verse::mesh_component* Component = Cast<verse::mesh_component>(Obj);
			if (FMeshEntityComponentImpl_Skinned* SkinnedImpl = Component ? Component->GetImplementationAs<FMeshEntityComponentImpl_Skinned>() : nullptr)
			{
				return { SkinnedImpl };
			}
			return {};
		}});
		verse::mesh_component::RegisterDefaultImplementation(SkeletalMeshClassName,
			[](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
			{
				return MakeUnique<FMeshEntityComponentImpl_Skinned>(Owner);
			});
#if WITH_EDITORONLY_DATA
		UE::SceneGraph::MeshMaterialSlots::RegisterSlotReader(SkeletalMeshClassName, FMeshEntityComponentImpl_Skinned::MakeMaterialSlotReader());
#endif // WITH_EDITORONLY_DATA
	}

	virtual void ShutdownModule() override
	{
		// Removed by handle: the Verse script binding is gone at shutdown, so calling mesh_component::StaticClass() here
		// would trip the "Missing script class binding for mesh_component" ensure.
		ISkinnedMeshComponent::RemoveImplementer(SkinnedMeshComponentImplementer);
		verse::mesh_component::UnregisterDefaultImplementation(SkeletalMeshClassName);
#if WITH_EDITORONLY_DATA
		UE::SceneGraph::MeshMaterialSlots::UnregisterSlotReader(SkeletalMeshClassName);
#endif // WITH_EDITORONLY_DATA
	}

	FComponentInterfaceImplementerHandle SkinnedMeshComponentImplementer;

	// The key the skeletal mesh implementation factory and slot reader are registered under: USkeletalMesh's class name,
	// taken at StartupModule.
	FName SkeletalMeshClassName;
};

IMPLEMENT_MODULE(FEntitySkeletalAnimationModule, EntitySkeletalAnimation);
