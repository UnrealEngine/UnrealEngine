// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeUSDPipeline.h"

#include "InterchangeHeterogeneousVolumeActorFactoryNode.h"
#include "InterchangeManager.h"
#include "InterchangeMaterialDefinitions.h"
#include "InterchangeMaterialFactoryNode.h"
#include "InterchangeMeshFactoryNode.h"
#include "InterchangeMeshNode.h"
#include "InterchangePipelineLog.h"
#include "InterchangeSceneNode.h"
#include "InterchangeShaderGraphNode.h"
#include "InterchangeSkeletalMeshLodDataNode.h"
#include "InterchangeSparseVolumeTextureFactoryNode.h"
#include "InterchangeStaticMeshLodDataNode.h"
#include "InterchangeVolumeNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeUserDefinedAttribute.h"
#include "Usd/InterchangeUsdDefinitions.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureBase.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "Sampling/MeshMapBaker.h"
#include "Sampling/MeshPropertyMapEvaluator.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"

#include "UnrealUSDWrapper.h"
#include "USDConversionUtils.h"
#include "USDMaterialUtils.h"
#include "USDProjectSettings.h"
#include "UsdWrappers/SdfPath.h"

#if WITH_EDITORONLY_DATA
#include "AssetUtils/Texture2DBuilder.h"
#endif	  // WITH_EDITORONLY_DATA

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeUSDPipeline)

namespace UE::InterchangeUsdPipeline::Private
{
#if USE_USD_SDK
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

		const bool bAddSourceNodeName = false;
		UInterchangeUserDefinedAttributesAPI::DuplicateAllUserDefinedAttribute(&ShaderGraphNode, NewFactoryNode, bAddSourceNodeName);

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

	// Move custom attribute info from first volume nodes into corresponding factory nodes.
	// This info originally came from the USD codeless SparseVolumeTextureAPI schema.
	void MoveCustomAttributesToVolumeFactoryNode(const UInterchangeVolumeNode* VolumeNode, UInterchangeSparseVolumeTextureFactoryNode* FactoryNode)
	{
		using namespace UE::Interchange;
		using namespace UE::Interchange::USD;

		using StringSetterFunc = decltype(&UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesAChannelX);
		using EnumSetterFunc = decltype(&UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesAFormat);

		const static TMap<FAttributeKey, StringSetterFunc> StringSetters{
			{FAttributeKey{SparseVolumeTexture::AttributesAChannelR}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesAChannelX},
			{FAttributeKey{SparseVolumeTexture::AttributesAChannelG}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesAChannelY},
			{FAttributeKey{SparseVolumeTexture::AttributesAChannelB}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesAChannelZ},
			{FAttributeKey{SparseVolumeTexture::AttributesAChannelA}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesAChannelW},
			{FAttributeKey{SparseVolumeTexture::AttributesBChannelR}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesBChannelX},
			{FAttributeKey{SparseVolumeTexture::AttributesBChannelG}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesBChannelY},
			{FAttributeKey{SparseVolumeTexture::AttributesBChannelB}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesBChannelZ},
			{FAttributeKey{SparseVolumeTexture::AttributesBChannelA}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesBChannelW},
		};

		const static TMap<FAttributeKey, EnumSetterFunc> EnumSetters{
			{FAttributeKey{SparseVolumeTexture::AttributesAFormat}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesAFormat},
			{FAttributeKey{SparseVolumeTexture::AttributesBFormat}, &UInterchangeSparseVolumeTextureFactoryNode::SetCustomAttributesBFormat},
		};

		TArray<FAttributeKey> AttributeKeys;
		VolumeNode->GetAttributeKeys(AttributeKeys);

		for (const FAttributeKey& AttributeKey : AttributeKeys)
		{
			if (StringSetterFunc FoundStringSetter = StringSetters.FindRef(AttributeKey))
			{
				FString Value;
				if (VolumeNode->GetStringAttribute(AttributeKey.ToString(), Value))
				{
					(FactoryNode->*FoundStringSetter)(Value);
				}
			}
			else if (EnumSetterFunc FoundEnumSetter = EnumSetters.FindRef(AttributeKey))
			{
				int32 Value = 0;
				if (VolumeNode->GetInt32Attribute(AttributeKey.ToString(), Value))
				{
					(FactoryNode->*FoundEnumSetter)(static_cast<EInterchangeSparseVolumeTextureFormat>(Value));
				}
			}
		}
	}

