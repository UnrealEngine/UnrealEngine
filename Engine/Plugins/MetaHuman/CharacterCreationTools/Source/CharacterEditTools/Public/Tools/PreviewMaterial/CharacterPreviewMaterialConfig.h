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
};

/** Catalog of selectable appearances plus the meshes they target. */
UCLASS(MinimalAPI)
class UCharacterPreviewMaterialsConfig : public UDataAsset
{
	GENERATED_BODY()

public:

	/** The config registered under InName, or null. */
	UE_API const UCharacterPreviewMaterialConfig* FindConfig(FName InName) const;

	/** The character's meshes, keyed by the name material sets reference. */
	UPROPERTY(EditAnywhere, Category = "Preview Materials")
	TMap<FName, TSoftObjectPtr<USkeletalMesh>> ReferenceMeshes;

	/** Appearance name -> its config (the material sets applied across the meshes). */
	UPROPERTY(EditAnywhere, Category = "Preview Materials", Instanced)
	TMap<FName, TObjectPtr<UCharacterPreviewMaterialConfig>> Configs;

	/** Appearance used when none is persisted (a key into Configs). */
	UPROPERTY(EditAnywhere, Category = "Preview Materials", meta = (GetOptions = "GetAppearanceNames"))
	FName DefaultAppearance;

private:

	/** Backs DefaultAppearance's combobox: the keys in Configs. */
	UFUNCTION()
	TArray<FName> GetAppearanceNames() const;
};

#undef UE_API
