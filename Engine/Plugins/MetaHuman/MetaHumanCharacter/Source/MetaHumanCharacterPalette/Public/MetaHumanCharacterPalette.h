// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanParameterMappingTable.h"

#include "HAL/CriticalSection.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/NotNull.h"
#include "StructUtils/InstancedStruct.h"

#include "MetaHumanCharacterPalette.generated.h"

class UMetaHumanCharacterInstance;
class UMetaHumanCharacterPipeline;

/** 
 * The level of quality that the Palette content should be or was built for.
 * 
 * In future, Pipelines may be able to define their own quality levels. For now, this is a fixed list.
 */
UENUM()
enum class EMetaHumanCharacterPaletteBuildQuality : uint8
{
	/** Full, shipping quality */
	Production,
	/** Reduced quality for the purpose of quick preview while editing */
	Preview
};

/** Contains the output of the build step for all the parts targeting a specific slot on the Pipeline. */
USTRUCT()
struct FMetaHumanPartSlotBuildOutput
{
	GENERATED_BODY()

public:
	/**
	 * Key is the Item Key of the item targeting this slot.
	 *
	 * Value is a struct of this slot's assembly input type.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Build")
	TMap<FMetaHumanPaletteItemKey, FInstancedStruct> Items;
};

/** The output of the Character Pipeline's build step for a specific platform */
USTRUCT()
struct METAHUMANCHARACTERPALETTE_API FMetaHumanCharacterPaletteBuiltData
{
	GENERATED_BODY()

public:
	/** Returns true if this built data has been populated from a successful build */
	bool IsValid() const;

	/**
	 * The result of compiling the Pipeline's Parameter Mapping Table (if any) for this target
	 * platform with the Palette's pipeline parameters.
	 */
	UPROPERTY()
	FMetaHumanCompiledParameterMappingTable ParameterMappingTable;

	/** 
	 * The built data for the Palette as a whole, not relating to any particular part.
	 * 
	 * The type of this struct is determined by the Pipeline.
	 */
	UPROPERTY()
	FInstancedStruct PaletteBuildOutput;

	/** 
	 * The built data for each slot.
	 * 
	 * The key is the slot name.
	 */
	UPROPERTY()
	TMap<FName, FMetaHumanPartSlotBuildOutput> SlotBuildOutput;

	/** The level of quality this data was built for */
	UPROPERTY()
	EMetaHumanCharacterPaletteBuildQuality Quality = EMetaHumanCharacterPaletteBuildQuality::Production;
};

#if WITH_EDITORONLY_DATA
UENUM()
enum class EMetaHumanCharacterUnpackPathMode : uint8
{
	/**
	 * Assets will be unpacked to a subfolder of the Palette's current folder.
	 * The subfolder will have the same name as the Palette.
	 *
	 * For example, when a Palette called A is at path /Game/Palettes, its assets
	 * would be unpacked to the /Game/Palettes/A folder.
	 */
	SubfolderNamedForPalette,
	/** UnpackFolderPath is a relative path from the folder containing the Palette */
	Relative,
	/** UnpackFolderPath is an absolute path */
	Absolute
};

UENUM()
enum class EMetaHumanCharacterAssetsUnpackResult : uint8
{
	Succeeded,
	Failed
};

DECLARE_DELEGATE_OneParam(FOnMetaHumanCharacterAssetsUnpacked, EMetaHumanCharacterAssetsUnpackResult /* Result */);
#endif

/**
 * A collection of character parts (e.g. bodies, clothing, hairstyles) that target slots on a 
 * Character Pipeline.
 * 
 * Create a Character Instance from a Palette to assemble a renderable character from the parts
 * contained in the Palette.
 */
UCLASS(BlueprintType)
class METAHUMANCHARACTERPALETTE_API UMetaHumanCharacterPalette : public UObject
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE(FOnPaletteBuilt);
	DECLARE_MULTICAST_DELEGATE(FOnPipelineChanged);

	UMetaHumanCharacterPalette();

	// Palettes should not be created or modified outside the editor
#if WITH_EDITOR
	/** 
	 * Sets the default Pipeline from the project settings.
	 * 
	 * Call this after constructing a Palette if you don't have a specific Pipeline to use.
	 */
	void SetDefaultPipeline();

