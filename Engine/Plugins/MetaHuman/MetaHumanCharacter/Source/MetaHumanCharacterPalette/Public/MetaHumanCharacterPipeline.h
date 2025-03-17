// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanCharacterPaletteItem.h"
#include "MetaHumanParameterMappingTable.h"

#include "Misc/NotNull.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SubclassOf.h"
#include "UObject/Interface.h"

#include "MetaHumanCharacterPipeline.generated.h"

class AActor;
class UMetaHumanCharacterEditorPipeline;
class UMetaHumanCharacterInstance;
class UMetaHumanCharacterPipelineSpecification;
class UScriptStruct;

/** Uniquely identifies an item in a UMetaHumanCharacterPalette */
USTRUCT(BlueprintType)
struct METAHUMANCHARACTERPALETTE_API FMetaHumanPaletteItemKey
{
	GENERATED_BODY()

public:
	FMetaHumanPaletteItemKey() = default;
	FMetaHumanPaletteItemKey(TSoftObjectPtr<UObject> InPrincipalAsset, const FName& InVariation)
		: PrincipalAsset(InPrincipalAsset)
		, Variation(InVariation)
	{
	}

	/** 
	 * Returns true if this key *could* represent an item.
	 * 
	 * Does not guarantee that the item exists in any Palette.
	 * 
	 * If this returns false, this key represents the null item and can be used to specify that a
	 * slot should not have any item selected, for example.
	 */
	bool IsValid() const;

	/**
	 * Produces a string suitable for using as part of an asset name
	 *
	 * Not guaranteed to be unique within the owning Palette, e.g. if you call this on every item
	 * in the Palette, it may return the same string for multiple items.
	 */
	FString ToAssetNameString() const;

	/** Produces a string with the contents of this key, suitable for log messages, etc */
	FString ToDebugString() const;

	friend uint32 GetTypeHash(const FMetaHumanPaletteItemKey& ItemKey)
	{
		return HashCombine(GetTypeHash(ItemKey.PrincipalAsset), GetTypeHash(ItemKey.Variation));
	}

	// Allow the compiler to generate default equality operations
	friend bool operator==(const FMetaHumanPaletteItemKey&, const FMetaHumanPaletteItemKey&) = default;
	friend bool operator!=(const FMetaHumanPaletteItemKey&, const FMetaHumanPaletteItemKey&) = default;

	/** 
	 * The main asset that this item represents, e.g. a mesh, groom or cloth asset
	 * 
	 * Marked Untracked so that this won't cause the principal asset to be cooked.
	 */
	UPROPERTY(EditAnywhere, Category = "Pipeline", meta=(Untracked))
	TSoftObjectPtr<UObject> PrincipalAsset;

	/** 
	 * A name used to disambiguate items that reference the same principal asset.
	 * 
	 * This is expected to be NAME_None in most cases.
	 */
	UPROPERTY(EditAnywhere, Category = "Pipeline")
	FName Variation;
};

/** An item selected for a slot */
USTRUCT(BlueprintType)
struct METAHUMANCHARACTERPALETTE_API FMetaHumanPipelineSlotSelection
{
	GENERATED_BODY()

public:
	FMetaHumanPipelineSlotSelection() = default;
	FMetaHumanPipelineSlotSelection(const FName& InSlotName, const FMetaHumanPaletteItemKey& InItemKey)
		: SlotName(InSlotName)
		, ItemKey(InItemKey)
	{
	}

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	FName SlotName;

	UPROPERTY(EditAnywhere, Category = "Pipeline")
	FMetaHumanPaletteItemKey ItemKey;

	bool operator==(const FMetaHumanPipelineSlotSelection&) const = default;
	bool operator!=(const FMetaHumanPipelineSlotSelection&) const = default;
};

/**
 * Metadata about a generated asset, usually one that is not in its own package.
 * 
 * This is used when unpacking assets into their own packages, to give them friendly names and
 * helpful paths chosen by the system that generated them.
 */
USTRUCT()
struct METAHUMANCHARACTERPALETTE_API FMetaHumanGeneratedAssetMetadata
{
	GENERATED_BODY()

	FMetaHumanGeneratedAssetMetadata() = default;

