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

#define UE_API CHARACTEREDITTOOLS_API

class UMaterialInterface;
class UCharacterMaterialEditMapping;
class UScriptStruct;
class USkinnedAsset;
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

/** How logical material slot names identify slots on the target asset. */
UENUM()
enum class ECharacterMaterialSlotReferenceMode : uint8
{
	/** Logical names match the target asset's material slot names. */
	SlotNames,
	/** Logical names resolve through each reference mesh's SlotIndices map. */
	SlotIndices,
};

/** One application target: a material slot on a named mesh (a ReferenceMeshes key). Mappings carry an array. */
USTRUCT()
struct FCharacterMaterialMeshSlot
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

/**
 * Declarative schema mapping a property-bag struct's fields to material parameters. Mappings is a list of
 * instanced UCharacterMaterialEditMapping kinds (each its own UClass, so the set is open); application lives
 * in each mapping's Apply(). Combobox options come from the owning ConfigSet's ReferenceMeshes.
 */
UCLASS(MinimalAPI, EditInlineNew)
class UCharacterMaterialEditConfig : public UObject
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	//~Begin UObject interface
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
	virtual void PostEditImport() override;
	//~End UObject interface
#endif

	/** Authored property bag whose generated struct is the mappings' source-side schema. */
	UPROPERTY(EditAnywhere, Category = "Config", meta = (ChildRowFeatures = "Extended", EnableCategories, PropertyBagSchemaClass = "/Script/CharacterEditToolsEditor.CharacterMaterialEditPropertyBagSchema"))
	FInstancedPropertyBag CustomPropertiesStruct;

#if WITH_EDITORONLY_DATA
	/** Editor-owned hierarchy layout. */
	UPROPERTY(Instanced)
	TObjectPtr<UObject> PropertyHierarchy;
#endif

	/** The mappings, one instanced UCharacterMaterialEditMapping subclass (direct / UV / texture-selection) each. */
	UPROPERTY(EditAnywhere, Instanced, Category = "Config")
	TArray<TObjectPtr<UCharacterMaterialEditMapping>> Mappings;

public:
	/** True when the property bag declares a non-empty schema. */
	UE_API bool IsPropertyBagBacked() const;

	/** Migrates an existing state to this config's schema and reconciles named custom texture entries, preserving overrides for retained names. Returns true if changed. */
	UE_API bool ReconcileState(FInstancedPropertyBag& InOutState) const;

	/** The schema struct (property bag's generated struct), or null when empty. Single point for schema reads. */
	UE_API const UScriptStruct* GetPropertiesStruct() const;

	/** True if InStruct maps as a whole value (e.g. FLinearColor) rather than a grouping struct to descend into. */
	UE_API static bool IsLeafValueStruct(const UScriptStruct* InStruct);

	/** Schema leaves for a direct mapping's PropertyName combobox, excluding dedicated texture-selection states. */
	UE_API TArray<FName> GetPropertyOptions() const;

	/** Float/double leaves -- the only properties a UV channel can drive. */
	TArray<FName> GetScalarFloatOptions() const;

	/** Scalar FCharacterMaterialEditTextureSelectionState properties, including dot-separated paths within grouping structs. */
	UE_API TArray<FName> GetTextureSelectionOptions() const;

private:
#if WITH_EDITOR
	void SetupEditorData();
#endif
};

/** Logical material slots and reference materials for authoring mappings. */
USTRUCT()
struct FCharacterMaterialReferenceMesh
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	/** Skinned Asset reference used to auto populate Slot Materials. */
	UPROPERTY(EditAnywhere, Category = "Config", meta = (DisplayName = "Reference Skinned Asset"))
	TSoftObjectPtr<USkinnedAsset> Mesh;
#endif

	/** Selects whether logical slot names identify target slots directly or through SlotIndices. */
	UPROPERTY(EditAnywhere, Category = "Config")
	ECharacterMaterialSlotReferenceMode SlotReferenceMode = ECharacterMaterialSlotReferenceMode::SlotNames;

	/** Reference material per logical slot for authoring. Seeded from Mesh and editable manually; hosts supply application materials. */
	UPROPERTY(EditAnywhere, Category = "Config")
	TMap<FName, TSoftObjectPtr<UMaterialInterface>> SlotMaterials;

	/** Logical slot names from SlotMaterials mapped to zero-based target material indices. Used in Slot Indices mode. */
	UPROPERTY(EditAnywhere, Category = "Config", meta = (EditCondition = "SlotReferenceMode == ECharacterMaterialSlotReferenceMode::SlotIndices", EditConditionHides, ClampMin = "0", UIMin = "0"))
	TMap<FName, int32> SlotIndices;

#if WITH_EDITOR
	/** Re-seeds SlotMaterials' keys from Mesh's slots, keeping existing assignments. No-op when Mesh is unset. */
	void SyncSlotMaterialsFromMesh();
#endif
};

/** Named collection of per-tool UCharacterMaterialEditConfig assets, resolved by tool name. References, not copies. */
UCLASS(BlueprintType)
class UCharacterMaterialEditConfigSet : public UDataAsset
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	//~Begin UObject interface
	/** Re-seeds each reference mesh's SlotMaterials keys when a Mesh reference changes. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface
#endif

	/** Named slot/material sets supplying mapping dropdowns and logical slot addressing. */
	UPROPERTY(EditAnywhere, Category = "Config", DisplayName = "Reference Assets")
	TMap<FName, FCharacterMaterialReferenceMesh> ReferenceMeshes;

	/** Maps a tool name (e.g. "Eyes", "Makeup") to the material-edit config that drives that tool. */
	UPROPERTY(EditAnywhere, Category = "Config", Instanced)
	TMap<FName, TObjectPtr<UCharacterMaterialEditConfig>> Configs;

	/** Returns the config registered under InToolName, or null if none is registered under that name. */
	UE_API UCharacterMaterialEditConfig* FindConfig(FName InToolName) const;
};

#undef UE_API
