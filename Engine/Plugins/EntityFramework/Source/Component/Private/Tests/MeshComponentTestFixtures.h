// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "UObject/Package.h"

/**
 * Transient-asset builders shared by the mesh component test suites (System.Engine.EntityFramework.Component.Mesh).
 * Everything returned is outered to the transient package and unrooted; the tests run synchronously, so no GC point reaches them.
 */
namespace UE::MeshComponentTestFixtures
{

/** Transient static mesh with the given material slots; no render data is built. */
inline UStaticMesh* CreateStaticMeshWithSlots(TArray<FStaticMaterial> Materials)
{
	UStaticMesh* StaticMesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
	StaticMesh->SetStaticMaterials(MoveTemp(Materials));

	// A transient mesh has no render data, so UStaticMesh::GetBounds() reads whatever ExtendedBounds holds.
	// Keep the sphere radius below BoxExtent.Size() (~374): FBoxSphereBounds::TransformBy clamps to it, even under an identity transform.
	StaticMesh->SetExtendedBounds(FBoxSphereBounds(FVector(10.0, 20.0, 30.0), FVector(100.0, 200.0, 300.0), 350.0f));

	return StaticMesh;
}

/** Transient static mesh whose slots carry the given names and no materials. */
inline UStaticMesh* CreateStaticMeshWithSlotNames(const TArray<FName>& SlotNames)
{
	TArray<FStaticMaterial> Materials;
	Materials.Reserve(SlotNames.Num());
	for (const FName& SlotName : SlotNames)
	{
		Materials.Emplace(nullptr, SlotName);
	}
	return CreateStaticMeshWithSlots(MoveTemp(Materials));
}

/** Transient static mesh whose slots carry the given materials. */
inline UStaticMesh* CreateStaticMeshWithSlotMaterials(const TArray<UMaterialInterface*>& SlotMaterials)
{
	TArray<FStaticMaterial> Materials;
	Materials.Reserve(SlotMaterials.Num());
	for (UMaterialInterface* SlotMaterial : SlotMaterials)
	{
		Materials.Emplace(SlotMaterial);
	}
	return CreateStaticMeshWithSlots(MoveTemp(Materials));
}

/** Transient material with the InstancedStaticMeshes usage flag set or cleared. */
inline UMaterial* CreateTransientMaterial(const bool bUsableWithInstancedStaticMeshes)
{
	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, bUsableWithInstancedStaticMeshes);
	return Material;
}

} // namespace UE::MeshComponentTestFixtures

#endif // WITH_DEV_AUTOMATION_TESTS
