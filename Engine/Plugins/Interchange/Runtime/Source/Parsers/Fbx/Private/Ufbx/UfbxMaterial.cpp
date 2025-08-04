// Copyright Epic Games, Inc. All Rights Reserved.

#include "UfbxMaterial.h"
#include "UfbxParser.h"

#include "UfbxConvert.h"

#include "InterchangeMaterialDefinitions.h"
#include "InterchangeShaderGraphNode.h"
#include "InterchangeTexture2DNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include "Fbx/InterchangeFbxMessages.h"

#include "Misc/Paths.h"

#if WITH_ENGINE
#include "Texture/InterchangeImageWrapperTranslator.h"
#endif

namespace UE::Interchange::Private
{
	class  FMaterialMapConverter
	{
	public:
		explicit FMaterialMapConverter(FUfbxParser& InParser, UInterchangeBaseNodeContainer& InNodeContainer, UInterchangeShaderGraphNode& InShaderGraphNode)
			: Parser(InParser)
			, NodeContainer(InNodeContainer)
			, ShaderGraphNode(InShaderGraphNode)
		{
		}

		UInterchangeShaderNode* CreateTextureSampler(FName InputName, ufbx_texture* Texture)
		{
			using namespace UE::Interchange::Materials;

			const FString TextureFilename = [this, Texture]
			{
				FString TextureFilepath = Convert::ToUnrealString(Texture->absolute_filename);
				FPaths::NormalizeFilename(TextureFilepath);
				if(FPaths::FileExists(TextureFilepath))
				{
					return TextureFilepath;
				}
				FString FileBasePath = FPaths::GetPath(Parser.SourceFilename);

				FString RelativeToFBXTextureFilepath = FileBasePath / Convert::ToUnrealString(Texture->relative_filename);
				FPaths::NormalizeFilename(RelativeToFBXTextureFilepath);
				if( FPaths::FileExists(RelativeToFBXTextureFilepath) )
				{
					return RelativeToFBXTextureFilepath;
				}

				// Some fbx files do not store the actual absolute filename as absolute and it is actually relative.  Try to get it relative to the FBX file we are importing
				FString AbsoluteAsRelativeToFBXTextureFilepath = Convert::ToUnrealString(Texture->filename);
				FPaths::NormalizeFilename(AbsoluteAsRelativeToFBXTextureFilepath );
				if( FPaths::FileExists(AbsoluteAsRelativeToFBXTextureFilepath ) )
				{
					return AbsoluteAsRelativeToFBXTextureFilepath ;
				}

				if (TextureFilepath.IsEmpty())
				{
					// Make a name so it could be used as a key or in a message
					return FString::Printf(TEXT("Texture_%d"), Texture->element_id);
				}
				return TextureFilepath;
			}();

			const FString NodeName = TEXT("Sampler_") + InputName.ToString() + TEXT("Map");

			FString ShaderUniqueID = ShaderGraphNode.GetUniqueID();
			const FString SamplerNodeUid = UInterchangeShaderNode::MakeNodeUid(NodeName, ShaderUniqueID);

			// #ufbx_todo: ??
			// if (const UInterchangeShaderNode* SamplerNode = Cast<UInterchangeShaderNode>(NodeContainer.GetNode(SamplerNodeUid)))
			// {
			// 	return SamplerNode;
			// }

			UInterchangeShaderNode* TextureSampleShader = UInterchangeShaderNode::Create(&NodeContainer, NodeName, ShaderUniqueID);
			TextureSampleShader->SetDisplayLabel(InputName.ToString());
			TextureSampleShader->SetCustomShaderType(Standard::Nodes::TextureSample::Name.ToString());

			// Return incomplete texture sampler if texture file does not exist
			if (TextureFilename.IsEmpty() || !FPaths::FileExists(TextureFilename))
			{
				if (Texture->content.data && Texture->content.size > 0)
				{
#if WITH_ENGINE
					Parser.PayloadContexts.Add(TextureFilename, FPayloadContext(FPayloadContext::Element, Texture->element_id));
#endif
				}
				else
				{
					if(!GIsAutomationTesting)
					{
						UInterchangeResultTextureDisplay_TextureFileDoNotExist* Message = Parser.AddMessage<UInterchangeResultTextureDisplay_TextureFileDoNotExist>();
						Message->TextureName = TextureFilename;
						Message->MaterialName = ShaderGraphNode.GetDisplayLabel();
					}
					return TextureSampleShader;
				}
			}

			const UInterchangeTexture2DNode* TextureNode = CreateTexture2DNode(TextureFilename);

			TextureSampleShader->AddStringAttribute(UInterchangeShaderPortsAPI::MakeInputValueKey(Standard::Nodes::TextureSample::Inputs::Texture.ToString()), TextureNode->GetUniqueID());

			if (Texture->has_uv_transform)
			{
				
				UInterchangeShaderNode* TextureCoordinateShader = UInterchangeShaderNode::Create(&NodeContainer, InputName.ToString() + TEXT("_Coordinate"), ShaderUniqueID);
				TextureCoordinateShader->SetCustomShaderType(Standard::Nodes::TextureCoordinate::Name.ToString());

				TextureCoordinateShader->AddFloatAttribute(UInterchangeShaderPortsAPI::MakeInputValueKey(Standard::Nodes::TextureCoordinate::Inputs::UTiling.ToString()), (float)Texture->uv_transform.scale.x);
				TextureCoordinateShader->AddFloatAttribute(UInterchangeShaderPortsAPI::MakeInputValueKey(Standard::Nodes::TextureCoordinate::Inputs::VTiling.ToString()), (float)Texture->uv_transform.scale.y);

				UInterchangeShaderPortsAPI::ConnectDefaultOuputToInput(TextureSampleShader, Standard::Nodes::TextureSample::Inputs::Coordinates.ToString(), TextureCoordinateShader->GetUniqueID());
			}

			return TextureSampleShader;
		}

