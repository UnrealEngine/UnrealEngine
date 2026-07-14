// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityLandscapeModule.h"
#include "MeshEntityComponent.h"
#include "Modules/ModuleManager.h" 
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponentImpl_Landscape.h"
#include "LandscapeHeightfieldCollisionComponent.h"

constexpr const ANSICHAR* LandscapeHeightfieldCollisionComponentNameStr = "LandscapeHeightfieldCollisionComponent";

/** IModuleInterface implementation */
void FEntityLandscapeModule::StartupModule()
{
	// We cannot refer to ULandscapeHeightfieldCollisionComponent::StaticClass() in ShutdownModule, so we need our own copy of the classname, but assert that it is equal.
	FName AssetName = FName(LandscapeHeightfieldCollisionComponentNameStr);
	check(AssetName == ULandscapeHeightfieldCollisionComponent::StaticClass()->GetFName());
	verse::mesh_component::RegisterDefaultImplementation(AssetName,
		[](verse::mesh_component& Owner) -> TUniquePtr<FMeshEntityComponentBaseImpl>
		{
			return MakeUnique<FMeshEntityComponentImpl_Landscape>(Owner);
		});
}

void FEntityLandscapeModule::ShutdownModule()
{
	FName AssetName = FName(LandscapeHeightfieldCollisionComponentNameStr);
	verse::mesh_component::UnregisterDefaultImplementation(AssetName);
}

IMPLEMENT_MODULE(FEntityLandscapeModule, EntityLandscape);
