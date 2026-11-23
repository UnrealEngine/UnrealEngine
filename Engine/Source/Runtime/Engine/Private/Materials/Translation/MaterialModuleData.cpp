// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/Translation/MaterialModuleData.h"

#if WITH_EDITOR

#include "Engine/TextureCollection.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialInterface.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRValues.h"
#include "ParameterCollection.h"
#include "RenderUtils.h"

FMaterialModuleData& FMaterialModuleData::Get(MIR::FModule& Module)
{
	return Module.UserData().GetOrSetNew<FMaterialModuleData>();
}

const FMaterialModuleData& FMaterialModuleData::Get(const MIR::FModule& Module)
{
	const FMaterialModuleData* Data = Module.UserData().Get<FMaterialModuleData>();
	check(Data);
	return *Data;
}

int32 FMaterialModuleData::FindTextureIndex(UObject* Texture) const
{
	if (OwnedReferencedTextures)
	{
		return OwnedReferencedTextures->Textures.Find(Texture);
	}
	return MaterialInterface->GetDefaultTextureIdx(Texture);
}

int32 FMaterialModuleData::FindTextureCollectionIndex(UTextureCollection* TextureCollection) const
{
	if (OwnedReferencedTextures)
	{
		return OwnedReferencedTextures->TextureCollections.Find(TextureCollection);
	}
	return MaterialInterface->GetReferencedTextureCollections().Find(TextureCollection);
}

int32 FMaterialModuleData::ResolveTextureIndex(UObject* Texture)
{
	if (OwnedReferencedTextures)
	{
		return OwnedReferencedTextures->FindOrAddTexture(Texture);
	}
	return FindTextureIndex(Texture);
}

int32 FMaterialModuleData::ResolveTextureCollectionIndex(UTextureCollection* TextureCollection)
{
	if (OwnedReferencedTextures)
	{
		return OwnedReferencedTextures->FindOrAddTextureCollection(TextureCollection);
	}
	return FindTextureCollectionIndex(TextureCollection);
}

bool FMaterialModuleData::IsMaterialPropertyUsed(EMaterialProperty Property) const
{
	return PropertyValues[Property] && !PropertyValues[Property]->EqualsConstant(FMaterialAttributeDefinitionMap::GetDefaultValue(Property));
}

bool FMaterialModuleData::IsFullyRough() const
{
	const MIR::FValue* Value = PropertyValues[MP_Roughness];
	return Value && Value->AreAllExactlyOne();
}

FMaterialShadingModelField FMaterialModuleParams::GetPlatformShadingModels() const
{
	if (PreviewExpression)
	{
		return MSM_Unlit;
	}
	FMaterialShadingModelField Result = ShadingModels;
	UMaterialInterface::FilterOutPlatformShadingModels(ShaderPlatform, Result);
	return Result;
}

void FMaterialModuleData::AddShadingModel(EMaterialShadingModel ShadingModel)
{
	ShadingModelsFromCompilation.AddShadingModel(ShadingModel);

	// Platforms without per-pixel shading model support compile a single permutation, so keep only one model.
	if (!AllowPerPixelShadingModels(ShaderPlatform) && ShadingModelsFromCompilation.CountShadingModels() > 1)
	{
		ShadingModelsFromCompilation = ShadingModelsFromCompilation.GetFirstShadingModel();
	}
}

#endif // WITH_EDITOR
