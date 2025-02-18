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

	namespace Primvar
	{
		const FString Number = TEXT("USD_PrimvarNumber");
		// In case of "Number" primvars, the user should concatenate the Index to this attribute
		const FString Name = TEXT("USD_PrimvarName");
		const FString TangentSpace = TEXT("USD_PrimvarTangentSpace");
		// Attribute that informs about the UID of a ShaderNode of type TextureSample
		const FString ShaderNodeTextureSample = TEXT("USD_ShaderNodeTextureSample");
	}
}
