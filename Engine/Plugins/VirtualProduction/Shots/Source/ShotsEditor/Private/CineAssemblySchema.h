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
	UCineAssemblySchema() = default;

	//~ Begin UObject overrides
	virtual void PostLoad() override;
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject overrides

	/** Renames the underlying schema asset */
	void RenameAsset();

	/** Whether or not this schema can be renamed */
	bool SupportsRename();

	/** Returns the thumbnail brush used by this schema */
	FSlateBrush* GetThumbnailBrush();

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

private:
	/** Slate brush used to actually render the thumbnail image */
	TSharedPtr<FSlateBrush> ThumbnailBrush;

	/** Whether the thumbnail brush needs to be updated */
	bool bThumbnailPendingReset = false;

	/** Whether the schema asset supports renaming */
	bool bSupportsRename = false;
};
