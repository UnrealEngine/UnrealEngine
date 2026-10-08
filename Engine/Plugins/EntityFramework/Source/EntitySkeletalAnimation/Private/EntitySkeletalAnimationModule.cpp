// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletalAnimation.h"
#include "MeshEntityComponent.h"
#include "Modules/ModuleManager.h"
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponentImpl_Skinned.h"
#include "Engine/SkeletalMesh.h"

class FEntitySkeletalAnimationModule : public IModuleInterface
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override
	{
		SkinnedMeshComponentImplementer = ISkinnedMeshComponent::AddImplementer({verse::mesh_component::StaticClass(), [](UObject* Obj) -> TArray<ISkinnedMeshComponent*>
		{
			verse::mesh_component* Component = Cast<verse::mesh_component>(Obj);
			if (FMeshEntityComponentImpl_Skinned* SkinnedImpl = Component ? Component->GetImplementationAs<FMeshEntityComponentImpl_Skinned>() : nullptr)
			{
				return { SkinnedImpl };
			}
			return {};
		}});
		verse::mesh_component::RegisterDefaultImplementation("SkeletalMesh",
			[](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
			{
				return MakeUnique<FMeshEntityComponentImpl_Skinned>(Owner);
			});
	}

	virtual void ShutdownModule() override
	{
		// Removed by handle: the Verse script binding is gone at shutdown, so calling mesh_component::StaticClass() here
		// would trip the "Missing script class binding for mesh_component" ensure.
		ISkinnedMeshComponent::RemoveImplementer(SkinnedMeshComponentImplementer);
		verse::mesh_component::UnregisterDefaultImplementation("SkeletalMesh");
	}

	FComponentInterfaceImplementerHandle SkinnedMeshComponentImplementer;
};

IMPLEMENT_MODULE(FEntitySkeletalAnimationModule, EntitySkeletalAnimation);
