// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeUSDPipeline.h"

#include "InterchangeManager.h"
#include "InterchangeMaterialFactoryNode.h"
#include "InterchangeMeshNode.h"
#include "InterchangeMeshFactoryNode.h"
#include "InterchangeSceneNode.h"
#include "InterchangeShaderGraphNode.h"
#include "InterchangeSkeletalMeshLodDataNode.h"
#include "InterchangeStaticMeshLodDataNode.h"

#include "UnrealUSDWrapper.h"
#include "Usd/InterchangeUsdDefinitions.h"
#include "USDMaterialUtils.h"
#include "UsdWrappers/SdfPath.h"

#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace UE::InterchangeUsdPipeline::Private
{
	const FString& GetPseudoRootTranslatedNodeUid()
	{
		const static FString Result = UE::FSdfPath::AbsoluteRootPath().GetString();
		return Result;
	}

	const FString& GetPseudoRootFactoryNodeUid()
	{
		const static FString Result = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(GetPseudoRootTranslatedNodeUid());
		return Result;
	}

	// Disables the factory nodes on NodeContainer if they target translated nodes that had disallowed purposes
	void DisableNodesBasedOnGeometryPurpose(UInterchangeBaseNodeContainer& NodeContainer, const EUsdPurpose AllowedPurposes)
	{
		TSet<FString> DisabledTranslatedNodes;

		TFunction<void(const FString&, bool)> RecursiveCollectFilteredTranslatedNodes = nullptr;
		RecursiveCollectFilteredTranslatedNodes = [&NodeContainer,
												   AllowedPurposes,
												   &RecursiveCollectFilteredTranslatedNodes,
												   &DisabledTranslatedNodes](const FString& NodeUid, bool bDisableSubtree)
		{
			const UInterchangeBaseNode* Node = NodeContainer.GetNode(NodeUid);
			if (!Node)
			{
				return;
			}

			if (!bDisableSubtree)
			{
				EUsdPurpose AuthoredPurpose = EUsdPurpose::Default;
				bool bHasPurpose = Node->GetInt32Attribute(UE::Interchange::USD::GeometryPurposeIdentifier, (int32&)AuthoredPurpose);
				if (bHasPurpose && !EnumHasAllFlags(AllowedPurposes, AuthoredPurpose))
				{
					// Purpose inheritance according to UsdGeomImageable::ComputePurposeInfo seems to be:
					// - Authored purposes inherit down to prims without any purpose;
					// - If a prim has any purpose authored on them, that is their "computed purpose", and that is inherited to its children.
					//
					// We don't care much about the actual purpose then: We just need to check if any prim/node has a purpose
					// that is not allowed. If that is the case, we turn off the entire subtree
					bDisableSubtree = true;
				}
			}

			if (bDisableSubtree)
			{
				// Mark the scene translated node as disabled
				DisabledTranslatedNodes.Add(NodeUid);

				// Mark the asset translated node as disabled
				if (const UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(Node))
				{
					FString AssetNodeUid;
					if (SceneNode->GetCustomAssetInstanceUid(AssetNodeUid))
					{
						DisabledTranslatedNodes.Add(AssetNodeUid);
					}
				}
			}

			for (const FString& ChildNodeUid : NodeContainer.GetNodeChildrenUids(NodeUid))
			{
				RecursiveCollectFilteredTranslatedNodes(ChildNodeUid, bDisableSubtree);
			}
		};
		const bool bDisableSubtree = false;
		RecursiveCollectFilteredTranslatedNodes(GetPseudoRootTranslatedNodeUid(), bDisableSubtree);

		// Disable any factory node that targets/references one of our disabled scene nodes.
		//
		// We do this in a separate pass because we can say absolutely nothing about our factory nodes, as any number
		// of pipelines may have done arbirary transformations before we got to run. We have to hope they kept the
		// target node attribute updated at least, and use that.
		NodeContainer.IterateNodesOfType<UInterchangeFactoryBaseNode>(
			[&DisabledTranslatedNodes](const FString& NodeUid, UInterchangeFactoryBaseNode* FactoryNode)
			{
				// Handle standard factory nodes
				{
					TArray<FString> TargetTranslatedNodeUids;
					FactoryNode->GetTargetNodeUids(TargetTranslatedNodeUids);

					// If we have a single target node that is disabled, just disable the factory node itself.
					// This is probably the general case, and should be more explicit on preview panels and such
					if (TargetTranslatedNodeUids.Num() == 1)
					{
						if (DisabledTranslatedNodes.Contains(TargetTranslatedNodeUids[0]))
						{
							const bool bEnabled = false;
							FactoryNode->SetEnabled(bEnabled);
						}
					}
					// If we have multiple target nodes, instead of disabling the whole factory node just remove
					// this one particular target (e.g. removing a single mesh from a collapsed mesh blob, in case that
					// mesh doesn't match the purpose)
					else
					{
						for (const FString& TargetNode : TargetTranslatedNodeUids)
						{
							if (DisabledTranslatedNodes.Contains(TargetNode))
							{
								FactoryNode->RemoveTargetNodeUid(TargetNode);
							}
						}
					}
				}

				// These nodes don't use the common "target" mechanism and store their mesh nodes separately...
				// TODO: Will have to expand these to also handle geometry caches?
				if (UInterchangeStaticMeshLodDataNode* LodDataNode = Cast<UInterchangeStaticMeshLodDataNode>(FactoryNode))
				{
					TArray<FString> TranslatedMeshNodeUids;
					LodDataNode->GetMeshUids(TranslatedMeshNodeUids);

					if (TranslatedMeshNodeUids.Num() == 1)
					{
						if (DisabledTranslatedNodes.Contains(TranslatedMeshNodeUids[0]))
						{
							const bool bEnabled = false;
							LodDataNode->SetEnabled(bEnabled);
						}
					}
					else
					{
						for (const FString& MeshNodeUid : TranslatedMeshNodeUids)
						{
							if (DisabledTranslatedNodes.Contains(MeshNodeUid))
							{
								LodDataNode->RemoveMeshUid(MeshNodeUid);
							}
						}
					}
				}
				else if (UInterchangeSkeletalMeshLodDataNode* SkeletalNode = Cast<UInterchangeSkeletalMeshLodDataNode>(FactoryNode))
				{
					TArray<FString> TranslatedMeshNodeUids;
					SkeletalNode->GetMeshUids(TranslatedMeshNodeUids);

					if (TranslatedMeshNodeUids.Num() == 1)
					{
						if (DisabledTranslatedNodes.Contains(TranslatedMeshNodeUids[0]))
						{
							const bool bEnabled = false;
							SkeletalNode->SetEnabled(bEnabled);
						}
					}
					else
					{
						for (const FString& MeshNodeUid : TranslatedMeshNodeUids)
						{
							if (DisabledTranslatedNodes.Contains(MeshNodeUid))
							{
								SkeletalNode->RemoveMeshUid(MeshNodeUid);
							}
						}
					}
				}
			}
		);
	}

	// Resolves which should be the parent material for NewFactoryNode and sets it
	void SetCustomParentMaterial(const UInterchangeShaderGraphNode& ShaderGraphNode, UInterchangeMaterialInstanceFactoryNode& NewFactoryNode)
	{
		using namespace UsdUnreal::MaterialUtils;

		// Priority 1) Explicitly set parent material
		//
		// This can be from an UnrealMaterial or from anything the user may have manually set
		// TODO: Maybe use this to handle UnrealMaterials?
		if (FString ParentMaterialPath;
			ShaderGraphNode.GetStringAttribute(UE::Interchange::USD::ParentMaterialIdentifier, ParentMaterialPath) && !ParentMaterialPath.IsEmpty())
		{
			NewFactoryNode.SetCustomParent(ParentMaterialPath);
			return;
		}

		// Priority 2) DisplayColor material
		//
		// This is usually a lower priority, but we explicitly flag these so it's easy to check for them
		if (FString DisplayColorDesc;
			ShaderGraphNode.GetStringAttribute(UE::Interchange::USD::DisplayColorDescIdentifier, DisplayColorDesc) && !DisplayColorDesc.IsEmpty())
		{
			TOptional<FDisplayColorMaterial> ParsedMat = FDisplayColorMaterial::FromString(DisplayColorDesc);
			if (ParsedMat.IsSet())
			{
				if (const FSoftObjectPath* ParentMaterialPath = GetReferenceMaterialPath(ParsedMat.GetValue()))
				{
					NewFactoryNode.SetCustomParent(ParentMaterialPath->GetAssetPathString());
					return;
				}
			}
		}

		// Priority 3) UsdPreviewSurface material
		{
			EUsdReferenceMaterialProperties Properties = EUsdReferenceMaterialProperties::None;

			// Translucent
			int BlendMode = EBlendMode::BLEND_Opaque;
			if (ShaderGraphNode.GetCustomBlendMode(BlendMode) && BlendMode == EBlendMode::BLEND_Translucent)
			{
				Properties |= EUsdReferenceMaterialProperties::Translucent;
			}

			// TwoSided
			// TODO: Actually set this somewhere
			bool bTwoSided = false;
			if (ShaderGraphNode.GetCustomTwoSided(bTwoSided) && bTwoSided)
			{
				Properties |= EUsdReferenceMaterialProperties::TwoSided;
			}

			// VT
			bool bNeedsVT = false;
			if (ShaderGraphNode.GetBooleanAttribute(UE::Interchange::USD::NeedsVTParentIdentifier, bNeedsVT) && bNeedsVT)
			{
				Properties |= EUsdReferenceMaterialProperties::VT;
			}

			FSoftObjectPath ParentMaterial = GetReferencePreviewSurfaceMaterial(Properties);
			if (ParentMaterial.IsValid())
			{
				NewFactoryNode.SetCustomParent(ParentMaterial.GetAssetPathString());
				return;
			}
		}
	}

	// Creates a new material instance factory node and fills it in with the parameter/parent material path
	// stored as base translated node attributes on the provided ShaderGraphNode
	UInterchangeMaterialInstanceFactoryNode* BuildMaterialInstance(
		UInterchangeBaseNodeContainer& NodeContainer,
		const UInterchangeShaderGraphNode& ShaderGraphNode
	)
	{
		FString MaterialFactoryNodeUid = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(ShaderGraphNode.GetUniqueID());
		FString MaterialFactoryNodeName = ShaderGraphNode.GetDisplayLabel();
		UInterchangeMaterialInstanceFactoryNode* NewFactoryNode = NewObject<UInterchangeMaterialInstanceFactoryNode>(&NodeContainer);
		NewFactoryNode->InitializeNode(MaterialFactoryNodeUid, MaterialFactoryNodeName, EInterchangeNodeContainerType::FactoryData);

		SetCustomParentMaterial(ShaderGraphNode, *NewFactoryNode);

		// Pick material instance class
		{
			UInterchangeEditorUtilitiesBase* EditorUtilities = UInterchangeManager::GetInterchangeManager().GetEditorUtilities();
			const UClass* MaterialClass = (EditorUtilities && EditorUtilities->IsRuntimeOrPIE()) ? UMaterialInstanceDynamic::StaticClass()
																								 : UMaterialInstanceConstant::StaticClass();
			NewFactoryNode->SetCustomInstanceClassName(MaterialClass->GetPathName());
		}

		// Handle material attributes
		TArray<UE::Interchange::FAttributeKey> AllAttributeKeys;
		ShaderGraphNode.GetAttributeKeys(AllAttributeKeys);
		for (const UE::Interchange::FAttributeKey& AttributeKey : AllAttributeKeys)
		{
			const FString AttributeKeyString = AttributeKey.ToString();

			if (!AttributeKeyString.Contains(UE::Interchange::USD::AttributeIdentifierPrefix))
			{
				// It's not one of our attributes
				continue;
			}

			const FString CleanAttributeKey = AttributeKeyString.Replace(	 //
				*UE::Interchange::USD::AttributeIdentifierPrefix,
				TEXT(""),
				ESearchCase::CaseSensitive
			);
			const FString StandardParameterName = UInterchangeShaderPortsAPI::MakeInputValueKey(CleanAttributeKey);

			const UE::Interchange::EAttributeTypes AttributeType = ShaderGraphNode.GetAttributeType(AttributeKey);
			switch (AttributeType)
			{
				case UE::Interchange::EAttributeTypes::Bool:
				{
					bool Value;
					if (ShaderGraphNode.GetBooleanAttribute(AttributeKey.Key, Value))
					{
						NewFactoryNode->AddBooleanAttribute(StandardParameterName, Value);
					}
				}
				break;
				case UE::Interchange::EAttributeTypes::Float:
				{
					float Value;
					if (ShaderGraphNode.GetFloatAttribute(AttributeKey.Key, Value))
					{
						NewFactoryNode->AddFloatAttribute(StandardParameterName, Value);
					}
				}
				break;
				case UE::Interchange::EAttributeTypes::LinearColor:
				{
					FLinearColor Value;
					if (ShaderGraphNode.GetLinearColorAttribute(AttributeKey.Key, Value))
					{
						NewFactoryNode->AddLinearColorAttribute(StandardParameterName, Value);
					}
				}
				break;
				case UE::Interchange::EAttributeTypes::String:
				{
					FString TextureTranslatedNodeUid;
					if (ShaderGraphNode.GetStringAttribute(AttributeKey.Key, TextureTranslatedNodeUid))
					{
						// We only use string attributes for textures for now
						FString FactoryTextureUid = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(TextureTranslatedNodeUid);

						NewFactoryNode->AddStringAttribute(StandardParameterName, FactoryTextureUid);
						NewFactoryNode->AddFactoryDependencyUid(FactoryTextureUid);
					}
				}
				break;
				default:
					break;
			}
		}

		return NewFactoryNode;
	}

	// Replaces dummy material instance factory nodes with new nodes where we properly fill in the
	// material parameters and parent materials.
	//
	// We always translate the USD materials into UInterchangeShaderGraphNode (as opposed to directly
	// UInterchangeMaterialInstanceNode) and fill in all parameters as base translated node attributes,
	// in order to defer to the UInterchangeGenericMaterialPipeline (or other pipelines) whether to emit
	// new material graphs or material instances.
	//
	// Here, we will likely run *after* UInterchangeGenericMaterialPipeline, which means is will already have
	// converted our UInterchangeShaderGraphNodes into either material or material instance factory nodes,
	// according to its "MaterialImport" option.
	//
	// If MaterialImport is set to "ImportAsMaterialInstances" however, UInterchangeGenericMaterialPipeline
	// will not convert our base translated node attributes into the factory node like we need it to.
	// This is what this function aims to repair: It will go over any of these broken material instance factory
	// nodes, and replace them with new nodes that have the correct material info extracted from the
	// corresponding ("target") UInterchangeShaderGraphNode base node attributes. It is also in charge of
	// picking the correct parent material for these nodes, according to all the info added to the shader graph
	// nodes.
	//
	// Note: This is all for the material instance code path. Unfortunately the full material graph code path
	// won't work either, as we don't emit the shader graph translated node data from the USD translator just yet.
	// We will likely want to support arbitrary shader graph generation for that though, which may come at a
	// later point
	void RepairMaterialInstanceFactoryNodes(UInterchangeBaseNodeContainer& NodeContainer)
	{
		TMap<FString, const UInterchangeShaderGraphNode*> MaterialFactoryNodeUidsToShaderGraphNodes;

		auto CollectNodes =
			[&NodeContainer, &MaterialFactoryNodeUidsToShaderGraphNodes](const FString& NodeUid, UInterchangeMaterialInstanceFactoryNode* FactoryNode)
		{
			TArray<FString> TargetNodeUids;
			FactoryNode->GetTargetNodeUids(TargetNodeUids);

			for (const FString& TargetNodeUid : TargetNodeUids)
			{
				const UInterchangeShaderGraphNode* ShaderGraphNode = Cast<UInterchangeShaderGraphNode>(NodeContainer.GetNode(TargetNodeUid));
				if (!ShaderGraphNode)
				{
					continue;
				}

				// We explicitly flag our shader graph nodes with this attribute
				bool bParse;
				if (ShaderGraphNode->GetBooleanAttribute(*UE::Interchange::USD::ParseMaterialIdentifier, bParse) && bParse)
				{
					MaterialFactoryNodeUidsToShaderGraphNodes.Add(NodeUid, ShaderGraphNode);
					break;
				}
			}
		};
		NodeContainer.IterateNodesOfType<UInterchangeMaterialInstanceFactoryNode>(CollectNodes);

		for (const TPair<FString, const UInterchangeShaderGraphNode*>& Pair : MaterialFactoryNodeUidsToShaderGraphNodes)
		{
			const FString& FactoryNodeUid = Pair.Key;
			const UInterchangeShaderGraphNode* ShaderGraphNode = Pair.Value;

			UInterchangeMaterialInstanceFactoryNode* NewFactoryNode = BuildMaterialInstance(NodeContainer, *ShaderGraphNode);
			if (NewFactoryNode)
			{
				NodeContainer.ReplaceNode(FactoryNodeUid, NewFactoryNode);
			}
		}
	}

	void RemovePseudoRootFactoryNode(UInterchangeBaseNodeContainer& NodeContainer)
	{
		const FString& FactoryNodeUid = GetPseudoRootFactoryNodeUid();
		UInterchangeFactoryBaseNode* PseudoRootFactoryNode = NodeContainer.GetFactoryNode(FactoryNodeUid);
		if (PseudoRootFactoryNode)
		{
			// Move all root node children to top level
			for (const FString& ChildNodeUid : NodeContainer.GetNodeChildrenUids(FactoryNodeUid))
			{
				if (UInterchangeFactoryBaseNode* ChildNode = NodeContainer.GetFactoryNode(ChildNodeUid))
				{
					NodeContainer.ClearNodeParentUid(ChildNodeUid);
				}
			}

			// Disable the pseudoroot itself (we shouldn't have any asset node for it though)
			NodeContainer.ReplaceNode(FactoryNodeUid, nullptr);
		}
	}

	/**
	 * Add the primvar attributes from the mesh nodes to factory nodes
	 */
	void AddPrimvarAttributesToFactoryNodes(UInterchangeBaseNodeContainer* NodeContainer)
	{
		using namespace UE::Interchange;

		NodeContainer->IterateNodesOfType<UInterchangeMeshNode>(
			[NodeContainer](const FString& NodeUid, UInterchangeMeshNode* MeshNode)
			{
				if (FString FactoryNodeUid = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(MeshNode->GetUniqueID());
					UInterchangeMeshFactoryNode * MeshFactoryNode = Cast<UInterchangeMeshFactoryNode>(NodeContainer->GetFactoryNode(FactoryNodeUid)))
				{
					if (int32 NumPrimvar; MeshNode->GetInt32Attribute(USD::Primvar::Number, NumPrimvar))
					{
						MeshFactoryNode->AddInt32Attribute(USD::Primvar::Number, NumPrimvar);
						for (int32 Index = 0; Index < NumPrimvar; ++Index)
						{
							FString PrimvarAttribute = USD::Primvar::Name + FString::FromInt(Index);
							if (FString PrimvarName; MeshNode->GetStringAttribute(PrimvarAttribute, PrimvarName))
							{
								MeshFactoryNode->AddStringAttribute(PrimvarAttribute, PrimvarName);
							}

							if (bool bTangentSpace; MeshNode->GetBooleanAttribute(PrimvarAttribute, bTangentSpace))
							{
								MeshFactoryNode->AddBooleanAttribute(PrimvarAttribute, bTangentSpace);
							}
						}
					}
				}
			});
	}
}	 // namespace UE::InterchangeUsdPipeline::Private

UInterchangeUsdPipeline::UInterchangeUsdPipeline()
	: GeometryPurpose((int32)(EUsdPurpose::Default | EUsdPurpose::Proxy | EUsdPurpose::Render | EUsdPurpose::Guide))
	, bImportPseudoRoot(true)
{
}

void UInterchangeUsdPipeline::ExecutePipeline(
	UInterchangeBaseNodeContainer* NodeContainer,
	const TArray<UInterchangeSourceData*>& InSourceDatas,
	const FString& ContentBasePath
)
{
	using namespace UE::InterchangeUsdPipeline::Private;

	Super::ExecutePipeline(NodeContainer, InSourceDatas, ContentBasePath);

	if (!NodeContainer)
	{
		return;
	}

	DisableNodesBasedOnGeometryPurpose(*NodeContainer, (EUsdPurpose)GeometryPurpose);

	RepairMaterialInstanceFactoryNodes(*NodeContainer);

	if (!bImportPseudoRoot)
	{
		RemovePseudoRootFactoryNode(*NodeContainer);
	}

	AddPrimvarAttributesToFactoryNodes(NodeContainer);
}

bool UInterchangeUsdPipeline::CanExecuteOnAnyThread(EInterchangePipelineTask PipelineTask)
{
	return true;
}