	/**
	 * Set the Pipeline for this Palette to use.
	 * 
	 * It's not necessary to provide each Palette instance with a unique Pipeline instance, as the 
	 * Pipeline is intended to be stateless. However, the Pipeline instance will be editable in
	 * Details panels wherever the Palette is visible for editing, and users editing a Pipeline's
	 * properties from there may be surprised if these edits affect other Palettes.
	 */
	void SetPipeline(TNotNull<UMetaHumanCharacterPipeline*> InPipeline);

	/** Convenience function to access the editor pipeline */
	const UMetaHumanCharacterEditorPipeline* GetEditorPipeline() const
	{
		return Pipeline ? Pipeline->GetEditorPipeline() : nullptr;
	}
#endif // WITH_EDITOR
	
	/**
	 * The Pipeline targeted by this Palette. 
	 * 
	 * May be null if the user hasn't set a pipeline yet.
	 */
	UMetaHumanCharacterPipeline* GetMutablePipeline()
	{
		return Pipeline;
	}
	
	/**
	 * The Pipeline targeted by this Palette. 
	 * 
	 * May be null if the user hasn't set a pipeline yet.
	 */
	const UMetaHumanCharacterPipeline* GetPipeline() const
	{
		return Pipeline;
	}

	/** Note that the returned data is not guaranteed to be valid. Call IsValid on the result to check. */
	const FMetaHumanCharacterPaletteBuiltData& GetRunningPlatformBuiltData() const
	{
		return RunningPlatformBuiltData;
	}

	/** 
	 * The Palette contains a default instance that is used for preview. 
	 * 
	 * The default instance is a valid instance in its own right and can be used at runtime.
	 * 
	 * Guaranteed to be non-null.
	 */
	TObjectPtr<UMetaHumanCharacterInstance> GetMutableDefaultInstance();
	const TObjectPtr<UMetaHumanCharacterInstance> GetDefaultInstance() const;

#if WITH_EDITOR
	/** 
	 * Adds an item to this palette, if there's no existing item with the same key. 
	 * 
	 * This function is guaranteed to succeed if the item's Variation is set from a call to 
	 * GenerateUniqueVariationName.
	 */
	[[nodiscard]] bool TryAddItem(const FMetaHumanCharacterPaletteItem& NewItem);

	/**
	 * Removes a single item from the palette for the given key. Returns boolean indicating
	 * success or failure of the operation.
	 */
	[[nodiscard]] bool TryRemoveItem(const FMetaHumanPaletteItemKey& ExistingKey);

	/** 
	 * Replace an existing item with a new item.
	 * 
	 * The new item is allowed to have a different item key.
	 * 
	 * The list of items is ordered, and the new item will be put at the same index as the existing
	 * item it replaces. In other words, the existing item will be overwritten in place by the new
	 * one.
	 * 
	 * If the new item's key conflicts with another item in the palette, this operation will fail.
	 * It's guaranteed to succeed if an item matching ExistingKey exists, and the new item's 
	 * Variation is set from a call to GenerateUniqueVariationName.
	 */
	[[nodiscard]] bool TryReplaceItem(const FMetaHumanPaletteItemKey& ExistingKey, const FMetaHumanCharacterPaletteItem& NewItem);

	/** 
	 * Remove all items assigned to the given slot
	 * 
	 * Returns the number of items that were removed.
	 */
	int32 RemoveAllItemsForSlot(FName SlotName);

	/** 
	 * If this palette already contains an item matching the SourceKey, generate a variation name 
	 * that doesn't match any existing item.
	 * 
	 * If there is no matching item, simply returns SourceKey's Variation.
	 */
	FName GenerateUniqueVariationName(const FMetaHumanPaletteItemKey& SourceKey) const; 
#endif
	
	/** Returns true if an item with the given key exists in this palette */
	bool ContainsItem(const FMetaHumanPaletteItemKey& Key) const;

	/** Fetches the item with the given key, if it exists */
	[[nodiscard]] bool TryFindItem(const FMetaHumanPaletteItemKey& Key, FMetaHumanCharacterPaletteItem& OutItem) const;

