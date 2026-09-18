// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"

// CoreUObject
#include "UObject/NameTypes.h"

// CharacterEditTools
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"

#include "CharacterMaterialEditTextureSelectionMappings.generated.h"

USTRUCT()
struct FCharacterMaterialTextureSelection
{
	GENERATED_BODY()

	/** Byte selection value this entry matches (the property named by the owning mapping's PropertyName). */
	UPROPERTY(EditAnywhere, Category = "Texture Selection")
	uint8 PropertyValue = 0;

	/** Localizable label shown as this option's tooltip in the texture-selection picker. */
	UPROPERTY(EditAnywhere, Category = "Texture Selection")
	FText Label;

	/** Preview image shown for this option in the texture-selection picker. Not written to the material. */
	UPROPERTY(EditAnywhere, Category = "Texture Selection")
	TSoftObjectPtr<UTexture2D> Thumbnail;

	/** Textures applied when this entry is selected, index-aligned with the owning mapping's MaterialParameterNames. */
	UPROPERTY(EditAnywhere, Category = "Texture Selection")
	TArray<TSoftObjectPtr<UTexture2D>> MaterialParameterValues;
};

/**
 * A texture-selection entry: a byte/enum property selects one of TextureSelections (matched by PropertyValue),
 * writing the selection's MaterialParameterValues onto MaterialParameterNames. MaterialParameterNames is
 * filtered per-element by a type customization, like the direct mapping.
 */
USTRUCT()
struct FCharacterMaterialEditTextureSelectionMapping
{
	GENERATED_BODY()

	/** The mesh slots this entry is applied to. */
	UPROPERTY(EditAnywhere, Category = "Texture Mapping", meta = (TitleProperty = "{MeshName} -> {MaterialSlotName}"))
	TArray<FCharacterMaterialMeshSlot> TargetMaterialSlots;

	/** The byte/enum source property whose value selects an entry in TextureSelections. */
	UPROPERTY(EditAnywhere, Category = "Texture Mapping", meta = (GetOptions = "GetTextureSelectionPropertyOptions"))
	FName PropertyName;

	/** The texture material parameters written to, index-aligned with each selection's MaterialParameterValues. */
	UPROPERTY(EditAnywhere, Category = "Texture Mapping")
	TArray<FName> MaterialParameterNames;

	/** The selectable entries, each matched against the source property by its PropertyValue. */
	UPROPERTY(EditAnywhere, Category = "Texture Mapping", meta = (TitleProperty = "{PropertyValue} - {Label}"))
	TArray<FCharacterMaterialTextureSelection> TextureSelections;
};

/** Holds the config's texture-selection mappings. */
UCLASS(EditInlineNew, DisplayName = "Texture Selection Mappings")
class UCharacterMaterialEditTextureSelectionMappings : public UCharacterMaterialEditMapping
{
	GENERATED_BODY()

public:
	/** The texture-selection mapping entries. */
	UPROPERTY(EditAnywhere, Category = "Mappings", meta = (TitleProperty = "PropertyName"))
	TArray<FCharacterMaterialEditTextureSelectionMapping> Mappings;

	//~Begin UCharacterMaterialEditMapping interface
	virtual TArray<FName> GetMappedProperties() const override;
	virtual void Apply(const FCharacterMaterialEditApplyContext& InContext) const override;
	//~End UCharacterMaterialEditMapping interface
};