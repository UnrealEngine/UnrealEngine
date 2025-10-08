// Copyright Epic Games, Inc. All Rights Reserved.

#include "UfbxMaterial.h"
#include "UfbxParser.h"

#include "UfbxConvert.h"

#include "InterchangeMaterialDefinitions.h"
#include "InterchangeMaterialInstanceNode.h"
#include "InterchangeTexture2DNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include "Fbx/InterchangeFbxMessages.h"

#include "Misc/Paths.h"

#if WITH_ENGINE
#include "Texture/InterchangeImageWrapperTranslator.h"
#endif

namespace UE::Interchange::Private
{

	namespace Inputs
	{
		///PostFixes
		namespace PostFix
		{
			const FString Color_RGB = TEXT("_RGB");
			const FString Color_A = TEXT("_A");

			const FString TexCoord = TEXT("_TexCoord");

			const FString OffsetX = TEXT("_Offset_X");
			const FString OffsetY = TEXT("_Offset_Y");
			const FString ScaleX = TEXT("_Scale_X");
			const FString ScaleY = TEXT("_Scale_Y");

			const FString OffsetScale = TEXT("_OffsetScale");

			const FString Rotation = TEXT("_Rotation");

			const FString TilingMethod = TEXT("_TilingMethod");
		}
	}

	class  FMaterialMapConverter
	{
	public:
		explicit FMaterialMapConverter(FUfbxParser& InParser, UInterchangeBaseNodeContainer& InNodeContainer, UInterchangeBaseNode& InMaterialInstance)
			: Parser(InParser)
			, NodeContainer(InNodeContainer)
			, MaterialInstance(InMaterialInstance)
		{
		}

		FString FindTextureFile(const ufbx_texture& Texture)
		{
			// #ufbx_todo: maybe just for each of "filename" always check absolute/relative? Just need to decide on the order...

			FString TextureFilepath = Convert::ToUnrealString(Texture.absolute_filename);
			FPaths::NormalizeFilename(TextureFilepath);
			if(FPaths::FileExists(TextureFilepath))
			{
				return TextureFilepath;
			}
			FString FileBasePath = FPaths::GetPath(Parser.SourceFilename);

			FString RelativeToFBXTextureFilepath = FileBasePath / Convert::ToUnrealString(Texture.relative_filename);
			FPaths::NormalizeFilename(RelativeToFBXTextureFilepath);
			if( FPaths::FileExists(RelativeToFBXTextureFilepath) )
			{
				return RelativeToFBXTextureFilepath;
			}

			FString FilenameToFBXTextureFilepath = FileBasePath / Convert::ToUnrealString(Texture.filename);
			FPaths::NormalizeFilename(FilenameToFBXTextureFilepath);
			if( FPaths::FileExists(FilenameToFBXTextureFilepath) )
			{
				return FilenameToFBXTextureFilepath;
			}

			// Some fbx files do not store the actual absolute filename as absolute and it is actually relative.  Try to get it relative to the FBX file we are importing
			FString AbsoluteAsRelativeToFBXTextureFilepath = FileBasePath / Convert::ToUnrealString(Texture.absolute_filename);
			FPaths::NormalizeFilename(AbsoluteAsRelativeToFBXTextureFilepath );
			if( FPaths::FileExists(AbsoluteAsRelativeToFBXTextureFilepath ) )
			{
				return AbsoluteAsRelativeToFBXTextureFilepath ;
			}

			if (TextureFilepath.IsEmpty())
			{
				// Make a name so it could be used as a key or in a message
				return FString::Printf(TEXT("Texture_%d"), Texture.element_id);
			}
			return TextureFilepath;
		}

		const UInterchangeTexture2DNode* CreateTexture2DNode(const ufbx_texture& Texture)
		{
			const FString TextureFilename = FindTextureFile(Texture);
			if (TextureFilename.IsEmpty() || !FPaths::FileExists(TextureFilename))
			{
				if (!GIsAutomationTesting)
				{
					UInterchangeResultTextureDisplay_TextureFileDoNotExist* Message = Parser.AddMessage<UInterchangeResultTextureDisplay_TextureFileDoNotExist>();
					Message->TextureName = TextureFilename;
					Message->MaterialName = MaterialInstance.GetDisplayLabel();
				}

				return nullptr;
			}
			return CreateTexture2DNode(TextureFilename);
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

		FUfbxParser& Parser;
		UInterchangeBaseNodeContainer& NodeContainer;
		UInterchangeBaseNode& MaterialInstance;
	};

	UInterchangeMaterialInstanceNode* CreateMaterialInstanceNode(UInterchangeBaseNodeContainer& NodeContainer, const FString& NodeUID, const FString& NodeLabel)
	{
		UInterchangeMaterialInstanceNode* MaterialInstanceNode = NewObject<UInterchangeMaterialInstanceNode>(&NodeContainer);
		NodeContainer.SetupNode(MaterialInstanceNode, NodeUID, NodeLabel, EInterchangeNodeContainerType::TranslatedAsset);

		return MaterialInstanceNode;
	}