	void ProcessHeterogeneousVolumeSceneNode(const UInterchangeSceneNode* SceneNode, UInterchangeBaseNodeContainer& NodeContainer)
	{
		// Find the corresponding actor factory node
		UInterchangeHeterogeneousVolumeActorFactoryNode* ActorFactoryNode = nullptr;
		{
			TArray<FString> TargetNodeUids;
			SceneNode->GetTargetNodeUids(TargetNodeUids);

			for (const FString& TargetNodeUid : TargetNodeUids)
			{
				UInterchangeFactoryBaseNode* FactoryBaseNode = NodeContainer.GetFactoryNode(TargetNodeUid);
				ActorFactoryNode = Cast<UInterchangeHeterogeneousVolumeActorFactoryNode>(FactoryBaseNode);
				if (ActorFactoryNode)
				{
					break;
				}
			}
		}

		// Find the material it is using
		UInterchangeMaterialInstanceFactoryNode* MaterialFactoryNode = nullptr;
		{
			TMap<FString, FString> OutMaterialDependencies;
			SceneNode->GetSlotMaterialDependencies(OutMaterialDependencies);

			if (FString* MaterialInstanceUid = OutMaterialDependencies.Find(UE::Interchange::Volume::VolumetricMaterial))
			{
				const FString MaterialFactoryNodeUid = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(*MaterialInstanceUid);
				MaterialFactoryNode = Cast<UInterchangeMaterialInstanceFactoryNode>(NodeContainer.GetFactoryNode(MaterialFactoryNodeUid));
			}
		}
		if (!MaterialFactoryNode)
		{
			return;
		}

		// Make sure we spawn our actor after the material has finished generating, as we need to assign the
		// material to the actor
		if (ActorFactoryNode && MaterialFactoryNode)
		{
			ActorFactoryNode->AddFactoryDependencyUid(MaterialFactoryNode->GetUniqueID());
		}

		// Fixup the SVT assignment on the material, if needed
		//
		// Reference: CollectMaterialParameterTextureAssignment from USDVolVolumeTranslator.cpp
		// We don't refactor/reuse the function as the logic/data is slightly different
		//
		// The USDTranslator has already translated into string attributes the best SVT to material parameter assignment
		// we could come up with so far, which includes the fallback of interpreting the field names as material parameter names.
		// In here, we check if it used that fallback, and if so we check if it will work or not, and if not we use another fallback.
		// The intent here is to make sure that we get *something* assigned to the SVT material, like the legacy schema translator does
		{
			TMap<FString, FString> CleanAttributeNamesToVolumes;
			bool bIsFallbackCase = false;

			TArray<UE::Interchange::FAttributeKey> AllAttributeKeys;
			MaterialFactoryNode->GetAttributeKeys(AllAttributeKeys);
			for (const UE::Interchange::FAttributeKey& AttributeKey : AllAttributeKeys)
			{
				const UE::Interchange::EAttributeTypes AttributeType = MaterialFactoryNode->GetAttributeType(AttributeKey);
				if (AttributeType != UE::Interchange::EAttributeTypes::String)
				{
					continue;
				}

				const FString AttributeKeyString = AttributeKey.ToString();
				if (!AttributeKeyString.Contains(UE::Interchange::USD::VolumeFieldNameMaterialParameterPrefix))
				{
					continue;
				}

				bIsFallbackCase = true;

				FString AttributeValue;
				if (!MaterialFactoryNode->GetStringAttribute(AttributeKeyString, AttributeValue))
				{
					continue;
				}

				// e.g. go from "Inputs:USD_FieldName_density:Value" to "USD_FieldName_density"
				FString CleanAttributeName = UInterchangeShaderPortsAPI::MakeInputName(AttributeKeyString);

				// e.g. go "USD_FieldName_density" to "density"
				CleanAttributeName.RemoveFromStart(UE::Interchange::USD::VolumeFieldNameMaterialParameterPrefix);

				CleanAttributeNamesToVolumes.Add(CleanAttributeName, AttributeValue);

				// We definitely don't want the fallback attrs to continue past this pipeline, as they have no meaning for Interchange itself
				ensure(MaterialFactoryNode->RemoveAttribute(AttributeKeyString));
			}
			if (!bIsFallbackCase)
			{
				// If the translator didn't emit any of these VolumeFieldNameMaterialParameterPrefix attributes then we're not
				// in a fallback material assignment case and can just stop now
				return;
			}

			// Get the actual SVT parameter names from the material we're using on this actor
			TArray<FString> SparseVolumeTextureParameterNames;
			{
				FString ParentMaterialContentPath;
				if (!MaterialFactoryNode->GetCustomParent(ParentMaterialContentPath))
				{
					return;
				}

				FSoftObjectPath ReferencedObject{ParentMaterialContentPath};

				// This is why this entire pipeline needs to be on the game thread
				UMaterial* ParentMaterial = nullptr;
				if (UMaterialInterface* MaterialInterface = Cast<UMaterialInterface>(ReferencedObject.TryLoad()))
				{
					ParentMaterial = MaterialInterface->GetMaterial();
				}
				if (!ParentMaterial)
				{
					return;
				}

				SparseVolumeTextureParameterNames = UsdUtils::GetSparseVolumeTextureParameterNames(ParentMaterial);
			}

			// Compensate for how parameter names are usually upper case in UE and field names are lower case in USD
			TMap<FString, FString> LowercaseParamNamesToOriginal;
			LowercaseParamNamesToOriginal.Reserve(SparseVolumeTextureParameterNames.Num());
			for (const FString& ParamName : SparseVolumeTextureParameterNames)
			{
				LowercaseParamNamesToOriginal.Add(ParamName.ToLower(), ParamName);
			}

			// Check if our volume prim field names actually match material parameters (if we disregard casing)
			bool bFoundFieldNameMatch = false;
			for (const TPair<FString, FString>& AttrPair : CleanAttributeNamesToVolumes)
			{
				const FString& CleanAttributeName = AttrPair.Key;
				const FString& VolumeUid = AttrPair.Value;

				if (FString* FoundParamName = LowercaseParamNamesToOriginal.Find(CleanAttributeName.ToLower()))
				{
					bFoundFieldNameMatch = true;

					const FString ParameterKey = UInterchangeShaderPortsAPI::MakeInputValueKey(*FoundParamName);
					MaterialFactoryNode->AddStringAttribute(ParameterKey, VolumeUid);
				}
			}
			if (bFoundFieldNameMatch)
			{
				// If we found any kind of match with the field names let's just take that
				return;
			}

			// As a final fallback case just assign SVTs to the material parameters in alphabetical order like the legacy
			// schema translator does

			TArray<FString> VolumeUids;
			{
				TSet<FString> UniqueVolumeIds;
				UniqueVolumeIds.Reserve(CleanAttributeNamesToVolumes.Num());
				for (const TPair<FString, FString>& ParamPair : CleanAttributeNamesToVolumes)
				{
					UniqueVolumeIds.Add(ParamPair.Value);
				}
				VolumeUids = UniqueVolumeIds.Array();
			}

			SparseVolumeTextureParameterNames.Sort();
			VolumeUids.Sort();

			for (int32 Index = 0; Index < VolumeUids.Num() && Index < SparseVolumeTextureParameterNames.Num(); ++Index)
			{
				const FString& VolumeUid = VolumeUids[Index];
				const FString& ParameterName = SparseVolumeTextureParameterNames[Index];
				const FString ParameterKey = UInterchangeShaderPortsAPI::MakeInputValueKey(ParameterName);

				MaterialFactoryNode->AddStringAttribute(ParameterKey, VolumeUid);
			}
		}
	}

