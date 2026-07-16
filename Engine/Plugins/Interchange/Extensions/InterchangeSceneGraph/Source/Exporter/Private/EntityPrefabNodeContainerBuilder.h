// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectPtr.h"

class UInterchangeBaseNodeContainer;
class UMaterialInterface;
class UObject;

namespace UE::Interchange::Exporter
{
	/**
	 * Attribute keys and UIDs used to describe a prefab export inside a UInterchangeBaseNodeContainer.
	 *
	 * The standard translated scene/mesh nodes carry transforms and material-slot dependencies natively,
	 * but an export-from-memory also needs the live asset object paths and the destination file. Those are
	 * stamped as custom string attributes so the container is a fully self-contained description of the
	 * export -- the seam a future native USD/glTF writer would build on alongside the FBX writer.
	 */
	namespace PrefabExport
	{
		// Root export-info node.
		inline const TCHAR* const RootNodeUid       = TEXT("\\EntityPrefabExport\\Root");
		inline const TCHAR* const AttrDestinationFile = TEXT("EntityPrefabExport.DestinationFile");
		inline const TCHAR* const AttrAutomated       = TEXT("EntityPrefabExport.Automated");

		// Per-mesh node: ordered material overrides (slot deps don't preserve index order / null slots).
		inline const TCHAR* const AttrMaterialCount   = TEXT("EntityPrefabExport.MaterialCount");
		inline const TCHAR* const AttrMaterialPrefix  = TEXT("EntityPrefabExport.Material.");
	}

	/**
	 * Add one mesh instance to the container: a mesh node (carrying the asset path via its payload key
	 * plus ordered material override paths) and a scene node (carrying the world transform stored as the
	 * node's local transform and an asset-instance reference to the mesh node). When ParentSceneUid is
	 * non-empty the scene node is parented to it.
	 *
	 * This is the shared node-population primitive the gather layer calls as it walks entities/actors --
	 * the "reverse translator" building block that emits Translated scene/mesh nodes.
	 *
	 * @param MeshAsset      UStaticMesh or USkeletalMesh being instanced (its object path is the payload key).
	 * @param bSkeletal      true if MeshAsset is a USkeletalMesh (selects the payload type).
	 * @param WorldTransform Placement, stored verbatim as the scene node's local transform.
	 * @param Index          Monotonic index used to mint unique, creation-ordered node UIDs.
	 * @return The new scene node's UID.
	 */
	FString AddMeshInstanceNode(
		UInterchangeBaseNodeContainer& OutContainer,
		const UObject* MeshAsset,
		bool bSkeletal,
		const FTransform& WorldTransform,
		const FString& DisplayName,
		TConstArrayView<TObjectPtr<UMaterialInterface>> Materials,
		const FString& ParentSceneUid,
		int32 Index);

	/**
	 * Create the root export-info node carrying the destination file path and the automated flag, so the
	 * writer is self-contained (it only receives the container). Called once the destination is known.
	 */
	void StampExportInfo(UInterchangeBaseNodeContainer& OutContainer, const FString& DestinationFile, bool bAutomated);
}