	/** Provides const access to the items array */
	const TArray<FMetaHumanCharacterPaletteItem>& GetItems() const
	{
		return Items;
	}

#if WITH_EDITOR
	/**
	 * Moves any built assets stored within this Palette to their own asset packages, making them
	 * standalone assets that can be referenced from other objects.
	 * The Palette can still be used as normal after this, as it will still reference the unpacked
	 * assets as it did before they were unpacked.
	 */
	void UnpackAssets(const FOnMetaHumanCharacterAssetsUnpacked& OnComplete = FOnMetaHumanCharacterAssetsUnpacked());
#endif

#if WITH_EDITORONLY_DATA
	/**
	 * Built data is stored per-platform. Call this to set the data for the given platform. 
	 * 
	 * May be called from any thread.
	 */
	void SetPlatformBuiltData(ITargetPlatform* TargetPlatform, const TSharedRef<FMetaHumanCharacterPaletteBuiltData>& Data);

	/** 
	 * If the returned pointer is non-null, the data is guaranteed to be valid.
	 * 
	 * May be called from any thread.
	 */
	TSharedPtr<const FMetaHumanCharacterPaletteBuiltData> GetPlatformBuiltData(FTargetPlatform TargetPlatform) const;

	// Begin UObject interface
    static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
	virtual void FinishDestroy() override;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR

	// End UObject interface

#if WITH_EDITORONLY_DATA
	/** The mode for determining which folder to unpack the Palette's assets to */
	UPROPERTY(EditAnywhere, Category = "Build")
	EMetaHumanCharacterUnpackPathMode UnpackPathMode;

	/** The folder path that assets will be unpacked to. Interpreted according to UnpackPathMode. */
	UPROPERTY(EditAnywhere, Category = "Build", meta = (EditCondition = "UnpackPathMode != EMetaHumanCharacterUnpackPathMode::SubfolderNamedForPalette", EditConditionHides))
	FString UnpackFolderPath;

	/** Returns the folder path where the assets will be unpacked, depending on the UnpackPathMode */
	FString GetUnpackFolder() const;
#endif // WITH_EDITORONLY_DATA

	/** Delegate fired when the Palette has finished building */
	FOnPaletteBuilt OnPaletteBuilt;

#if WITH_EDITOR
	/** 
	 * Delegate fired when a new Pipeline has been set on this Palette.
	 * 
	 * This can only happen in editor.
	 * 
	 * If any changes need to be made to the Palette in response to the Pipeline changing, such as
	 * removing items from slots that don't exist on the new Pipeline, those changes will be made
	 * before this delegate is fired.
	 */
	FOnPipelineChanged OnPipelineChanged;
#endif // WITH_EDITOR

private:
	/**
	 * The items contained in this palette.
	 * 
	 * Each item must have a unique Item Key (returned by GetItemKey) within this palette. 
	 * 
	 * This list is ordered. Operations on the list must not arbitrarily reorder it, e.g. by use 
	 * of RemoveSwap.
	 */
	UPROPERTY()
	TArray<FMetaHumanCharacterPaletteItem> Items;

	/** The MetaHuman Character Pipeline used to build this palette */
	UPROPERTY(EditAnywhere, Instanced, Category = "Character")
	TObjectPtr<UMetaHumanCharacterPipeline> Pipeline;

	UPROPERTY()
	TObjectPtr<UMetaHumanCharacterInstance> DefaultInstance;

	UPROPERTY()
	FMetaHumanCharacterPaletteBuiltData RunningPlatformBuiltData;

#if WITH_EDITORONLY_DATA
	/**
	 * The FMetaHumanCharacterPaletteBuiltData is only non-const here because GC may write to it if
	 * reference elimination is enabled. Apart from that, it's immutable.
	 *
	 * TODO: When this data is cached in the DDC, use the DDC key as the key to this map, so that
	 * if two platforms can share the same data, they share it instead of building it separately 
	 * for each.
	 */
	TMap<FTargetPlatform, TSharedRef<FMetaHumanCharacterPaletteBuiltData>> PlatformBuiltData;
	FCriticalSection* PlatformBuiltDataMutex;
#endif // WITH_EDITORONLY_DATA

	/** True if the assets in this Palette have been unpacked and are in their own packages. */
	UPROPERTY()
	bool bIsUnpacked;
};
