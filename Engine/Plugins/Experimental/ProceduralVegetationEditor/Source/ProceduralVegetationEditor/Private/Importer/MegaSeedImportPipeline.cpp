// Copyright Epic Games, Inc. All Rights Reserved.

#include "MegaSeedImportPipeline.h"

#include "InterchangeMaterialFactoryNode.h"
#include "InterchangeStaticMeshFactoryNode.h"
#include "InterchangeTextureFactoryNode.h"
#include "RenderUtils.h"

#include "Serialization/JsonSerializer.h"

UMegaSeedImportPipeline::UMegaSeedImportPipeline()
{}

void UMegaSeedImportPipeline::ExecutePipeline(
	UInterchangeBaseNodeContainer* NodeContainer,
	const TArray<UInterchangeSourceData*>& SourceDatas,
	const FString& ContentBasePath
)
{
	Super::ExecutePipeline(NodeContainer, SourceDatas, ContentBasePath);

	BaseNodeContainer = NodeContainer;

	const UInterchangeSourceData* const* GltfSourceData = SourceDatas.FindByPredicate(
		[](const UInterchangeSourceData* SourceData)
			{
				return FPaths::GetExtension(SourceData->GetFilename()) == "gltf";
			}
	);
	if (!GltfSourceData)
	{
		return;
	}

	if (!LoadGltfSource((*GltfSourceData)->GetFilename()))
	{
		return;
	}

	TextureFactoryNodes = GetNodesOfType<UInterchangeTextureFactoryNode>();
	MaterialInstanceFactoryNodes = GetNodesOfType<UInterchangeMaterialInstanceFactoryNode>();
	StaticMeshFactoryNodes = GetNodesOfType<UInterchangeStaticMeshFactoryNode>();

	for (const TObjectPtr<UInterchangeStaticMeshFactoryNode>& StaticMeshFactoryNode : StaticMeshFactoryNodes)
	{
		static const FString AttrKey = "Nanite_Shape_Preservation";

		static const bool bAllowNaniteFoliage = NaniteVoxelsSupported();

		StaticMeshFactoryNode->SetAttribute(AttrKey,
			static_cast<uint8>(bAllowNaniteFoliage ? ENaniteShapePreservation::Voxelize : ENaniteShapePreservation::PreserveArea));
		StaticMeshFactoryNode->AddApplyAndFillDelegates<uint8>(
			AttrKey,
			StaticMeshFactoryNode->GetObjectClass(),
			"NaniteSettings.ShapePreservation"
		);
	}

	const TArray<TSharedPtr<FJsonValue>>& Images = GltfJson->GetArrayField(TEXT("images"));
	for (const TSharedPtr<FJsonValue>& Image : Images)
	{
		const TSharedPtr<FJsonObject>& Texture = Image->AsObject();
		const FString TextureName = Texture->GetStringField(TEXT("name"));
		TObjectPtr<UInterchangeTextureFactoryNode> TextureFactoryNode = FindTextureFactoryNodeByName(TextureName);
		if (TextureFactoryNode == nullptr)
		{
			return;
		}

		TextureFactoryNode->SetCustomVirtualTextureStreaming(true);

		if (const TSharedPtr<FJsonObject>* TextureExtras; Texture->TryGetObjectField(TEXT("extras"), TextureExtras))
		{
			if (FString CompressionSettings; (*TextureExtras)->TryGetStringField(TEXT("compression"), CompressionSettings))
			{
				if (CompressionSettings == "mask")
					TextureFactoryNode->SetCustomCompressionSettings(TC_Masks);
				else if (CompressionSettings == "displacement" || CompressionSettings == "alpha")
					TextureFactoryNode->SetCustomCompressionSettings(TC_Alpha);
			}
			if (FString TextureSlot; (*TextureExtras)->TryGetStringField(TEXT("textureSlot"), TextureSlot))
			{
				int32 MaterialIndex = 0;
				(*TextureExtras)->TryGetNumberField(TEXT("materialIndex"), MaterialIndex);
				if (const TSharedPtr<FJsonObject>* MaterialObject = GetMaterialAtIndex(MaterialIndex))
				{
					const FString MaterialName = (*MaterialObject)->GetStringField(TEXT("name"));
					if (UInterchangeMaterialInstanceFactoryNode* MaterialInstanceFactoryNode = FindMaterialInstanceFactoryNodeByName(MaterialName))
					{
						const FString ParameterName = UInterchangeShaderPortsAPI::MakeInputValueKey(TextureSlot);
						const FString TextureFactoryUid = TextureFactoryNode->GetUniqueID();
						MaterialInstanceFactoryNode->AddStringAttribute(ParameterName, TextureFactoryUid);
						MaterialInstanceFactoryNode->AddFactoryDependencyUid(TextureFactoryUid);
					}
				}
			}
		}
	}


	const TArray<TSharedPtr<FJsonValue>>& GltfMaterials = GltfJson->GetArrayField(TEXT("materials"));
	for (const TSharedPtr<FJsonValue>& GltfMaterial : GltfMaterials)
	{
		const TSharedPtr<FJsonObject>& MaterialObject = GltfMaterial->AsObject();
		const FString& MaterialName = MaterialObject->GetStringField(TEXT("name"));
		if (const TSharedPtr<FJsonObject>* MaterialExtras; MaterialObject->TryGetObjectField(TEXT("extras"), MaterialExtras))
		{
			UInterchangeMaterialInstanceFactoryNode* const& MaterialInstanceFactoryNode = FindMaterialInstanceFactoryNodeByName(MaterialName);
			if (FString MaterialType; (*MaterialExtras)->TryGetStringField(TEXT("type"), MaterialType))
			{
				if (MaterialType == "foliage")
				{
					const FString FoliageParentMaterial =
						"/ProceduralVegetationEditor/SampleTrees/MSPresets/MS_Foliage_Material_FAB_VT_V1/MasterMaterials/MA_Foliage_Trees.MA_Foliage_Trees";
					MaterialInstanceFactoryNode->SetCustomParent(FoliageParentMaterial);
				}
				else if (MaterialType == "trunk" || MaterialType == "bark")
				{
					const FString BarkParentMaterial =
						"/ProceduralVegetationEditor/SampleTrees/MSPresets/MS_Foliage_Material_FAB_VT_V1/MasterMaterials/MA_Foliage_Trees.MA_Foliage_Trees";
					MaterialInstanceFactoryNode->SetCustomParent(BarkParentMaterial);
				}
			}

			if (const TSharedPtr<FJsonObject>* CustomProperties; (*MaterialExtras)->TryGetObjectField(TEXT("properties"), CustomProperties))
			{
				if (EBlendMode BlendMode; (*CustomProperties)->TryGetNumberField(TEXT("blend_mode"), reinterpret_cast<int&>(BlendMode)))
				{
					static const FString BlendModeOverrideAttrKey = "MegaSeed_BlendModeOverride";
					static const FString BlendModeValueAttrKey = "MegaSeed_BlendModeValue";

					MaterialInstanceFactoryNode->SetAttribute(BlendModeOverrideAttrKey, true);
					MaterialInstanceFactoryNode->AddApplyAndFillDelegates<bool>(
						BlendModeOverrideAttrKey,
						MaterialInstanceFactoryNode->GetObjectClass(),
						"BasePropertyOverrides.bOverride_BlendMode"
					);
					MaterialInstanceFactoryNode->SetAttribute(BlendModeValueAttrKey, static_cast<int>(BlendMode));
					MaterialInstanceFactoryNode->AddApplyAndFillDelegates<int>(
						BlendModeValueAttrKey,
						MaterialInstanceFactoryNode->GetObjectClass(),
						"BasePropertyOverrides.BlendMode"
					);
				}
			}

			const TArray<TSharedPtr<FJsonValue>>* CustomParams;
			if (!(*MaterialExtras)->TryGetArrayField(TEXT("params"), CustomParams))
			{
				continue;
			}

			for (const TSharedPtr<FJsonValue>& Param : *CustomParams)
			{
				if (Param->Type != EJson::Object)
					continue;

				const TSharedPtr<FJsonObject>& ParamObject = Param->AsObject();
				const FString Name = ParamObject->GetStringField(TEXT("Name"));
				const TSharedPtr<FJsonValue> Value = ParamObject->TryGetField(TEXT("Value"));

				const FString ParameterName = UInterchangeShaderPortsAPI::MakeInputValueKey(Name);
				if (Value->Type == EJson::Boolean)
				{
					MaterialInstanceFactoryNode->AddBooleanAttribute(ParameterName, Value->AsBool());
				}
				else if (Value->Type == EJson::Number)
				{
					MaterialInstanceFactoryNode->AddFloatAttribute(ParameterName, Value->AsNumber());
				}
				else if (Value->Type == EJson::Array)
				{
					const TArray<TSharedPtr<FJsonValue>>& ArrayValue = Value->AsArray();
					if (ArrayValue.Num() >= 4)
					{
						MaterialInstanceFactoryNode->AddLinearColorAttribute(
							ParameterName,
							FLinearColor(
								ArrayValue[0]->AsNumber(),
								ArrayValue[1]->AsNumber(),
								ArrayValue[2]->AsNumber(),
								ArrayValue[3]->AsNumber()
							)
						);
					}
				}
			}
		}
	}
}

