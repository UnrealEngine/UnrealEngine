// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LevelSequence.h"

#include "CineAssemblySchema.h"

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
	virtual void GetAssetRegistryTagMetadata(TMap<FName, FAssetRegistryTagMetadata>& OutMetadata) const override;
	//~ End UObject Interface

	/** Get the base schema for this assembly */
	const UCineAssemblySchema* GetSchema() const;

	/** Assign the input schema to this assembly (if one has not already been assigned) */
	void SetSchema(UCineAssemblySchema* InSchema);

public:
	/** The level to open before opening this asset in Sequencer */
	UPROPERTY(EditAnywhere, Category = "TargetLevel", meta = (AllowedClasses = "/Script/Engine.World"))
	FSoftObjectPath Level;

	/** User added metadata key/value pairs, which will be added as additional asset registry tags */
	UPROPERTY(EditAnywhere, Category = "Metadata")
	TMap<FName, FString> CustomMetadata;

	/** User-facing notes about this assembly asset */
	UPROPERTY()
	FString AssemblyNote;

	/** The asset registry tag that contains the assembly type information */
	static const FName AssetRegistryTag_AssemblyType;

private:
	/** The schema that was used as a base when creating this assembly (can be null if no schema was used) */
	UPROPERTY()
	TObjectPtr<UCineAssemblySchema> BaseSchema;
};
