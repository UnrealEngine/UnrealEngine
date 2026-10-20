// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Internationalization/Text.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPtr.h"

// Engine
#include "Engine/DataAsset.h"

#include "CharacterPreviewMaterialConfig.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UMaterialInterface;
class USkeletalMesh;

/** Materials for one character mesh: a reference mesh (by name) and a material per slot. */
UCLASS(EditInlineNew, MinimalAPI)
class UCharacterPreviewMaterialSet : public UObject
{
	GENERATED_BODY()

public:

	/** Mesh this set targets, chosen from the config set's ReferenceMeshes. */
	UPROPERTY(EditAnywhere, Category = "Preview Materials", meta = (GetOptions="GetReferenceMeshNames"))
	FName MeshName;

	/** Material per slot of the referenced mesh (keys are the mesh's material slots). */
	UPROPERTY(EditAnywhere, Category = "Preview Materials", meta = (GetKeyOptions="GetMeshMaterialSlots"))
	TMap<FName, TSoftObjectPtr<UMaterialInterface>> SlotMaterials;

private:

	/** Backs MeshName's combobox: the config set's mesh names. */
	UFUNCTION()
	TArray<FName> GetReferenceMeshNames() const;

	/** Backs SlotMaterials' key combobox: the selected mesh's slot names. */
	UFUNCTION()
	TArray<FName> GetMeshMaterialSlots() const;
};

/** A selectable appearance: the material sets applied across the character's meshes. */
UCLASS(EditInlineNew, MinimalAPI)
class UCharacterPreviewMaterialConfig : public UObject
{
	GENERATED_BODY()

public:

	/** Name shown for this appearance in the picker. */
	UPROPERTY(EditAnywhere, Category = "Preview Materials")
	FText DisplayName;

	/** Hidden appearances remain available to tools through their catalog key. */
	UPROPERTY(EditAnywhere, Category = "Preview Materials")
	bool bUserSelectable = true;

	/** One material set per mesh. */
	UPROPERTY(EditAnywhere, Category = "Preview Materials", Instanced, meta = (TitleProperty = "MeshName"))
	TArray<TObjectPtr<UCharacterPreviewMaterialSet>> MaterialSets;

#if WITH_EDITOR
	//~Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface
#endif
};

/** A material slot of a reference mesh that users can replace in the Material Overrides tool. */
USTRUCT()
struct FCharacterMaterialEditOverride
{
	GENERATED_BODY()

	/** Slot on the owning reference mesh. */
	UPROPERTY(EditAnywhere, Category = "Material Overrides", meta = (GetOptions = "GetMaterialSlotOptions"))
	FName MaterialSlot;

	/** Name shown for this slot in the tool as "Label (Slot)"; just the slot name when empty. */
	UPROPERTY(EditAnywhere, Category = "Material Overrides")
	FText Label;

	/** Clear to list the slot without allowing an override. */
	UPROPERTY(EditAnywhere, Category = "Material Overrides")
	bool bAllowOverride = true;

	/** Appearances (keys of the config set's Configs) this override may apply in. Empty allows every appearance. */
	UPROPERTY(EditAnywhere, Category = "Material Overrides", meta = (GetOptions = "GetAppearanceOptions"))
	TArray<FName> AllowedAppearances;

#if WITH_EDITORONLY_DATA
	/** Authoring aid only: its parameter names populate SkipInheritanceParameters' options. */
	UPROPERTY(EditAnywhere, Category = "Material Overrides")
	TSoftObjectPtr<UMaterialInterface> ReferenceMaterial;
#endif

	/** Parameters the Material Edit config must not write to this slot's override when it inherits parameters. */
	UPROPERTY(EditAnywhere, Category = "Material Overrides", meta = (GetOptions = "GetMaterialParameterOptions"))
	TArray<FName> SkipInheritanceParameters;
};

/** The overridable slots of one reference mesh; the owning map's key names the mesh. */
UCLASS(EditInlineNew, MinimalAPI)
class UCharacterMaterialEditOverrideConfig : public UObject
{
	GENERATED_BODY()

public:

	/** Slots of this mesh, in the order the tool shows them. */
	UPROPERTY(EditAnywhere, Category = "Material Overrides", meta = (TitleProperty = "MaterialSlot"))
	TArray<FCharacterMaterialEditOverride> Overrides;

private:

	/** Backs MaterialSlot's combobox: the material slots of the mesh this config is keyed under. */
	UFUNCTION()
	TArray<FName> GetMaterialSlotOptions() const;

	/** Backs AllowedAppearances' combobox: every appearance key, including hidden ones. */
	UFUNCTION()
	TArray<FName> GetAppearanceOptions() const;

	/** Backs SkipInheritanceParameters' combobox: parameters of all entries' reference materials (it can't tell which entry it edits). */
	UFUNCTION()
	TArray<FName> GetMaterialParameterOptions() const;
};

/** Catalog of selectable appearances plus the meshes they target. */
UCLASS(MinimalAPI)
class UCharacterPreviewMaterialsConfig : public UDataAsset
{
	GENERATED_BODY()

public:

	/** The config registered under InName, or null. */
	UE_API const UCharacterPreviewMaterialConfig* FindConfig(FName InName) const;

#if WITH_EDITOR
	//~Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface
#endif

	/** The character's meshes, keyed by the name material sets reference. */
	UPROPERTY(EditAnywhere, Category = "Preview Materials")
	TMap<FName, TSoftObjectPtr<USkeletalMesh>> ReferenceMeshes;

	/** Appearance name -> its config (the material sets applied across the meshes). */
	UPROPERTY(EditAnywhere, Category = "Preview Materials", Instanced)
	TMap<FName, TObjectPtr<UCharacterPreviewMaterialConfig>> Configs;

	/** Slots users may override, keyed by reference mesh name. Independent of appearances. */
	UPROPERTY(EditAnywhere, Category = "Preview Materials", Instanced, meta = (GetKeyOptions = "GetReferenceMeshNames"))
	TMap<FName, TObjectPtr<UCharacterMaterialEditOverrideConfig>> MaterialOverrides;

	/** Appearance used when none is persisted (a key into Configs). */
	UPROPERTY(EditAnywhere, Category = "Preview Materials", meta = (GetOptions = "GetAppearanceNames"))
	FName DefaultAppearance;

private:

	/** Backs MaterialOverrides' key combobox: the keys in ReferenceMeshes. */
	UFUNCTION()
	TArray<FName> GetReferenceMeshNames() const;

	/** Backs DefaultAppearance's combobox: the keys in Configs. */
	UFUNCTION()
	TArray<FName> GetAppearanceNames() const;
};

#undef UE_API