	FMetaHumanGeneratedAssetMetadata(TObjectPtr<UObject> InObject, const FString& InPreferredSubfolderPath, const FString& InPreferredName)
		: Object(InObject)
		, PreferredSubfolderPath(InPreferredSubfolderPath)
		, PreferredName(InPreferredName)
	{
	}

	UPROPERTY()
	TObjectPtr<UObject> Object;

	/** 
	 * A hint providing a useful subfolder path that this asset could be unpacked to.
	 * 
	 * May contain multiple path elements, e.g. "Face/Textures".
	 */
	UPROPERTY()
	FString PreferredSubfolderPath;

	/** A hint providing a useful name that this asset could be given when it's unpacked. */
	UPROPERTY()
	FString PreferredName;
};

/**
 * A Pipeline contains the functionality for building a Palette and assembling Character Instances
 * from it.
 * 
 * Each Pipeline owns an Editor Pipeline that provides its editor-only functionality, such as 
 * building the Palette.
 * 
 * The Pipeline itself is responsible for assembling Character Instances, so this can be done
 * either in editor or in a cooked build.
 */
UCLASS(Abstract, MinimalAPI)
class UMetaHumanCharacterPipeline : public UObject
{
	GENERATED_BODY()

public:
	/** If the parameter is invalid, the evaluation failed */
	DECLARE_DELEGATE_TwoParams(FOnAssemblyComplete, FInstancedStruct&& /* AssemblyOutput */, TArray<FMetaHumanGeneratedAssetMetadata>&& /* Metadata */);

#if WITH_EDITOR
	/** 
	 * Create an instance of this pipeline's corresponding Editor Pipeline class and use it as 
	 * this pipeline's editor-only component, i.e. GetEditorPipeline should return this new 
	 * instance.
	 */
	virtual void SetDefaultEditorPipeline()
		PURE_VIRTUAL(UMetaHumanCharacterPipeline::SetDefaultEditorPipeline,);

	/** Returns the editor-only component of this pipeline */
	virtual const UMetaHumanCharacterEditorPipeline* GetEditorPipeline() const
		PURE_VIRTUAL(UMetaHumanCharacterPipeline::GetEditorPipeline,return nullptr;);
#endif

	/**
	 * Takes the opaque data from the Character Palette and evaluates it with the given parameters
	 * to produce the meshes (etc) and populate the Assembly Output.
	 */
	virtual void AssembleCharacterInstance(
		UMetaHumanCharacterInstance* CharacterInstance,
		const FOnAssemblyComplete& OnComplete) const
		PURE_VIRTUAL(UMetaHumanCharacterPipeline::AssembleCharacterInstance,);

	/** The assembly output passed to FOnAssemblyComplete will be an instance of this struct. */
	virtual UScriptStruct* GetAssemblyOutputStruct() const
		PURE_VIRTUAL(UMetaHumanCharacterPipeline::GetAssemblyOutputStruct, return nullptr;);

	/**
	 * Returns the specification implemented by this pipeline.
	 * 
	 * Should always returns a valid pointer.
	 */
	virtual TObjectPtr<const UMetaHumanCharacterPipelineSpecification> GetSpecification() const
		PURE_VIRTUAL(UMetaHumanCharacterPipeline::GetSpecification, return nullptr;);

	/**
	 * Returns an actor class that supports Character Instances targeting this pipeline.
	 *
	 * The returned class must implement IMetaHumanCharacterActorInterface.
	 *
	 * May return null.
	 */
	virtual TSubclassOf<AActor> GetActorClass() const
		PURE_VIRTUAL(UMetaHumanCharacterPipeline::GetActorClass, return nullptr;);

	/**
	 * Resolves virtual slots in the given array of selections.
	 * 
	 * For each selection in the array, if that selection targets a virtual slot, it will be 
	 * updated to target the underlying real slot.
	 * 
	 * Once this is done, code using the resulting array can just operate on real slots and doesn't
	 * have to handle virtual slots at all.
	 * 
	 * This function assumes that PipelineSpec is valid (i.e. PipelineSpec->IsValid() returns true),
	 * otherwise it may assert or never return.
	 */
	[[nodiscard]] METAHUMANCHARACTERPALETTE_API static TArray<FMetaHumanPipelineSlotSelection> PropagateVirtualSlotSelections(
		const TArray<FMetaHumanPipelineSlotSelection>& Selections,
		TNotNull<const UMetaHumanCharacterPipelineSpecification*> PipelineSpec);
};
