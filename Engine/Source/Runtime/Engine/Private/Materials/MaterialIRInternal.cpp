// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialIRInternal.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialIREmitter.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "Engine/Texture.h"
#include "VT/RuntimeVirtualTexture.h"

#if WITH_EDITOR

namespace MIR::Internal {

EMaterialValueType GetTextureMaterialValueType(const UObject* TextureObject)
{
	if (TextureObject)
	{
		if (TextureObject->IsA<UTexture>())
		{
			return Cast<UTexture>(TextureObject)->GetMaterialType();
		}
		if (TextureObject->IsA<URuntimeVirtualTexture>())
		{
			return MCT_TextureVirtual;
		}
	}
	return MCT_Unknown;
}

EMaterialTextureParameterType TextureMaterialValueTypeToParameterType(EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_Texture2D: return EMaterialTextureParameterType::Standard2D;
		case MCT_Texture2DArray: return EMaterialTextureParameterType::Array2D;
		case MCT_TextureCube: return EMaterialTextureParameterType::Cube;
		case MCT_TextureCubeArray: return EMaterialTextureParameterType::ArrayCube;
		case MCT_VolumeTexture: return EMaterialTextureParameterType::Volume;
		case MCT_TextureVirtual: return EMaterialTextureParameterType::Virtual;
		default: UE_MIR_UNREACHABLE();
	}
}

} // namespace MIR::Internal

#endif