bool UMegaSeedImportPipeline::LoadGltfSource(const FString& SourceFile)
{
	if (FString GltfFileData; FFileHelper::LoadFileToString(GltfFileData, *SourceFile))
	{
		GltfJson = MakeShareable(new FJsonObject);
		return FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(GltfFileData), GltfJson);
	}
	return false;
}

const TSharedPtr<FJsonObject>* UMegaSeedImportPipeline::GetMaterialAtIndex(uint32 Index) const
{
	TSharedPtr<FJsonObject>* Material = nullptr;
	const TArray<TSharedPtr<FJsonValue>> Materials = GltfJson->GetArrayField(TEXT("materials"));
	if (Materials.IsValidIndex(Index))
	{
		Materials[Index]->TryGetObject(Material);
	}
	return Material;
}

TObjectPtr<UInterchangeTextureFactoryNode> UMegaSeedImportPipeline::FindTextureFactoryNodeByName(const FString& DisplayName) const
{
	const TObjectPtr<UInterchangeTextureFactoryNode>* FoundNode = TextureFactoryNodes.FindByPredicate(
		[&DisplayName](const TObjectPtr<UInterchangeTextureFactoryNode>& Node)
			{
				return Node->GetDisplayLabel() == DisplayName;
			}
	);
	return FoundNode ? *FoundNode : nullptr;
}

TObjectPtr<UInterchangeMaterialInstanceFactoryNode> UMegaSeedImportPipeline::FindMaterialInstanceFactoryNodeByName(const FString& DisplayName) const
{
	const TObjectPtr<UInterchangeMaterialInstanceFactoryNode>* FoundNode = MaterialInstanceFactoryNodes.FindByPredicate(
		[&DisplayName](const TObjectPtr<UInterchangeMaterialInstanceFactoryNode>& Node)
			{
				return Node->GetDisplayLabel() == DisplayName;
			}
	);
	return FoundNode ? *FoundNode : nullptr;
}