	void ProcessVolumeNodes(UInterchangeBaseNodeContainer& NodeContainer)
	{
		using namespace UE::Interchange;
		using namespace UE::Interchange::USD;

		TMap<const UInterchangeSceneNode*, const UInterchangeVolumeNode*> SceneNodeToFirstVolume;
		TMap<const UInterchangeVolumeNode*, UInterchangeSparseVolumeTextureFactoryNode*> FirstVolumeToFactoryNode;

		// Collect all the node pairings we need
		NodeContainer.IterateNodesOfType<UInterchangeSparseVolumeTextureFactoryNode>(
			[&SceneNodeToFirstVolume,
			 &NodeContainer,
			 &FirstVolumeToFactoryNode](const FString& FactoryNodeUid, UInterchangeSparseVolumeTextureFactoryNode* FactoryNode)
			{
				FString FirstVolumeUid = UInterchangeFactoryBaseNode::BuildTranslatedNodeUid(FactoryNodeUid);

				const UInterchangeVolumeNode* FirstVolume = Cast<const UInterchangeVolumeNode>(NodeContainer.GetNode(FirstVolumeUid));
				ensure(FirstVolume);

				FirstVolumeToFactoryNode.Add(FirstVolume, FactoryNode);

				// Find our scene node too
				TArray<FString> TargetNodeUids;
				FirstVolume->GetTargetNodeUids(TargetNodeUids);
				for (const FString& TargetNodeUid : TargetNodeUids)
				{
					const UInterchangeBaseNode* BaseNode = NodeContainer.GetNode(TargetNodeUid);
					if (const UInterchangeSceneNode* SceneNode = Cast<const UInterchangeSceneNode>(BaseNode))
					{
						SceneNodeToFirstVolume.Add(SceneNode, FirstVolume);
						break;
					}
				}
			}
		);

		for (TPair<const UInterchangeVolumeNode*, UInterchangeSparseVolumeTextureFactoryNode*> Pair : FirstVolumeToFactoryNode)
		{
			const UInterchangeVolumeNode* VolumeNode = Pair.Key;
			UInterchangeSparseVolumeTextureFactoryNode* FactoryNode = Pair.Value;
			MoveCustomAttributesToVolumeFactoryNode(VolumeNode, FactoryNode);
		}

		for (const TPair<const UInterchangeSceneNode*, const UInterchangeVolumeNode*>& Pair : SceneNodeToFirstVolume)
		{
			const UInterchangeSceneNode* SceneNode = Pair.Key;
			ProcessHeterogeneousVolumeSceneNode(SceneNode, NodeContainer);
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

#if WITH_EDITORONLY_DATA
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
					UInterchangeMeshFactoryNode* MeshFactoryNode = Cast<UInterchangeMeshFactoryNode>(NodeContainer->GetFactoryNode(FactoryNodeUid)))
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

							FString ShaderNodeTextureSampleAttribute = USD::Primvar::ShaderNodeTextureSample + FString::FromInt(Index);
							if (FString ShaderNodeTextureSampleUID;
								MeshNode->GetStringAttribute(ShaderNodeTextureSampleAttribute, ShaderNodeTextureSampleUID))
							{
								// At this stage the USD pipeline should be the latest one in the stack, we should retrieve the MaterialExpression
								// Factory Node associated to this ShaderNode
								FString TextureSampleFactoryNodeUID = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(ShaderNodeTextureSampleUID);

								if (Cast<UInterchangeMaterialExpressionFactoryNode>(NodeContainer->GetFactoryNode(TextureSampleFactoryNodeUID)))
								{
									MeshFactoryNode->AddStringAttribute(ShaderNodeTextureSampleAttribute, TextureSampleFactoryNodeUID);
								}
							}
						}
					}
				}
			}
		);
	}

	class FUsdPrimvarBaker
	{
	public:

		FUsdPrimvarBaker(
			UStaticMesh* StaticMeshAsset,
			const UInterchangeBaseNodeContainer* NodeContainer,
			const UInterchangeFactoryBaseNode* FactoryNode
		)
			: NodeContainer{NodeContainer}
			, FactoryNode{FactoryNode}
			, StaticMeshAsset{StaticMeshAsset}
		{
		}

		void Bake()
		{
			using namespace UE::Interchange;
			using namespace UE::Interchange::Materials;
			using namespace UE::Geometry;

			if (int32 NumberOfPrimvar; FactoryNode->GetInt32Attribute(USD::Primvar::Number, NumberOfPrimvar) && NumberOfPrimvar)
			{
				FMeshDescription MeshDescriptionPrimvar = CreateMeshDescription();

				FStaticMeshAttributes MeshAttributes(MeshDescriptionPrimvar);
				TVertexInstanceAttributesRef<FVector4f> VertexColors = MeshAttributes.GetVertexInstanceColors();
				TVertexInstanceAttributesRef<FVector3f> Normals = MeshAttributes.GetVertexInstanceNormals();

				for (int32 Index = 0; Index < NumberOfPrimvar; ++Index)
				{
					UMaterialExpressionTextureSample* TextureSampleExpression = GetMaterialExpressionTextureSample(Index);

					if (!TextureSampleExpression)
					{
						continue;
					}

					FString PrimvarName;
					bool bTangentSpace = false;
					FactoryNode->GetStringAttribute(USD::Primvar::Name + FString::FromInt(Index), PrimvarName);
					FactoryNode->GetBooleanAttribute(USD::Primvar::TangentSpace + FString::FromInt(Index), bTangentSpace);

					TVertexInstanceAttributesRef<FVector4f> Primvar = MeshDescriptionPrimvar.VertexInstanceAttributes().GetAttributesRef<FVector4f>(
						*PrimvarName
					);

					if (!(Primvar.IsValid() && Primvar.GetNumElements() == VertexColors.GetNumElements()
						  && Primvar.GetNumElements() == Normals.GetNumElements()))
					{
						continue;
					}

					// We put the primvar in the Color/Normal channel, that way during the conversion to a DynamicMesh it will also handle the
					// non-manifold case
					for (const int32 VertexInstanceID : MeshDescriptionPrimvar.VertexInstances().GetElementIDs())
					{
						bTangentSpace ? Normals.Set(VertexInstanceID, Primvar.Get(VertexInstanceID))
									  : VertexColors.Set(VertexInstanceID, Primvar.Get(VertexInstanceID));
					}

					FDynamicMesh3 DynamicMesh;
					FMeshDescriptionToDynamicMesh Convert;
					Convert.Convert(&MeshDescriptionPrimvar, DynamicMesh);

					const FDynamicMeshAABBTree3 DetailSpatial(&DynamicMesh);
					FMeshBakerDynamicMeshSampler DetailSampler(&DynamicMesh, &DetailSpatial);
					TSharedPtr<FMeshPropertyMapEvaluator> PropertyEval = MakeShared<FMeshPropertyMapEvaluator>();
					PropertyEval->Property = bTangentSpace ? EMeshPropertyMapType::Normal : EMeshPropertyMapType::VertexColor;

					constexpr int32 TextureSize = 1024;
					const FImageDimensions ImageDimensions(TextureSize, TextureSize);
					FMeshMapBaker Baker;
					Baker.SetCorrespondenceStrategy(FMeshBaseBaker::ECorrespondenceStrategy::Identity);
					Baker.SetTargetMesh(&DynamicMesh);
					Baker.SetDetailSampler(&DetailSampler);
					Baker.AddEvaluator(PropertyEval);
					Baker.SetTargetMeshUVLayer(UVChannel);
					Baker.SetDimensions(ImageDimensions);
					Baker.SetProjectionDistance(3.0f);
					Baker.SetSamplesPerPixel(1);
					Baker.SetFilter(FMeshMapBaker::EBakeFilterType::BSpline);
					Baker.SetGutterEnabled(true);
					Baker.SetGutterSize(4);
					Baker.SetTileSize(TextureSize);
					Baker.Bake();

					FTexture2DBuilder TextureBuilder;
					const FTexture2DBuilder::ETextureType TextureType = GetTextureType(TextureSampleExpression);

					TextureBuilder
						.InitializeAndReplaceExistingTexture(Cast<UTexture2D>(TextureSampleExpression->Texture.Get()), TextureType, ImageDimensions);
					TextureBuilder.Copy(*Baker.GetBakeResults(0)[0]);
					TextureBuilder.Commit();

					TextureSampleExpression->ConstCoordinate = UVChannel;

					MaterialExpressionTextureSamples.Add(TextureSampleExpression);
				}

				UpdateMaterials();
			}
		}

	private:

		UMaterialExpressionTextureSample* GetMaterialExpressionTextureSample(int32 IndexPrimvar) const
		{
			using namespace UE::Interchange;
			using namespace UE::Interchange::Materials;

			UMaterialExpressionTextureSample* MaterialExpressionTextureSample = nullptr;

			FString ShaderNodeTextureSampleUID;
			FactoryNode->GetStringAttribute(USD::Primvar::ShaderNodeTextureSample + FString::FromInt(IndexPrimvar), ShaderNodeTextureSampleUID);
			if (UInterchangeMaterialExpressionFactoryNode* TextureSampleExpressionFactoryNode = Cast<UInterchangeMaterialExpressionFactoryNode>(
					NodeContainer->GetFactoryNode(ShaderNodeTextureSampleUID)
				))
			{
				if (FString ExpressionPath;
					TextureSampleExpressionFactoryNode->GetStringAttribute(Factory::Expression::Path.ToString(), ExpressionPath))
				{
					MaterialExpressionTextureSample = Cast<UMaterialExpressionTextureSample>(FSoftObjectPath{ExpressionPath}.TryLoad());
				}
			}

			return MaterialExpressionTextureSample;
		}

		/** Create a mesh description based on the one from the StaticMesh, the StaticMesh will now hold a new UV set */
		FMeshDescription CreateMeshDescription()
		{
			FMeshDescription* MeshDescription = StaticMeshAsset->GetMeshDescription(0);
			FStaticMeshAttributes StaticMeshAttributes(*MeshDescription);
			TVertexInstanceAttributesRef<FVector2f> VertexInstanceUVs = StaticMeshAttributes.GetVertexInstanceUVs();

			if (AreUVsOverlapping(VertexInstanceUVs))
			{
				FStaticMeshOperations::FGenerateUVOptions Options;
				Options.UVMethod = FStaticMeshOperations::EGenerateUVMethod::Default;
				TArray<FVector2D> UVs;
				FStaticMeshOperations::GenerateUV(*MeshDescription, Options, UVs);
				FStaticMeshOperations::AddUVChannel(*MeshDescription);
				UVChannel = VertexInstanceUVs.GetNumChannels() - 1;

				for (const int32 VertexInstanceID : MeshDescription->VertexInstances().GetElementIDs())
				{
					VertexInstanceUVs.Set(VertexInstanceID, UVChannel, FVector2f{UVs[VertexInstanceID]});
				}
			}

			FMeshDescription MeshDescriptionPrimvar(*MeshDescription);
			return MeshDescriptionPrimvar;
		}

		void UpdateMaterials() const
		{
			TSet<UMaterial*> Materials;
			for (UMaterialExpressionTextureSample* TextureSampleExpression : MaterialExpressionTextureSamples)
			{
				Materials.FindOrAdd(TextureSampleExpression->Material);
				TextureSampleExpression->PostEditChange();
				TextureSampleExpression->Modify();
			}

			for (UMaterial* Material : Materials)
			{
				Material->PostEditChange();
				Material->ForceRecompileForRendering();
				Material->MarkPackageDirty();
			}
		}

		UE::Geometry::FTexture2DBuilder::ETextureType GetTextureType(UMaterialExpressionTextureSample* TextureSampleExpression)
		{
			using namespace UE::Geometry;
			switch (TextureSampleExpression->SamplerType)
			{
				case EMaterialSamplerType::SAMPLERTYPE_Color:
					return FTexture2DBuilder::ETextureType::Color;

				case EMaterialSamplerType::SAMPLERTYPE_Normal:
					return FTexture2DBuilder::ETextureType::NormalMap;

				default:
					return FTexture2DBuilder::ETextureType::ColorLinear;
			}
		}

		struct FUVKeyFunc : public BaseKeyFuncs<FVector2f, FVector2f>
		{
			static constexpr float Threshold = 0.00001;

			static FORCEINLINE KeyInitType GetSetKey(ElementInitType Element)
			{
				return Element;
			}

			static FORCEINLINE uint32 GetKeyHash(ElementInitType& Key)
			{
				int32 RoundedU = FMath::RoundToInt(Key.X / Threshold);
				int32 RoundedV = FMath::RoundToInt(Key.Y / Threshold);
				return HashCombine(GetTypeHash(RoundedU), GetTypeHash(RoundedV));
			}

			static FORCEINLINE bool Matches(ElementInitType A, ElementInitType B)
			{
				return FMath::IsNearlyEqual(A.X, B.X, Threshold) && FMath::IsNearlyEqual(A.Y, B.Y, Threshold);
			}
		};

		bool AreUVsOverlapping(const TVertexInstanceAttributesRef<FVector2f>& UVs)
		{
			FMeshDescription* MeshDecription = StaticMeshAsset->GetMeshDescription(0);
			TSet<FVector2f, FUVKeyFunc> UVSet;

			for (const FVertexInstanceID VertexInstanceID : MeshDecription->VertexInstances().GetElementIDs())
			{
				FVector2f UV = UVs.Get(VertexInstanceID);

				if (UVSet.Contains(UV))
				{
					UE_LOG(LogInterchangePipeline, Warning, TEXT("UVs are Overlapping"));
					return true;
				}

				UVSet.Add(UV);
			}

			return false;
		}

	private:

		const UInterchangeBaseNodeContainer* NodeContainer;
		const UInterchangeFactoryBaseNode* FactoryNode;
		UStaticMesh* StaticMeshAsset;
		TArray<UMaterialExpressionTextureSample*> MaterialExpressionTextureSamples;
		int32 UVChannel = 0;
	};
