// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

#include "MaterialProperty.generated.h"

//
//	EMaterialProperty
//
UENUM(BlueprintType)
enum EMaterialProperty : int
{
	MP_EmissiveColor = 0 UMETA(DisplayName = "Emissive"),
	MP_Opacity UMETA(DisplayName = "Opacity"),
	MP_OpacityMask UMETA(DisplayName = "Opacity Mask"),
	MP_DiffuseColor UMETA(Hidden),			// used in Lightmass, not exposed to user, computed from: BaseColor, Metallic				Also used in Substrate which uses Albedo/F0 parameterization
	MP_SpecularColor UMETA(Hidden),			// used in Lightmass, not exposed to user, derived from: SpecularColor, Metallic, Specular	Also used in Substrate which uses Albedo/F0 parameterization
	MP_BaseColor UMETA(DisplayName = "Diffuse"),
	MP_Metallic UMETA(DisplayName = "Metallic"),
	MP_Specular UMETA(DisplayName = "Specular"),
	MP_Roughness UMETA(DisplayName = "Roughness "),
	MP_Anisotropy UMETA(DisplayName = "Anisotropy"),
	MP_Normal UMETA(DisplayName = "Normal"),
	MP_Tangent UMETA(DisplayName = "Tangent"),
	MP_WorldPositionOffset UMETA(DisplayName = "World Position Offset"),
	MP_WorldDisplacement_DEPRECATED UMETA(Hidden),
	MP_TessellationMultiplier_DEPRECATED UMETA(Hidden),
	MP_SubsurfaceColor UMETA(DisplayName = "Subsurface"),
	MP_CustomData0 UMETA(DisplayName = "Custom Data 0"),
	MP_CustomData1 UMETA(DisplayName = "Custom Data 1"),
	MP_AmbientOcclusion UMETA(DisplayName = "Ambient Occlusion"),
	MP_Refraction UMETA(DisplayName = "Refraction"),
	MP_CustomizedUVs0 UMETA(DisplayName = "Customized UV 0"),
	MP_CustomizedUVs1 UMETA(DisplayName = "Customized UV 1"),
	MP_CustomizedUVs2 UMETA(DisplayName = "Customized UV 2"),
	MP_CustomizedUVs3 UMETA(DisplayName = "Customized UV 3"),
	MP_CustomizedUVs4 UMETA(DisplayName = "Customized UV 4"),
	MP_CustomizedUVs5 UMETA(DisplayName = "Customized UV 5"),
	MP_CustomizedUVs6 UMETA(DisplayName = "Customized UV 6"),
	MP_CustomizedUVs7 UMETA(DisplayName = "Customized UV 7"),
	MP_PixelDepthOffset UMETA(DisplayName = "Pixel Depth Offset"),
	MP_ShadingModel UMETA(DisplayName = "Shading Model"),
	MP_FrontMaterial UMETA(DisplayName = "Front Material"),
	MP_SurfaceThickness UMETA(DisplayName = "Surface Thickness"),
	MP_Displacement UMETA(DisplayName = "Displacement"),

	//^^^ New material properties go above here ^^^^
	MP_MaterialAttributes,
	MP_CustomOutput UMETA(Hidden),
	MP_MAX UMETA(DisplayName = "None"),

	// Aliases
	MP_LastCustomizedUVs = MP_CustomizedUVs7,
	MP_NumCustomizedUVs = MP_LastCustomizedUVs - MP_CustomizedUVs0 + 1,
};
