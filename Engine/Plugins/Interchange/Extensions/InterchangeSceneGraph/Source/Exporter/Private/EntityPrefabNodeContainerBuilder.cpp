// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabNodeContainerBuilder.h"

#include "Materials/MaterialInterface.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "InterchangeMeshNode.h"
#include "InterchangeSceneNode.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Interchange::Exporter
{
	FString AddMeshInstanceNode(
		UInterchangeBaseNodeContainer& OutContainer,
		const UObject* MeshAsset,
		bool bSkeletal,
		const FTransform& WorldTransform,
		const FString& DisplayName,
		TConstArrayView<TObjectPtr<UMaterialInterface>> Materials,
		const FString& ParentSceneUid,
		int32 Index)
	{
		if (MeshAsset == nullptr)
		{
			return FString();
		}

		const EInterchangeMeshPayLoadType PayloadType =
			bSkeletal ? EInterchangeMeshPayLoadType::SKELETAL : EInterchangeMeshPayLoadType::STATIC;

		// Mesh node: the asset is referenced from memory via the payload key's UniqueId (its object path).
		// Zero-padded index keeps UIDs unique and lexically sorted in creation order.
		const FString MeshUid = FString::Printf(TEXT("\\EntityPrefabExport\\Mesh_%05d"), Index);
		UInterchangeMeshNode* MeshNode = NewObject<UInterchangeMeshNode>(&OutContainer, NAME_None, RF_Transient);
		OutContainer.SetupNode(MeshNode, MeshUid, MeshAsset->GetName(),
			EInterchangeNodeContainerType::TranslatedAsset);
		MeshNode->SetPayLoadKey(MeshAsset->GetPathName(), PayloadType);

		// Ordered material overrides. Index order (and null slots) must survive the round-trip, which the
		// slot-dependency map cannot guarantee, so the authoritative copy is stored as indexed attributes.
		const int32 NumMaterials = Materials.Num();
		MeshNode->AddStringAttribute(PrefabExport::AttrMaterialCount, FString::FromInt(NumMaterials));
		for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
		{
			const UMaterialInterface* Material = Materials[MaterialIndex];
			const FString MaterialPath = Material ? Material->GetPathName() : FString();
			MeshNode->AddStringAttribute(
				FString::Printf(TEXT("%s%d"), PrefabExport::AttrMaterialPrefix, MaterialIndex), MaterialPath);

			// Mirror non-null overrides as slot dependencies for IR fidelity (slot name == index).
			if (!MaterialPath.IsEmpty())
			{
				MeshNode->SetSlotMaterialDependencyUid(FString::FromInt(MaterialIndex), MaterialPath);
			}
		}

		// Scene node: instances the mesh with its world transform. The display label carries the
		// source entity/actor name so the FBX node is recognizable; fall back to the mesh name.
		const FString SceneUid = FString::Printf(TEXT("\\EntityPrefabExport\\Scene_%05d"), Index);
		const FString SceneLabel = DisplayName.IsEmpty() ? MeshAsset->GetName() : DisplayName;
		UInterchangeSceneNode* SceneNode = NewObject<UInterchangeSceneNode>(&OutContainer, NAME_None, RF_Transient);
		OutContainer.SetupNode(SceneNode, SceneUid, SceneLabel,
			EInterchangeNodeContainerType::TranslatedScene);
		SceneNode->SetCustomLocalTransform(&OutContainer, WorldTransform);
		SceneNode->SetCustomAssetInstanceUid(MeshUid);

		if (!ParentSceneUid.IsEmpty())
		{
			OutContainer.SetNodeParentUid(SceneUid, ParentSceneUid);
		}

		return SceneUid;
	}

	void StampExportInfo(UInterchangeBaseNodeContainer& OutContainer, const FString& DestinationFile, bool bAutomated)
	{
		// Root export-info node: carries the destination file and automated flag so the writer is
		// self-contained (it only receives the container).
		UInterchangeBaseNode* RootNode = NewObject<UInterchangeBaseNode>(&OutContainer, NAME_None, RF_Transient);
		OutContainer.SetupNode(RootNode, PrefabExport::RootNodeUid, TEXT("EntityPrefabExport"),
			EInterchangeNodeContainerType::None);
		RootNode->AddStringAttribute(PrefabExport::AttrDestinationFile, DestinationFile);
		RootNode->AddStringAttribute(PrefabExport::AttrAutomated, bAutomated ? TEXT("1") : TEXT("0"));
	}

} // namespace UE::Interchange::Exporter