#endif	  // WITH_EDITORONLY_DATA
#endif	  // USE_USD_SDK
}	 // namespace UE::InterchangeUsdPipeline::Private

UInterchangeUsdPipeline::UInterchangeUsdPipeline()
	: GeometryPurpose((int32)(EUsdPurpose::Default | EUsdPurpose::Proxy | EUsdPurpose::Render | EUsdPurpose::Guide))
	, bImportPseudoRoot(true)
{
}

void UInterchangeUsdPipeline::ExecutePostFactoryPipeline(
	const UInterchangeBaseNodeContainer* BaseNodeContainer,
	const FString& NodeKey,
	UObject* CreatedAsset,
	bool bIsAReimport
)
{
#if USE_USD_SDK && WITH_EDITORONLY_DATA
	if (!BaseNodeContainer || !CreatedAsset)
	{
		return;
	}

	const UInterchangeFactoryBaseNode* FactoryNode = BaseNodeContainer->GetFactoryNode(NodeKey);
	if (!FactoryNode)
	{
		return;
	}

	if (UStaticMesh* StaticMeshAsset = Cast<UStaticMesh>(CreatedAsset))
	{
		using namespace UE::InterchangeUsdPipeline::Private;
		FUsdPrimvarBaker Baker(StaticMeshAsset, BaseNodeContainer, FactoryNode);
		Baker.Bake();
	}
#endif	  // USE_USD_SDK && WITH_EDITORONLY_DATA
}

