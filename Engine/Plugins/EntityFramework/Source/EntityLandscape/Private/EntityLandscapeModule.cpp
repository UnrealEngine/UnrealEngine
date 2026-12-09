// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityLandscapeModule.h"
#include "MeshEntityComponent.h"
#include "Modules/ModuleManager.h" 
#include "Components/ComponentInterfaces.h"
#include "MeshEntityComponentImpl_Landscape.h"
#include "LandscapeHeightfieldCollisionComponent.h"

#if WITH_EDITORONLY_DATA
#include "MetaData/MeshMaterialSlots.h"
#endif // WITH_EDITORONLY_DATA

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

#if WITH_EDITORONLY_DATA
	// A landscape draws its own materials, not the mesh_component's, so the landscape slot reader reports no material slots.
	// Why register it: every asset class with a mesh_component implementation then also has a slot reader. EntityMeshMaterialSlotsTest
	// checks that the landscape has a slot reader with no slots; System.Engine.EntityFramework.Component.Mesh.ImplParity.MaterialSlotResolvers
	// checks every registered slot reader against its asset class's implementation. No product caller tells
	// "no slots" from "not covered" today.
	UE::SceneGraph::MeshMaterialSlots::FSlotReader SlotReader;
	SlotReader.GetNumSlots = [](const UObject&) -> int32 { return 0; };
	SlotReader.GetSlotIndex = [](const UObject&, FName) -> int32 { return INDEX_NONE; };
	SlotReader.GetSlotMaterial = [](const UObject&, int32) -> UMaterialInterface* { return nullptr; };
	UE::SceneGraph::MeshMaterialSlots::RegisterSlotReader(AssetName, MoveTemp(SlotReader));
#endif // WITH_EDITORONLY_DATA
}

void FEntityLandscapeModule::ShutdownModule()
{
	FName AssetName = FName(LandscapeHeightfieldCollisionComponentNameStr);
	verse::mesh_component::UnregisterDefaultImplementation(AssetName);
#if WITH_EDITORONLY_DATA
	UE::SceneGraph::MeshMaterialSlots::UnregisterSlotReader(AssetName);
#endif // WITH_EDITORONLY_DATA
}

IMPLEMENT_MODULE(FEntityLandscapeModule, EntityLandscape);
