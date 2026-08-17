// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

// CoreUObject
#include "StructUtils/PropertyBag.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPtr.h"

// Engine
#include "Engine/DataAsset.h"
#include "Materials/MaterialParameters.h"

#include "CharacterMaterialEditConfig.generated.h"

class UMaterialInterface;
class UCharacterMaterialEditMapping;
class UScriptStruct;
class USkeletalMesh;
class UTexture2D;
struct FPropertyChangedEvent;

/** The kind of material parameter a mapping entry writes. */
UENUM()
enum class ECharacterMaterialEditParameterType : uint8
{
	/** A bool property written as a scalar 0 or 1. */
	Toggle,
	/** A float property written as a scalar. */
	Scalar,
	/** An FLinearColor property written as a vector. */
	Vector,
	Texture,
};

/** One application target: a material slot on a named mesh (a ReferenceMeshes key). Mappings carry an array. */
USTRUCT()
struct CHARACTEREDITTOOLS_API FCharacterMaterialMeshSlot
{
	GENERATED_BODY()

	/** The mesh this target lives on (a ReferenceMeshes key, e.g. "Face" / "Body"). */
	UPROPERTY(EditAnywhere, Category = "Mapping", meta = (GetOptions = "GetMeshNameOptions"))
	FName MeshName;

	/** Material slot written to. A type customization filters the combobox to MeshName's slots. */
	UPROPERTY(EditAnywhere, Category = "Mapping")
	FName MaterialSlotName;
};

USTRUCT()
struct FCharacterMaterialTextureGroup
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Texture Group")
	TSoftObjectPtr<UTexture2D> Texture;
};

USTRUCT()
struct CHARACTEREDITTOOLS_API FCharacterMaterialTextureSelection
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
 * Declarative schema mapping a property-bag struct's fields to material parameters. Mappings is a list of
 * instanced UCharacterMaterialEditMapping kinds (each its own UClass, so the set is open); application lives
 * in each mapping's Apply(). Combobox options come from the owning ConfigSet's ReferenceMeshes.
 */
UCLASS(EditInlineNew)
class CHARACTEREDITTOOLS_API UCharacterMaterialEditConfig : public UObject
{
	GENERATED_BODY()

public:
	/** Authored property bag whose generated struct is the mappings' source-side schema. */
	UPROPERTY(EditAnywhere, Category = "Config", meta = (ChildRowFeatures = "Extended", EnableCategories))
	FInstancedPropertyBag CustomPropertiesStruct;

	/** The mappings, one instanced UCharacterMaterialEditMapping subclass (direct / UV / texture-selection) each. */
	UPROPERTY(EditAnywhere, Instanced, Category = "Config")
	TArray<TObjectPtr<UCharacterMaterialEditMapping>> Mappings;

public:
	/** True when the property bag declares a non-empty schema. */
	bool IsPropertyBagBacked() const;

	/** The schema struct (property bag's generated struct), or null when empty. Single point for schema reads. */
	const UScriptStruct* GetPropertiesStruct() const;

	/** True if InStruct maps as a whole value (e.g. FLinearColor) rather than a grouping struct to descend into. */
	static bool IsLeafValueStruct(const UScriptStruct* InStruct);

	/** Every schema leaf, as candidates for a direct mapping's PropertyName combobox (no filtering). */
	TArray<FName> GetPropertyOptions() const;

	/** Float/double leaves -- the only properties a UV channel can drive. */
	TArray<FName> GetScalarFloatOptions() const;

	/** Leaves eligible to drive a texture selection: those tagged "TextureSelection", else every leaf. */
	TArray<FName> GetTextureSelectionOptions() const;
};

/** Authoring reference for one mesh: material per slot. Feeds the slot/parameter comboboxes. Not applied at runtime. */
USTRUCT()
struct CHARACTEREDITTOOLS_API FCharacterMaterialReferenceMesh
{
	GENERATED_BODY()

	/** Mesh whose slots seed SlotMaterials' keys. Authoring reference only. */
	UPROPERTY(EditAnywhere, Category = "Config")
	TSoftObjectPtr<USkeletalMesh> Mesh;

	/** Material per slot name; keys are seeded read-only from Mesh, only the material value is editable. */
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "Config", meta = (ReadOnlyKeys))
	TMap<FName, TSoftObjectPtr<UMaterialInterface>> SlotMaterials;

#if WITH_EDITOR
	/** Re-seeds SlotMaterials' keys from Mesh's slots, keeping existing assignments. No-op when Mesh is unset. */
	void SyncSlotMaterialsFromMesh();
#endif
};

/** Named collection of per-tool UCharacterMaterialEditConfig assets, resolved by tool name. References, not copies. */
UCLASS(BlueprintType)
class CHARACTEREDITTOOLS_API UCharacterMaterialEditConfigSet : public UDataAsset
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	//~Begin UObject interface
	/** Re-seeds each reference mesh's SlotMaterials keys when a Mesh reference changes. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface
#endif

	/** Returns the config registered under InToolName, or null if none is registered under that name. */
	UCharacterMaterialEditConfig* FindConfig(FName InToolName) const;

	/** Shared authoring reference (mesh -> slot -> material) feeding the mapping comboboxes. Not applied at runtime. */
	UPROPERTY(EditAnywhere, Category = "Config")
	TMap<FName, FCharacterMaterialReferenceMesh> ReferenceMeshes;

	/** Maps a tool name (e.g. "Eyes", "Makeup") to the material-edit config that drives that tool. */
	UPROPERTY(EditAnywhere, Category = "Config", Instanced)
	TMap<FName, TObjectPtr<UCharacterMaterialEditConfig>> Configs;
};
