// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakeAsset.h"

#include "MaterialBakeValidation.h"
#include "MaterialBakeTool.h"

#include "IMaterialBakingModule.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Misc/DataValidation.h"

void UMaterialBakeAsset::Bake()
{
	UE::MaterialBakeTool::BakeAsset(this);
}

TArray<FName> UMaterialBakeAsset::GetBakeOutputNames() const
{
	TArray<FName> OutputNames;
	for (const FMaterialBakeEntry& Entry : Entries)
	{
		for (const FMaterialBakeOutput& Output : Entry.Outputs)
		{
			if (!Output.Name.IsNone())
			{
				OutputNames.AddUnique(Output.Name);
			}
		}
	}

	return OutputNames;
}

EMaterialBakePixelFormat UMaterialBakeAsset::BufferFormatFromCompression(TextureCompressionSettings Compression)
{
	switch (Compression)
	{
		case TC_HDR:
		case TC_HDR_Compressed:
		case TC_HalfFloat:
		case TC_SingleFloat:
		case TC_HDR_F32:
			return EMaterialBakePixelFormat::RGBA16F;
		default:
			return EMaterialBakePixelFormat::BGRA8;
	}
}

TextureGroup UMaterialBakeAsset::LODGroupFromCompression(TextureCompressionSettings Compression)
{
	return Compression == TC_Normalmap ? TEXTUREGROUP_CharacterNormalMap : TEXTUREGROUP_Character;
}

int32 UMaterialBakeAsset::GetNumReadableChannels(EMaterialProperty Property)
{
	switch (FMaterialAttributeDefinitionMap::GetValueType(Property))
	{
		case MCT_Float:
		case MCT_Float1:
			// MaterialBaking copies a single value into R, G and B, but not A.
			return 3;
		case MCT_Float2:
			return 2;
		case MCT_Float3:
			return 3;
		default:
			return 4;
	}
}

bool UMaterialBakeAsset::IsSingleValueProperty(EMaterialProperty Property)
{
	const EMaterialValueType ValueType = FMaterialAttributeDefinitionMap::GetValueType(Property);
	return ValueType == MCT_Float || ValueType == MCT_Float1;
}

FText UMaterialBakeAsset::GetPropertyDisplayName(EMaterialProperty Property, const UMaterialInterface* Material)
{
	// The Material Editor has no pin for some properties that can't be baked, such as Material Attributes, so
	// these only appear in messages about older assets. Some enum display names have stray whitespace, e.g. "Roughness ".
	if (!IMaterialBakingModule::IsPropertySupported(Property))
	{
		return FText::TrimPrecedingAndTrailing(StaticEnum<EMaterialProperty>()->GetDisplayNameTextByValue(Property));
	}

	const UMaterialInterface* NamingMaterial = Material != nullptr ? Material : UMaterial::GetDefaultMaterial(MD_Surface);
	return FMaterialAttributeDefinitionMap::GetDisplayNameForMaterial(Property, NamingMaterial);
}

void UMaterialBakeAsset::SyncDerivedOutputSettings()
{
	for (FMaterialBakeEntry& Entry : Entries)
	{
		for (FMaterialBakeOutput& Output : Entry.Outputs)
		{
			if (!Output.bOverrideBufferFormat)
			{
				Output.BufferFormat = BufferFormatFromCompression(Output.Compression);
			}
			if (!Output.bOverrideLODGroup)
			{
				Output.LODGroup = LODGroupFromCompression(Output.Compression);
			}
		}
	}
}

void UMaterialBakeAsset::ClearHiddenChannelTargets()
{
	for (FMaterialBakeEntry& Entry : Entries)
	{
		for (FMaterialBakeOutput& Output : Entry.Outputs)
		{
			for (FMaterialBakeChannelMapping& Mapping : Output.Channels)
			{
				if (IsSingleValueProperty(Mapping.SourceProperty.GetValue()))
				{
					Mapping.GTarget = EMaterialBakeTextureChannel::None;
					Mapping.BTarget = EMaterialBakeTextureChannel::None;
					Mapping.ATarget = EMaterialBakeTextureChannel::None;
				}
			}
		}
	}
}

void UMaterialBakeAsset::PostLoad()
{
	Super::PostLoad();
	SyncDerivedOutputSettings();
}

#if WITH_EDITOR
void UMaterialBakeAsset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Keep each non-overridden output's displayed settings in step with its Compression.
	SyncDerivedOutputSettings();

	// A single-value mapping shows only its R target, so a target left on a hidden row (for example
	// after switching SourceProperty from Base Color to Roughness) would write channels the user can't see.
	ClearHiddenChannelTargets();
}

EDataValidationResult UMaterialBakeAsset::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

	const UE::MaterialBakeTool::Private::FValidationResult Validation =
		UE::MaterialBakeTool::Private::ValidateBakeAsset(*this, /*bWillWriteAssets*/ true);

	for (const UE::MaterialBakeTool::Private::FValidationMessage& Message : Validation.Messages)
	{
		if (Message.bIsError)
		{
			Context.AddError(Message.Text);
		}
		else
		{
			Context.AddWarning(Message.Text);
		}
	}

	if (Validation.HasErrors())
	{
		Result = EDataValidationResult::Invalid;
	}
	else if (Result == EDataValidationResult::NotValidated)
	{
		Result = EDataValidationResult::Valid;
	}
	return Result;
}
#endif
