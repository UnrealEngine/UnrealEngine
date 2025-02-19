// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::Interchange::USD
{
	const FString USDContextTag = TEXT("USD");

	// Name of a custom attribute added to translated nodes to contain their geometry purpose (proxy, render, guide, etc.)
	const FString GeometryPurposeIdentifier = TEXT("USD_Geometry_Purpose");

	// Prefix for custom attributes that describe material instance parameters
	const FString AttributeIdentifierPrefix = TEXT("USD_MI_Attribute_");

	// Flag indicating whether we should parse a UInterchangeShaderGraphNode on the InterchangeUSDPipeline
	const FString ParseMaterialIdentifier = TEXT("USD_MI_ParseMaterial");

	// Means we should pick this material to use as parent material, regardless of what else is provided
	// (NeedsVTParent, DisplayColor, etc.)
	const FString ParentMaterialIdentifier = TEXT("USD_MI_Parent");

	// Means that we should use a display color material parent for this material, according to the
	// value provided in this attribute
	const FString DisplayColorDescIdentifier = TEXT("USD_MI_DisplayColorDescription");

	// Means that if we were to pick one of the UsdPreviewSurface parent materials for this material
	// translated node, we should pick the "VT" variant of that material.
	//
	// Note: To indicate TwoSided/Translucent we use the CustomTwoSided/BlendMode standard UInterchangeShaderGraphNode
	// attributes.
	const FString NeedsVTParentIdentifier = TEXT("USD_MI_NeedsVTParent");

	// Used for volumetric material parameters, whenever we assign an SVT to a material as a fallback due
	// to it's field name only
	const FString VolumeFieldNameMaterialParameterPrefix = TEXT("USD_FieldName_");

	// Custom attribute keys used to describe SVT info extracted from the USD custom schemas.
	// We add these to the Volume nodes that the USD translator emits.
	namespace SparseVolumeTexture
	{
		const FString AttributesAFormat = TEXT("USD_AttributesA_Format");
		const FString AttributesBFormat = TEXT("USD_AttributesB_Format");

		const FString AttributesAChannelR = TEXT("USD_AttributesA_R");
		const FString AttributesAChannelG = TEXT("USD_AttributesA_G");
		const FString AttributesAChannelB = TEXT("USD_AttributesA_B");
		const FString AttributesAChannelA = TEXT("USD_AttributesA_A");
		const FString AttributesBChannelR = TEXT("USD_AttributesB_R");
		const FString AttributesBChannelG = TEXT("USD_AttributesB_G");
		const FString AttributesBChannelB = TEXT("USD_AttributesB_B");
		const FString AttributesBChannelA = TEXT("USD_AttributesB_A");
	}

	namespace Primvar
	{
		const FString Number = TEXT("USD_PrimvarNumber");
		// In case of "Number" primvars, the user should concatenate the Index to this attribute
		const FString Name = TEXT("USD_PrimvarName");
		const FString TangentSpace = TEXT("USD_PrimvarTangentSpace");
		// Attribute that informs about the UID of a ShaderNode of type TextureSample
		const FString ShaderNodeTextureSample = TEXT("USD_ShaderNodeTextureSample");
	}
}	 // namespace UE::Interchange::USD
