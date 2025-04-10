// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/Texture2D.h"
#include "Styling/SlateBrush.h"

#include "CineAssemblySchema.generated.h"

/**
 * A template object for building different Cine Assembly types
 */
UCLASS()
class UCineAssemblySchema : public UObject
{
	GENERATED_BODY()

public:
	UCineAssemblySchema();

	//~ Begin UObject overrides
	virtual void PostLoad() override;
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject overrides

	/** Returns the thumbnail brush used by this schema */
	const FSlateBrush* GetThumbnailBrush() const;

	/** Whether or not this schema can be renamed */
	bool SupportsRename() const;

	/** Renames the underlying schema asset */
	void RenameAsset();

private:
	/** Updates the thumbnail brush resource */
	void UpdateThumbnailBrush();

public:
	/** The schema name, which will be used by assemblies made from this schema as their "assembly type" */
	UPROPERTY(EditAnywhere, Category = "Default")
	FString SchemaName;

	/** A user-facing text description of this schema */
	UPROPERTY(EditAnywhere, Category = "Default")
	FString Description;

	/** The thumbnail image to use for this schema and assemblies built from this schema */
	UPROPERTY(EditAnywhere, Category = "Default")
	TObjectPtr<UTexture2D> ThumbnailImage;

	/** Paths of subsequence assets that should be created for assemblies that use this schema, relative to the path of the top-level assembly */
	UPROPERTY()
	TArray<FString> SubsequencesToCreate;

	/** Paths of folders that should be created for assemblies that use this schema, relative to the path of the top-level assembly */
	UPROPERTY()
	TArray<FString> FoldersToCreate;

private:
	/** Slate brush used to actually render the thumbnail image */
	TSharedPtr<FSlateBrush> ThumbnailBrush;

	/** Whether the thumbnail brush needs to be updated */
	bool bThumbnailPendingReset = false;

	/** Whether the schema asset supports renaming */
	bool bSupportsRename = false;

	/** Asset path of the default thumbnail to use for schema assets */
	static const FSoftObjectPath DefaultThumbnailPath;
};
