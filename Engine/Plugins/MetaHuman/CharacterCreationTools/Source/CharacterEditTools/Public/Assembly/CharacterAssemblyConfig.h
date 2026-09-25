// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "Templates/SubclassOf.h"
#include "UObject/SoftObjectPtr.h"

#include "CharacterAssemblyConfig.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UMetaHumanCollectionPipeline;

/** Configuration controlling how characters are built, authored as content. */
UCLASS(BlueprintType)
class UCharacterAssemblyConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Default pipeline for new characters. Its Character slot must accept the character asset. */
	UPROPERTY(EditAnywhere, Category = "Assembly")
	TSoftClassPtr<UMetaHumanCollectionPipeline> DefaultCollectionPipelineClass;

	/** Loads the default collection pipeline class, or returns null if unavailable. */
	UE_API TSubclassOf<UMetaHumanCollectionPipeline> GetDefaultCollectionPipelineClass() const;
};

#undef UE_API
