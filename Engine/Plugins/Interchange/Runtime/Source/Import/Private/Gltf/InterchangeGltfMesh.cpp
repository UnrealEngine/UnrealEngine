// Copyright Epic Games, Inc. All Rights Reserved. 

#include "Gltf/InterchangeGltfPrivate.h"

#include "GLTFAsset.h"
#include "GLTFMaterial.h"
#include "GLTFMesh.h"
#include "GLTFMeshFactory.h"
#include "GLTFNode.h"
#include "StaticMeshAttributes.h"
#include "SkeletalMeshAttributes.h"

#include "StaticMeshOperations.h"
#include "SkeletalMeshOperations.h"

#include "Mesh/InterchangeMeshPayload.h"

#include "InterchangeImportLog.h"

namespace UE::Interchange::Gltf::Private
{
	/*
	* For a given node index calculates the Joint Transformations
	*/
	void CalculateJointTransformations(const TArray<GLTF::FNode>& Nodes, int32 CurrentIndex, FTransform& CurrentTransform)
	{
		while (Nodes.IsValidIndex(CurrentIndex) && Nodes[CurrentIndex].Type == GLTF::FNode::EType::Joint)
		{
			CurrentTransform *= Nodes[CurrentIndex].Transform;
			CurrentIndex = Nodes[CurrentIndex].ParentIndex;
		}
	}

	int32 GetRootNodeIndex(const GLTF::FAsset& GltfAsset, const TArray<int32>& NodeIndices)
	{
		int32 ClosestIndex = -1;
		int32 ClosestRouteLength = INT32_MAX;
		for (int32 NodeIndex : NodeIndices)
		{
			int32 CurrentNodeIndexTracker = NodeIndex;
			int32 CurrentRouteLength = 0;
			while (GltfAsset.Nodes[CurrentNodeIndexTracker].ParentIndex != INDEX_NONE)
			{
				CurrentRouteLength++;
				CurrentNodeIndexTracker = GltfAsset.Nodes[CurrentNodeIndexTracker].ParentIndex;
			}
			if (CurrentRouteLength < ClosestRouteLength)
			{
				ClosestRouteLength = CurrentRouteLength;
				ClosestIndex = NodeIndex;
			}
		}
		return ClosestIndex;
	}

	FString MakeMaterialSlotName(const GLTF::FAsset& GltfAsset, const GLTF::FMesh& GltfMesh, int32 SlotOrdinal)
	{
		if (GltfMesh.IsSharedGeometry())
		{
			return FString::Printf(TEXT("MaterialSlot_%d"), SlotOrdinal);
		}

		TArray<int32> SlotMaterialIndices;
		GltfMesh.GetSlotOrderedMaterialIndices(SlotMaterialIndices);

		const int32 MaterialIndex = SlotMaterialIndices.IsValidIndex(SlotOrdinal) ? SlotMaterialIndices[SlotOrdinal] : INDEX_NONE;
		if (GltfAsset.Materials.IsValidIndex(MaterialIndex))
		{
			return GltfAsset.Materials[MaterialIndex].Name;
		}

		// No material for this slot: keep the bare index string FMeshFactory wrote, which is what today's import
		// leaves in place for an INDEX_NONE primitive.
		return FString::FromInt(MaterialIndex);
	}

	void PatchPolygonGroups(FMeshDescription& MeshDescription, const GLTF::FAsset& GltfAsset, const GLTF::FMesh& GltfMesh)
	{
		// FMeshFactory names each polygon group with the glTF material index as a string. Rename to the slot name
		// the mesh node's material slot dependencies and the scene nodes' per-instance overrides are keyed on -
		// these names are MeshAttribute::PolygonGroup::ImportedMaterialSlotName, the same namespace the mesh
		// factories store in FStaticMaterial::ImportedMaterialSlotName.
		FStaticMeshAttributes StaticMeshAttributes(MeshDescription);
		TPolygonGroupAttributesRef<FName> SlotNames = StaticMeshAttributes.GetPolygonGroupMaterialSlotNames();

		TArray<int32> SlotMaterialIndices;
		GltfMesh.GetSlotOrderedMaterialIndices(SlotMaterialIndices);

		for (int32 PolygonGroupIndex = 0; PolygonGroupIndex < SlotNames.GetNumElements(); ++PolygonGroupIndex)
		{
			int32 MaterialIndex = 0;
			LexFromString(MaterialIndex, *SlotNames[PolygonGroupIndex].ToString());

			// Polygon group order follows FMeshFactory's TSet iteration order, not primitive order, so the slot
			// ordinal has to be resolved from the material index and never taken from PolygonGroupIndex.
			const int32 SlotOrdinal = SlotMaterialIndices.IndexOfByKey(MaterialIndex);
			if (SlotOrdinal == INDEX_NONE)
			{
				continue;
			}

			// A shared mesh names every slot, including one with no material: a member may override a slot the
			// source leaves at INDEX_NONE, and the override needs that slot to exist by name. An unshared mesh
			// keeps today's behaviour exactly, renaming only where the material resolves.
			if (GltfMesh.IsSharedGeometry() || GltfAsset.Materials.IsValidIndex(MaterialIndex))
			{
				SlotNames[PolygonGroupIndex] = *MakeMaterialSlotName(GltfAsset, GltfMesh, SlotOrdinal);
			}
		}
	}

