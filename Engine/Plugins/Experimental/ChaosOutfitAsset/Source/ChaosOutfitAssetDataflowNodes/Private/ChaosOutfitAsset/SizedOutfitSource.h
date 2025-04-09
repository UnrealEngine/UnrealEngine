// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Containers/Array.h"
#include "UObject/ObjectPtr.h"
#include "SizedOutfitSource.generated.h"

class UChaosClothAssetBase;
class USkeletalMesh;

/**
 * Input structure for setting up a single sized outfit.
 */
USTRUCT(BlueprintType)  // BlueprintType to allow this structure as a variable type.
struct FChaosSizedOutfitSource final
{
	GENERATED_USTRUCT_BODY()

	/**
	 * The cloth or outfit asset to assign for this body size.
	 * The asset must be the exact same garment representation for each specified sizes.
	 * If multiple garments in multiple sizes are needed, they will have to be composed in another Outfit asset.
	 */
	UPROPERTY(EditAnywhere, Category = "OutfitSourceAsset")
	TObjectPtr<const UChaosClothAssetBase> SourceAsset;

	/**
	 * The unique name of this body size.
	 * The name of the first valid body part skeletal mesh will be used if empty.
	 */
	UPROPERTY(EditAnywhere, Category = "OutfitBodySize")
	FString SizeName;

	/**
	 * The list of body part skeletal meshes making up the source body for this size name.
	 * Usually one single MetaHuman merged body+head skeletal mesh.
	 */
	UPROPERTY(EditAnywhere, Category = "OutfitBodySize", Meta = (NoElementDuplicate))
	TArray<TObjectPtr<const USkeletalMesh>> SourceBodyParts = { nullptr };

};
