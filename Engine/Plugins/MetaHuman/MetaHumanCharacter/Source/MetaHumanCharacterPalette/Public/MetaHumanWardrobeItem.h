// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterPalette.h"

#include "MetaHumanWardrobeItem.generated.h"

class UMetaHumanItemEditorPipeline;
class UMetaHumanItemPipeline;

UCLASS()
class METAHUMANCHARACTERPALETTE_API UMetaHumanWardrobeItem : public UMetaHumanCharacterPalette
{
	GENERATED_BODY()

public:
	// Wardrobe Items should not be created or modified outside the editor
#if WITH_EDITOR
	/** Set the Pipeline for this Wardrobe Item to use. */
	void SetPipeline(TNotNull<UMetaHumanItemPipeline*> InPipeline);

	const UMetaHumanItemEditorPipeline* GetEditorPipeline() const;
	virtual const UMetaHumanCharacterEditorPipeline* GetPaletteEditorPipeline() const override;
#endif
	
	TObjectPtr<const UMetaHumanItemPipeline> GetPipeline() const;
	virtual const UMetaHumanCharacterPipeline* GetPalettePipeline() const override;

	/**
	 * Returns true if this Wardrobe Item is its own asset, false if it's a subobject of a Palette.
	 */
	bool IsExternal() const;

	// Begin UObject interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	// End UObject interface

	/** 
	 * The main asset this item represents, e.g. a mesh.
	 * 
	 * Marked Untracked so that this won't cause the principal asset to be cooked.
	 * 
	 * If the asset is needed at runtime, it will be referenced from the built data inside the 
	 * palette.
	 */
	UPROPERTY(EditAnywhere, Category = "Character", meta=(Untracked))
	TSoftObjectPtr<UObject> PrincipalAsset;
	
	/** 
	 * A hint for which slot this item should go into if there are multiple compatible slots.
	 * 
	 * For example, if this item is a beard groom and there are multiple groom slots, setting this
	 * to "Beard" gives it a chance of going into the correct slot, even though there's no 
	 * guarantee a slot with that name will exist on the target pipeline.
	 */
	UPROPERTY(EditAnywhere, Category = "Character")
	FName DefaultTargetSlotName;

private:
	/** 
	 * The pipeline that will be used to build this Item.
	 * 
	 * Choose the appropriate pipeline for the type of Principal Asset.
	 */
	UPROPERTY(EditAnywhere, Instanced, Category = "Character")
	TObjectPtr<UMetaHumanItemPipeline> Pipeline;
};
