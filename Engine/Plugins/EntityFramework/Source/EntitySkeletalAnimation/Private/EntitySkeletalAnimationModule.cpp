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
		// Cache the UClass now: at shutdown the Verse script binding is gone, so calling StaticClass() there
		// would trip the "Missing script class binding for mesh_component" ensure.
		MeshComponentClass = verse::mesh_component::StaticClass();
		ISkinnedMeshComponent::AddImplementer({MeshComponentClass, [](UObject* Obj) -> TArray<ISkinnedMeshComponent*>
		{
			verse::mesh_component* component = Cast<verse::mesh_component>(Obj);
			if (ISkinnedMeshComponent* Interface = component ? component->GetSkinnedMeshComponentInterface() : nullptr)
			{
				return { Interface };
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
		// Use the cached UClass (don't call mesh_component::StaticClass() during shutdown — see StartupModule).
		ISkinnedMeshComponent::RemoveImplementer(MeshComponentClass);
		verse::mesh_component::UnregisterDefaultImplementation("SkeletalMesh");
	}

	// Cached verse::mesh_component UClass, captured at StartupModule so ShutdownModule never has to call
	// StaticClass() once the Verse script bindings are gone.
	UClass* MeshComponentClass = nullptr;
};

IMPLEMENT_MODULE(FEntitySkeletalAnimationModule, EntitySkeletalAnimation);
