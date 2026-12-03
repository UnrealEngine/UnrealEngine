// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialEditorOnlyData.h"

#include "MaterialCachedData.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialInterface.h"
#include "RenderUtils.h"
#include "UObject/PropertyPortFlags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialEditorOnlyData)

namespace UE::MaterialEditorOnlyData::Private
{
	// Default version - This means that:
	//  * The material has run ConvertMaterialToSubstrateMaterial() once, but no conversion was needed
	//  * Or that the material has been updated/touched since its conversion (e.g., manual edit)
	// In both case, there is no longer needs to rerun ConvertMaterialToSubstrateMaterial()
	int32 GetSubstrateNoConversionVersion() { return 0; }

	// Invalid version - This means that the material has never run ConvertMaterialToSubstrateMaterial()
	int32 GetSubstrateInvalidVersion() { return -1; }

#if WITH_EDITOR
	bool ShouldAllowSubstrateReset(const UMaterialEditorOnlyData* EditorOnly)
	{
		// We do reset the conversion to as "has been run" when Substrate is authored using the root node instead of FrontMaterial.
		return !Substrate::IsHiddenMaterialAssetConversionEnabled() || (EditorOnly && EditorOnly->FrontMaterial.IsConnected());
	}
#endif
}

UMaterialInterfaceEditorOnlyData::UMaterialInterfaceEditorOnlyData()
{
}

UMaterialInterfaceEditorOnlyData::UMaterialInterfaceEditorOnlyData(FVTableHelper& Helper)
	: Super(Helper)
{
}

UMaterialInterfaceEditorOnlyData::~UMaterialInterfaceEditorOnlyData()
{
}

void UMaterialInterfaceEditorOnlyData::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	bool bSavedCachedExpressionData = false;
	if ((Ar.IsCooking() || (FPlatformProperties::RequiresCookedData() && Ar.IsSaving() && (Ar.GetPortFlags() & PPF_Duplicate))) && (bool)CachedExpressionData)
	{
		bSavedCachedExpressionData = true;
	}

	Ar << bSavedCachedExpressionData;

	if (bSavedCachedExpressionData)
	{
		// if we do not have our CachedExpressionData set at this point,
		// it means this object's name doesn't match the default created object name and we need to fix our pointer into the material interface
		if (CachedExpressionData == nullptr)
		{
#if WITH_EDITORONLY_DATA
			UMaterialInterface* Owner = Cast<UMaterialInterface>(GetOuter());
			Owner->EditorOnlyData = this;
			CachedExpressionData = Owner->CachedExpressionData->EditorOnlyData;
#endif
		}

		check(CachedExpressionData);
		UScriptStruct* Struct = FMaterialCachedExpressionEditorOnlyData::StaticStruct();
		Struct->SerializeTaggedProperties(Ar, (uint8*)CachedExpressionData.Get(), Struct, nullptr);
		bLoadedCachedExpressionData = true;
	}
}

UMaterialEditorOnlyData::UMaterialEditorOnlyData()
{
	BaseColor.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_BaseColor);
	Metallic.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Metallic).X;
	Specular.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Specular).X;
	Roughness.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Roughness).X;
	Anisotropy.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Anisotropy).X;
	Normal.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Normal);
	Tangent.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Tangent);
	EmissiveColor.Constant = FLinearColor(FMaterialAttributeDefinitionMap::GetDefaultValue(MP_EmissiveColor));
	Opacity.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Opacity).X;
	OpacityMask.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_OpacityMask).X;
	WorldPositionOffset.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_WorldPositionOffset);
	Displacement.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Displacement).X;
	SubsurfaceColor.Constant = FLinearColor(FMaterialAttributeDefinitionMap::GetDefaultValue(MP_SubsurfaceColor));
	ClearCoat.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_CustomData0).X;
	ClearCoatRoughness.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_CustomData1).X;
	AmbientOcclusion.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_AmbientOcclusion).X;
	Refraction.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_Refraction).X;
	SurfaceThickness.Constant = FMaterialAttributeDefinitionMap::GetDefaultValue(MP_SurfaceThickness).X;
	SubstrateConversionVersion = UE::MaterialEditorOnlyData::Private::GetSubstrateInvalidVersion();
	SubstrateVersion = UE::MaterialEditorOnlyData::Private::GetSubstrateInvalidVersion();
}

void UMaterialEditorOnlyData::ResetSubstrateConversionVersion()
{
#if WITH_EDITOR
	if (UE::MaterialEditorOnlyData::Private::ShouldAllowSubstrateReset(this))
#endif
	{
		SubstrateConversionVersion = UE::MaterialEditorOnlyData::Private::GetSubstrateNoConversionVersion();
	}
}

bool UMaterialEditorOnlyData::IsSubstrateAutoConverted() const
{
	return SubstrateConversionVersion > UE::MaterialEditorOnlyData::Private::GetSubstrateNoConversionVersion();
}
