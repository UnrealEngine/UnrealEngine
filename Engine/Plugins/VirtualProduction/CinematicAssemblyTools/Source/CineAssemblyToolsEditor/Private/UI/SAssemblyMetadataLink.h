// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

class UCineAssembly;
class UCineAssemblySchema;
struct FAssemblyAssociatedAssetDesc;
struct FAssemblyMetadataDesc;

/**
 * A composite widget that handles the linking between a CineAssembly's associated assets and metadata fields.
 *
 * Operates in one of two modes:
 *     Asset Mode:    Handles the logic to link an associated asset to one or more metadata fields
 *     Metadata Mode: Handles the logic to link a metadata field to an associated asset
 *     
 * In Metadata Mode, this widget wraps a value widget to display when the field is not linked, 
 * and handles switching to a read-only textbox displaying the name of the linked asset when it is linked.
 */
class SAssemblyMetadataLink : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAssemblyMetadataLink)
		{}

		/** Optional value widget to show when unlinked. Only applicable to Metadata Mode */
		SLATE_DEFAULT_SLOT(FArguments, UnlinkedValueWidget)

	SLATE_END_ARGS()

	/** Asset Mode */
	void Construct(const FArguments& InArgs, UCineAssembly* InAssembly, FGuid InAssetID);

	/** Metadata Mode */
	void Construct(const FArguments& InArgs, UCineAssembly* InAssembly, const FString& InMetadataKey);

private:
	/** Shared widget construction for Asset and Metadata modes */
	void ConstructInternal(const FArguments& InArgs);

	/** Builds the dropdown menu content showing the link options */
	TSharedRef<SWidget> BuildMenuContent();

	/** Toggles a link between a metadata key and an asset GUID */
	void ToggleMetadataLink(FString InMetadataKey, FGuid InAssetID);

	/** Whether the input metadata key and associated asset are currently linked */
	bool IsAssetLinked(FString InMetadataKey, FGuid InAssetID) const;

	/**
	 * AssetMode: Whether the tracked AssociatedAssetID is linked to any metadata field
	 * MetadataMode: Whether the tracked MetadataKey is linked to any associated asset
	 */
	bool HasAnyLink() const;

	/** Determines the visibility of the link button */
	EVisibility GetLinkButtonVisibility() const;

	/** Returns the link button icon color based on link status */
	FSlateColor GetLinkButtonColor() const;

	/** Returns the template name of the linked target */
	FText GetLinkedAssetName() const;

	/** Returns the schema that defines the assembly's metadata fields */
	const UCineAssemblySchema* GetSchema() const;

	/** Whether the cached metadata key is still in the schema's list of metadata fields */
	bool IsMetadataKeyValid() const;

	/** Whether the AssetClass is compatible with the FilterClass. Always returns true if FilterClass is nullptr. */
	bool IsAssetClassCompatible(const UClass* InAssetClass, const UClass* InFilterClass) const;

	/** Whether the input metadata desc is compatible for linking with this asset */
	bool IsMetadataDescCompatible(const FAssemblyMetadataDesc& InMetadataDesc) const;

private:
	/** The assembly whose associated assets and schema metadata are being linked */
	TWeakObjectPtr<UCineAssembly> WeakAssembly;

	/** Asset Mode: the associated asset being linked */
	FGuid AssociatedAssetID;

	/** Metadata Mode: the metadata field key */
	FString MetadataKey;

	/** Whether this widget is in Asset Mode (true) or Metadata Mode (false) */
	bool bIsAssetMode = false;

	/** Cached asset class — in Asset Mode: the associated asset's class; in Metadata Mode: the metadata field's allowed class */
	TWeakObjectPtr<const UClass> CachedAssetClass;
};