	void PrintGltfMessages(GLTF::FMeshFactory& MeshFactory)
	{
		// Add glTF errors and warnings to the Interchange results
		for (const GLTF::FLogMessage& LogMessage : MeshFactory.GetLogMessages())
		{
			switch (LogMessage.Get<0>())
			{
			case GLTF::EMessageSeverity::Error:
			{
				UE_LOGF(LogInterchangeImport, Error, "glTF Mesh Import Error message: %ls", *LogMessage.Get<1>().ToString());
			}
			break;
			case GLTF::EMessageSeverity::Warning:
			{
				UE_LOGF(LogInterchangeImport, Warning, "glTF Mesh Import Warning message: %ls", *LogMessage.Get<1>().ToString());
			}
			break;
			case GLTF::EMessageSeverity::Display:
			{
				UE_LOGF(LogInterchangeImport, Display, "glTF Mesh Import Display message: %ls", *LogMessage.Get<1>().ToString());
			}
			break;
			default:
				break;
			}
		}
	}

	bool GetSkeletalMeshDescriptionForPayLoadKey(const GLTF::FAsset& GltfAsset, const FString& PayLoadKey, const FTransform& MeshGlobalTransform, FMeshDescription& MeshDescription, TArray<FString>* OutJointUniqueNames)
	{
		TArray<FString> PayLoadKeys;
		PayLoadKey.ParseIntoArray(PayLoadKeys, TEXT(":")); //in case processing legacy payloadkey.
		TMap<int32, TArray<int32>> MeshIndexToSkinIndicesMap;

		if (PayLoadKeys.Num() == 0)
		{
			return false;
		}

		FString PayloadKeyToUse = PayLoadKeys[0]; //we drop all other payloads, only use the first Mesh + Skin index combination regardless of version.

		int32 MeshAndSkinIndex = 0;
		LexFromString(MeshAndSkinIndex, *PayloadKeyToUse);

		const int32 MeshIndex = MeshAndSkinIndex & 0xFFFF;
		const int32 SkinIndex = MeshAndSkinIndex >> 16;

		if (!GltfAsset.Meshes.IsValidIndex(MeshIndex) || !GltfAsset.Skins.IsValidIndex(SkinIndex))
		{
			return false;
		}

		MeshDescription = FMeshDescription();

		const GLTF::FMesh& GltfMesh = GltfAsset.Meshes[MeshIndex];
		GLTF::FMeshFactory MeshFactory;
		MeshFactory.SetUniformScale(GltfUnitConversionMultiplier); // GLTF is in meters while UE is in centimeters
		MeshFactory.FillMeshDescription(GltfMesh, MeshGlobalTransform, &MeshDescription);

		PatchPolygonGroups(MeshDescription, GltfAsset, GltfMesh);

		const GLTF::FSkinInfo& Skin = GltfAsset.Skins[SkinIndex];

		FSkeletalMeshAttributes SkeletalMeshAttributes(MeshDescription);
		SkeletalMeshAttributes.Register(true);

		using namespace UE::AnimationCore;
		TMap<FVertexID, TArray<FBoneWeight>> RawBoneWeights;

		//Add the influence data in the skeletalmesh description
		FSkinWeightsVertexAttributesRef VertexSkinWeights = SkeletalMeshAttributes.GetVertexSkinWeights();

		const TArray<GLTF::FMeshFactory::FIndexVertexIdMap>& PositionIndexToVertexIdPerPrim = MeshFactory.GetPositionIndexToVertexIdPerPrim();

		for (size_t JoinIndex = 0; JoinIndex < Skin.Joints.Num(); JoinIndex++)
		{
			OutJointUniqueNames->Add(GltfAsset.Nodes[Skin.Joints[JoinIndex]].Name);
		}

		for (int32 PrimIndex = 0; PrimIndex < GltfMesh.Primitives.Num(); ++PrimIndex)
		{
			const GLTF::FPrimitive& Prim = GltfMesh.Primitives[PrimIndex];

			TArray<GLTF::FJointInfluence> JointInfluences;
			Prim.GetJointInfluences(JointInfluences);

			const GLTF::FMeshFactory::FIndexVertexIdMap& PositionIndexToVertexId = PositionIndexToVertexIdPerPrim[PrimIndex];

			for (int32 PositionIndex = 0; PositionIndex < JointInfluences.Num(); ++PositionIndex)
			{
				const FVertexID* VertexID = PositionIndexToVertexId.Find(PositionIndex);
				if (!VertexID || !ensure(MeshDescription.IsVertexValid(*VertexID)))
				{
					continue;
				}

				for (int32 BoneIndex = 0; BoneIndex < 4; ++BoneIndex)
				{
					const int32 JointIndex = JointInfluences[PositionIndex].ID[BoneIndex];
					const int32 NodeIndex = Skin.Joints[JointIndex];
					const float Weight = JointInfluences[PositionIndex].Weight[BoneIndex];

					const GLTF::FNode* Bone = &GltfAsset.Nodes[NodeIndex];

					TArray<FBoneWeight>* BoneWeights = RawBoneWeights.Find(*VertexID);
					if (BoneWeights)
					{
						// Do we already have a weight for this bone?
						bool bShouldAdd = true;
						for (int32 WeightIndex = 0; WeightIndex < BoneWeights->Num(); WeightIndex++)
						{
							FBoneWeight& BoneWeight = (*BoneWeights)[WeightIndex];
							if (BoneWeight.GetBoneIndex() == JointIndex)
							{
								if (BoneWeight.GetWeight() < Weight)
								{
									BoneWeight.SetWeight(Weight);
								}
								bShouldAdd = false;
								break;
							}
						}
						if (bShouldAdd)
						{
							BoneWeights->Add(FBoneWeight(JointIndex, Weight));
						}
					}
					else
					{
						RawBoneWeights.Add(*VertexID).Add(FBoneWeight(JointIndex, Weight));
					}
				}
			}
		}

		// Add all the raw bone weights. This will cause the weights to be sorted and re-normalized after culling to max influences.
		for (const TTuple<FVertexID, TArray<FBoneWeight>>& Item : RawBoneWeights)
		{
			VertexSkinWeights.Set(Item.Key, Item.Value);
		}

		PrintGltfMessages(MeshFactory);

		return true;
	}

