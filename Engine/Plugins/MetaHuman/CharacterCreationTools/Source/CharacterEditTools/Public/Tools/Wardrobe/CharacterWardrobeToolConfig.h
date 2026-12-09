// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPtr.h"

#include "Engine/DataAsset.h"

#include "CharacterWardrobeToolConfig.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UMetaHumanCollectionPipeline;
class UMetaHumanWardrobeItem;
struct FPropertyChangedEvent;

/** The default wardrobe items offered for a single pipeline slot. */
USTRUCT(BlueprintType)
struct FCharacterWardrobeSlotCatalog
{
	GENERATED_BODY()

	/* Wardrobe items offered as defaults for this slot in the wardrobe tool */
	UPROPERTY(EditAnywhere, Category = "Wardrobe")
	TArray<TSoftObjectPtr<UMetaHumanWardrobeItem>> Items;
};

/**
 * Catalog of wardrobe items the wardrobe tool offers as defaults, keyed by pipeline slot.
 */
UCLASS(BlueprintType)
class UCharacterWardrobeToolConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	/* Pipeline whose specification defines the slots this catalog offers items for. */
	UPROPERTY(EditAnywhere, Category = "Wardrobe")
	TSoftClassPtr<UMetaHumanCollectionPipeline> PipelineClass;

	/** Default wardrobe items per pipeline slot. */
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "Wardrobe", meta = (GetKeyOptions = "GetSlotNameOptions"))
	TMap<FName, FCharacterWardrobeSlotCatalog> SlotItems;

	/** The catalog authored for InSlotName, or nullptr if the slot has no default items. */
	UE_API const FCharacterWardrobeSlotCatalog* FindSlotCatalog(FName InSlotName) const;

	/**
	 * True if this catalog applies to InPipelineClass, i.e. InPipelineClass is PipelineClass or a subclass
	 * of it. False when either is unset/unloadable; callers treat that as "no default items".
	 */
	UE_API bool SupportsPipeline(TSubclassOf<UMetaHumanCollectionPipeline> InPipelineClass) const;

#if WITH_EDITOR
	//~Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface

	/** The slot names of PipelineClass that SlotItems can be keyed by. Invoked by the details panel through GetKeyOptions. */
	UFUNCTION()
	TArray<FName> GetSlotNameOptions() const;
#endif
};

#undef UE_API