void UInterchangeUsdPipeline::ExecutePipeline(
	UInterchangeBaseNodeContainer* NodeContainer,
	const TArray<UInterchangeSourceData*>& InSourceDatas,
	const FString& ContentBasePath
)
{
	using namespace UE::InterchangeUsdPipeline::Private;

	Super::ExecutePipeline(NodeContainer, InSourceDatas, ContentBasePath);

#if USE_USD_SDK
	if (!NodeContainer)
	{
		return;
	}

	DisableNodesBasedOnGeometryPurpose(*NodeContainer, (EUsdPurpose)GeometryPurpose);

	RepairMaterialInstanceFactoryNodes(*NodeContainer);

	ProcessVolumeNodes(*NodeContainer);

	if (!bImportPseudoRoot)
	{
		RemovePseudoRootFactoryNode(*NodeContainer);
	}

#if WITH_EDITORONLY_DATA
	AddPrimvarAttributesToFactoryNodes(NodeContainer);
#endif	  // WITH_EDITORONLY_DATA
#endif	  // USE_USD_SDK
}

bool UInterchangeUsdPipeline::CanExecuteOnAnyThread(EInterchangePipelineTask PipelineTask)
{
	// TODO: Only the volume node material handling needs to be on the game thread. Maybe that can be split into
	// a separate USDGameThreadPipeline?
	return false;
}
