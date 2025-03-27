// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LevelSequence.h"

#include "CineAssembly.generated.h"

/** 
 * A cinematic building block that associates a level sequence with a level
 */
UCLASS(HideCategories=Animation)
class UCineAssembly : public ULevelSequence
{
	GENERATED_BODY()

public:
	UCineAssembly() = default;

	//~ Begin UObject Interface
	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
	//~ End UObject Interface

	/** The level to open before opening this asset in Sequencer */
	UPROPERTY(EditAnywhere, Category = "TargetLevel", meta = (AllowedClasses = "/Script/Engine.World"))
	FSoftObjectPath Level;

	/** User added metadata key/value pairs, which will be added as additional asset registry tags */
	UPROPERTY(EditAnywhere, Category = "Metadata")
	TMap<FName, FString> CustomMetadata;

	/** User-facing notes about this assembly asset */
	UPROPERTY()
	FString AssemblyNote;
};