		// Expected normalized full path for existing file textures
		const UInterchangeTexture2DNode* CreateTexture2DNode(const FString& TextureFilePath)
		{
			const FString TextureName = FPaths::GetBaseFilename(TextureFilePath);
			const FString TextureNodeID = UInterchangeTextureNode::MakeNodeUid(TextureName);

			if (const UInterchangeTexture2DNode* TextureNode = Cast<const UInterchangeTexture2DNode>(NodeContainer.GetNode(TextureNodeID)))
			{
				return TextureNode;
			}

			UInterchangeTexture2DNode* NewTextureNode = UInterchangeTexture2DNode::Create(&NodeContainer, TextureNodeID);
			NewTextureNode->SetDisplayLabel(TextureName);

			//All texture translator expect a file as the payload key
			NewTextureNode->SetPayLoadKey(TextureFilePath);

			return NewTextureNode;
		}


		void ConvertMaterialMap(FName InputName, const ufbx_material_map& MaterialMap)
		{
			if (MaterialMap.has_value)
			{
				if (!MaterialMap.texture || !MaterialMap.texture_enabled)
				{
					const FString InputAttributeKey = UInterchangeShaderPortsAPI::MakeInputValueKey(InputName.ToString());

					if (MaterialMap.value_components == 4)
					{
						// #ufbx_todo: converter utils
						FLinearColor PropertyValue(Convert::ConvertVec4(MaterialMap.value_vec4));
						ShaderGraphNode.AddLinearColorAttribute(InputAttributeKey, PropertyValue);
					}
					else if (MaterialMap.value_components == 3)
					{
						// #ufbx_todo: converter utils
						FLinearColor PropertyValue(Convert::ConvertVec3(MaterialMap.value_vec3));
						ShaderGraphNode.AddLinearColorAttribute(InputAttributeKey, PropertyValue);
					}
					else if (MaterialMap.value_components == 1)
					{
						ShaderGraphNode.AddDoubleAttribute(InputAttributeKey, MaterialMap.value_real);
					}
				}
				else
				{
					if (const UInterchangeShaderNode* TextureSampleShader = CreateTextureSampler(InputName, MaterialMap.texture))
					{
						// #ufbx_todo: lerp etc
						UInterchangeShaderNode* NodeToConnectTo = &ShaderGraphNode;
						FString InputToConnectTo = InputName.ToString();

						UInterchangeShaderPortsAPI::ConnectDefaultOuputToInput(NodeToConnectTo, InputToConnectTo, TextureSampleShader->GetUniqueID());
					}
				}
			}
		};

		FUfbxParser& Parser;
		UInterchangeBaseNodeContainer& NodeContainer;
		UInterchangeShaderGraphNode& ShaderGraphNode;
	};

	void FUfbxMaterial::AddMaterials(UInterchangeBaseNodeContainer& NodeContainer)
	{
		for (ufbx_material* Material : Parser.Scene->materials)
		{
			// #ufbx_todo: Uid in FFbxMaterial parser is made from sanitized name
			// but two different materials  might happen to have same name AFTER sanitation.
			// SO material name shoul dbe made unique for this case. E.g. by adding number after name string.
			// This means that we need to memoize mapping of material to this generated name to assign proper names to meshes
			// FString MaterialName = Parser.GetFbxHelper()->GetFbxObjectName(SurfaceMaterial);
			// FString NodeUid = TEXT("\\Material\\") + MaterialName;

			FString MaterialName = Parser.GetMaterialName(*Material).ToString();
			
			// InterchangeShaderGraphNode if not 'Node of a ShaderGraph' but rather '(Interchange)Node which is a ShaderGraph'
			UInterchangeShaderGraphNode* ShaderGraphNode = UInterchangeShaderGraphNode::Create(&NodeContainer, MaterialName);

			using namespace UE::Interchange::Materials;
			FMaterialMapConverter MaterialMapConverter(Parser, NodeContainer, *ShaderGraphNode);

			MaterialMapConverter.ConvertMaterialMap(PBRMR::Parameters::BaseColor, Material->pbr.base_color);
			MaterialMapConverter.ConvertMaterialMap(PBRMR::Parameters::Metallic, Material->pbr.metalness);
			MaterialMapConverter.ConvertMaterialMap(PBRMR::Parameters::Specular, Material->pbr.specular_factor);
			MaterialMapConverter.ConvertMaterialMap(PBRMR::Parameters::Roughness, Material->pbr.roughness);
		}
	}
}