	bool GetStaticMeshPayloadDataForPayLoadKey(const GLTF::FAsset& GltfAsset, const FString& PayLoadKey, const FTransform& MeshGlobalTransform, FMeshDescription& MeshDescription)
	{
		TArray<FString> PayLoadKeys;
		PayLoadKey.ParseIntoArray(PayLoadKeys, TEXT(":"));

		if (PayLoadKeys.Num() == 0)
		{
			return false;
		}

		int32 MeshIndex = 0;
		LexFromString(MeshIndex, *PayLoadKeys[0]);

		if (!GltfAsset.Meshes.IsValidIndex(MeshIndex))
		{
			return false;
		}

		const GLTF::FMesh& GltfMesh = GltfAsset.Meshes[MeshIndex];

		TArray<float> MorphTargetWeights;
		if (PayLoadKeys.Num() == 2)
		{
			int32 MorphTargetIndex;
			LexFromString(MorphTargetIndex, *PayLoadKeys[1]);

			MorphTargetWeights.SetNumZeroed(GltfMesh.MorphTargetNames.Num());

			if (MorphTargetIndex >= MorphTargetWeights.Num())
			{
				return false;
			}

			MorphTargetWeights[MorphTargetIndex] = 1.0f;
		}

		GLTF::FMeshFactory MeshFactory;
		MeshFactory.SetUniformScale(GltfUnitConversionMultiplier); // GLTF is in meters while UE is in centimeters
		MeshFactory.FillMeshDescription(GltfMesh, MeshGlobalTransform, &MeshDescription, MorphTargetWeights);

		PatchPolygonGroups(MeshDescription, GltfAsset, GltfMesh);

		PrintGltfMessages(MeshFactory);

		return true;
	}
}