	void FUfbxMaterial::AddMaterials(UInterchangeBaseNodeContainer& NodeContainer)
	{
		using namespace UE::Interchange::Materials;

		for (ufbx_material* Material : Parser.Scene->materials)
		{
			FString MaterialLabel = Parser.GetMaterialLabel(*Material).ToString();
			
			FString MaterialUid = Parser.GetMaterialUid(*Material);
			UInterchangeMaterialInstanceNode* MaterialInstanceNode = CreateMaterialInstanceNode(NodeContainer, MaterialUid, MaterialLabel);

			// WithUVTransform
			bool bHasUVTransform = false;
			// "/InterchangeAssets/Materials/PhongSurfaceMaterial.PhongSurfaceMaterial
			FString ParentMaterial{ TEXT("PhongSurfaceMaterial") };

			FMaterialMapConverter MaterialMapConverter(Parser, NodeContainer, *MaterialInstanceNode);
			
			auto SetColorFromMap = [&MaterialInstanceNode](FName InputName, const ufbx_material_map& Map, float Factor, TFunctionRef<bool(const FLinearColor&)> Filter = [](const FLinearColor&){return true;})
			{
				if (Map.value_components >=3)
				{
					const FString InputAttributeKey = InputName.ToString();
					FLinearColor PropertyValue(Convert::ConvertVec4(Map.value_vec4) * Factor);
					if (Filter(PropertyValue))
					{
						MaterialInstanceNode->AddVectorParameterValue(InputAttributeKey, PropertyValue);
					}
				}
			};

			auto SetScalarFromMap = [&MaterialInstanceNode](FName InputName, const ufbx_material_map& Map, float Factor)
			{
				const FString InputAttributeKey = InputName.ToString();
				float PropertyValue(Map.value_real);
				MaterialInstanceNode->AddScalarParameterValue(InputAttributeKey, PropertyValue);
			};

			auto SetTextureFromMap = [&MaterialInstanceNode, &MaterialMapConverter, &bHasUVTransform](FName InputName, const ufbx_material_map& Map, float Factor) -> bool
			{
				const ufbx_texture* Texture = Map.texture_enabled ? Map.texture : nullptr;
				if (!Texture)
				{
					return false;	
				}

				const UInterchangeTexture2DNode* TextureNode = MaterialMapConverter.CreateTexture2DNode(*Texture);

				if (!TextureNode)
				{
					return false;
				}

				MaterialInstanceNode->AddTextureParameterValue(InputName.ToString() + TEXT("Map"), TextureNode->GetUniqueID());

				// #ufbx_todo: FBX parser used MapWeight 1 and multiplied although there was Factor provided. Why?
				MaterialInstanceNode->AddScalarParameterValue(InputName.ToString() + TEXT("MapWeight"), Factor);

				if (Texture->has_uv_transform)
				{
					bHasUVTransform = true;
					const ufbx_transform& UVTransform = Texture->uv_transform;
					FVector4f OffsetScale(
						UVTransform.translation.x, UVTransform.translation.y, 
						UVTransform.scale.x, UVTransform.scale.y);
					MaterialInstanceNode->AddVectorParameterValue(InputName.ToString() + TEXT("Map") + Inputs::PostFix::OffsetScale, OffsetScale);

					FString RotationParameterName = InputName.ToString() + TEXT("Map") + Inputs::PostFix::Rotation;
					Math::TVector<double> AttributeValue = Convert::ConvertQuat(UVTransform.rotation).Euler();
					MaterialInstanceNode->AddScalarParameterValue(RotationParameterName, FMath::DegreesToRadians(AttributeValue.Z));
				}

				return true;
			};

			bool bHasInput = false;

			// Diffuse
			if (Material->fbx.diffuse_color.has_value)
			{
				FName InputName = Phong::Parameters::DiffuseColor;
				const float Factor = Material->fbx.diffuse_factor.value_real;
				const ufbx_material_map& Map = Material->fbx.diffuse_color;

				if (!SetTextureFromMap(InputName, Map, Factor))
				{
					SetColorFromMap(InputName, Map, Factor);
				}

				bHasInput = true;
			}

			// Ambient
			if (Material->fbx.ambient_color.has_value)
			{
				FName InputName = Phong::Parameters::AmbientColor;
				const float Factor = Material->fbx.ambient_factor.value_real;
				const ufbx_material_map& Map = Material->fbx.ambient_color;

				if (!SetTextureFromMap(InputName, Map, Factor))
				{
					SetColorFromMap(InputName, Map, Factor);
				}

				bHasInput = true;
			}
			
			// Emissive
			if (Material->fbx.emission_color.has_value)
			{
				const FName InputName = Phong::Parameters::EmissiveColor;
				const float Factor = Material->fbx.emission_factor.value_real;
				const ufbx_material_map& Map = Material->fbx.emission_color;

				if (!SetTextureFromMap(InputName, Map, Factor))
				{
					SetColorFromMap(InputName, Map, Factor, [](const FLinearColor& Color) { return !Color.IsAlmostBlack(); });
				}

				bHasInput = true;
			}

			// if it has no specular no shininess then just take a Lambert material
			bool bIsPhong = false;

			// Specular
			if (Material->fbx.specular_color.has_value)
			{
				const FName InputName = Phong::Parameters::SpecularColor;
				const float Factor = Material->fbx.specular_factor.value_real;
				const ufbx_material_map& Map = Material->fbx.specular_color;

				if (!SetTextureFromMap(InputName, Map, Factor))
				{
					SetColorFromMap(InputName, Map, Factor);
				}

				bHasInput = true;
				bIsPhong = true;
			}

			// Shininess
			if (Material->fbx.specular_exponent.has_value)
			{
				const FName InputName = Phong::Parameters::Shininess;
				const float Factor = Material->fbx.specular_exponent.value_real;
				const ufbx_material_map& Map = Material->fbx.specular_exponent;

				if (!SetTextureFromMap(InputName, Map, Factor))
				{
					SetScalarFromMap(InputName, Map, Factor);
				}

				bHasInput = true;
				bIsPhong = true;
			}

			if (Material->fbx.normal_map.has_value)
			{
				if (SetTextureFromMap(Phong::Parameters::Normal, Material->fbx.normal_map, Material->fbx.normal_map.value_real))
				{
					bHasInput = true;
				}
				else
				{
					if (SetTextureFromMap(Phong::Parameters::Normal, Material->fbx.bump, Material->fbx.bump.value_real))
					{
						MaterialInstanceNode->AddStaticSwitchParameterValue(TEXT("bHasBump"), true);
						bHasInput = true;
					}
				}
			}

			if (!bIsPhong)
			{
				ParentMaterial = TEXT("LambertSurfaceMaterial");
			}

			// Opacity
			// Connect only if transparency is either a texture or different from 0.f
			// Check fbx.transparency first...
			if (Material->fbx.transparency_color.has_value || Material->fbx.transparency_factor.has_value)
			{
				FName InputName = Phong::Parameters::Opacity;
				const ufbx_material_map& Map = Material->fbx.transparency_color;
				const ufbx_material_map& FactorMap = Material->fbx.transparency_factor;
				const float Factor = FactorMap.value_real;

				// #ufbx_todo: note - 'transparency' texture in not inverted when setting as opacity, this is same behavior as was done for FBX SDK import

				// The texture is hooked to the OpacityMask when transparency is with a texture
				bool bIsMask = Map.value_int == 0;

				if (bIsMask)
				{
					InputName = Phong::Parameters::OpacityMask;								
				}

				if (SetTextureFromMap(InputName, Map, Factor))
				{
					if (bIsMask)
					{
						ParentMaterial = TEXT("PhongSurfaceMaskMaterial");
					}
					else
					{
						ParentMaterial = TEXT("PhongSurfaceTranslucentMaterial");
					}

					bHasInput = true;
				}
				else
				{
					const float OpacityScalar = 1.f - Factor*Material->fbx.transparency_color.value_real;
					if (OpacityScalar+UE_KINDA_SMALL_NUMBER < 1.f)
					{
						ParentMaterial = TEXT("PhongSurfaceTranslucentMaterial");
						MaterialInstanceNode->AddScalarParameterValue(Phong::Parameters::Opacity.ToString(), OpacityScalar);
						bHasInput = true;
					}
				}
			}

			// If no valid property found, create a material anyway
			TArray<FString> InputNames;
			if (!bHasInput)
			{
				FLinearColor BaseColor;
				BaseColor.R = 0.7f;
				BaseColor.G = 0.7f;
				BaseColor.B = 0.7f;

				const FString InputValueKey = Phong::Parameters::DiffuseColor.ToString();
				MaterialInstanceNode->AddVectorParameterValue(InputValueKey, BaseColor);
			}

			// #ufbx_todo: ProcessCustomAttributes(Parser, SurfaceMaterial, MaterialInstanceNode);

			for (const ufbx_prop& Prop : Material->props.props)
			{
				if (Prop.flags & UFBX_PROP_FLAG_USER_DEFINED)
				{
					Parser.ConvertProperty(Prop, MaterialInstanceNode);
				}
			}

			if (bHasUVTransform)
			{
				ParentMaterial += "WithUVTransform";
			}

			MaterialInstanceNode->SetCustomParent(FString(TEXT("/InterchangeAssets/Materials"))/ParentMaterial + TEXT(".") + ParentMaterial);
		}
	}
}
