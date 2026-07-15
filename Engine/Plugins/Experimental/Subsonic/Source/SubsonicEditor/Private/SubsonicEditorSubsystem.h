// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "EditorSubsystem.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SubsonicEditorSubsystem.generated.h"

struct FAssetData;

namespace UE::Subsonic
{
	class USubsonicEventCollection;

	// One collection's contribution to the cross-collection event graph: the events it defines or
	// overrides locally, and the collections it inherits from. Sourced from the Subsonic.CollectionGraph
	// asset tag (or the live definition for unsaved edits) so the editor never loads the assets to
	// enumerate them.
	struct FSubsonicCollectionRegistryEntry
	{
		TArray<FName> LocalEvents;
		TArray<FSoftObjectPath> Parents;
	};

	/**
	 * Interface to the Subsonic Editor Functionality.
	 */
	UCLASS(MinimalAPI, BlueprintType)
	class USubsonicEditorSubsystem final : public UEditorSubsystem
	{
		GENERATED_BODY()

	public:
		void Initialize(FSubsystemCollectionBase& Collection) override;
		void Deinitialize() override;

		// Rebuilds the action struct child cache (called on initialize,
		// but available to refresh if new modules are loaded or unloaded).
		// Cached to allow for faster iteration over projects with large numbers
		// of registered struct types.
		void RebuildActionStructChildCache();

		// Iterates over cached action struct child pointers.
		void ForEachActionStruct(TFunctionRef<void(const UScriptStruct& Struct)> StructIter) const;

		// Collection registry: aggregates, across all SubsonicEventCollection assets, each collection's
		// locally defined / overridden events and its inheritance parents. Populated from the asset tag
		// without loading the assets, and kept live as assets are added / saved / removed / renamed and as
		// the open editor edits events or references in-process.

		// Visits every registered collection as (collection path, entry) pairs.
		void ForEachCollection(TFunctionRef<void(const FSoftObjectPath& /*Collection*/, const FSubsonicCollectionRegistryEntry& /*Entry*/)> Func) const;

		// Returns the registry entry for a collection, or null when it is not registered.
		const FSubsonicCollectionRegistryEntry* FindCollection(const FSoftObjectPath& Collection) const;

		// Re-derives a collection's entry from its live definition, for edits made before the asset is
		// saved. Broadcasts the change delegate when the entry differs.
		void UpdateCollection(const USubsonicEventCollection& Collection);

		FSimpleMulticastDelegate& GetOnCollectionRegistryChangedDelegate();

		// Per-user event favorites, stored in EditorPerProjectUserSettings (machine-local, never checked
		// in). Keyed by (authoring collection path, event name).

		// Visits every favorite as (collection path, event name) pairs.
		void ForEachFavorite(TFunctionRef<void(const FSoftObjectPath& /*Collection*/, FName /*EventName*/)> Func) const;

		bool IsEventFavorited(const FSoftObjectPath& Collection, FName EventName) const;

		// Adds the favorite when absent, removes it when present.
		void ToggleEventFavorite(const FSoftObjectPath& Collection, FName EventName);

		void RemoveFavorite(const FSoftObjectPath& Collection, FName EventName);

		// Migrates a favorite to a new event name (an event renamed in the editor).
		void RenameFavorite(const FSoftObjectPath& Collection, FName OldEventName, FName NewEventName);

		// Drops every favorite for a collection (the collection asset was deleted).
		void RemoveFavoritesForCollection(const FSoftObjectPath& Collection);

		// Migrates every favorite from one collection path to another (the collection asset was renamed).
		void RemapFavoriteCollection(const FSoftObjectPath& OldPath, const FSoftObjectPath& NewPath);

		// Prunes favorites that no longer resolve to a known collection + local event. Runs on editor load
		// after the registry is populated; migration (rename) is handled explicitly by the callers above.
		void ReconcileFavorites();

		FSimpleMulticastDelegate& GetOnFavoritesChangedDelegate();

	private:
		// Full rescan of every SubsonicEventCollection asset from the asset registry (tags only).
		void RefreshCollectionRegistry();

		// Fills OutEntry from a live collection definition (local event names + parent paths, both sorted).
		void BuildEntryFromCollection(const USubsonicEventCollection& Collection, FSubsonicCollectionRegistryEntry& OutEntry) const;

		// Replaces one source's entry from its asset tag. Returns whether the registry changed. Ignores
		// assets that are not SubsonicEventCollections.
		bool ApplyAssetData(const FAssetData& AssetData);

		// Reads and decodes the collection-graph tag from an FAssetData without loading the asset.
		bool ReadCollectionFromAssetData(const FAssetData& AssetData, FSubsonicCollectionRegistryEntry& OutEntry) const;

		void HandleAssetAdded(const FAssetData& AssetData);
		void HandleAssetRemoved(const FAssetData& AssetData);
		void HandleAssetUpdatedOnDisk(const FAssetData& AssetData);
		void HandleAssetRenamed(const FAssetData& AssetData, const FString& OldObjectPath);
		void HandleFilesLoaded();

		TArray<TWeakObjectPtr<const UScriptStruct>> ActionStructs;

		// Collection path -> its local events and inheritance parents.
		TMap<FSoftObjectPath, FSubsonicCollectionRegistryEntry> CollectionsByPath;

		FSimpleMulticastDelegate OnCollectionRegistryChanged;

		FSimpleMulticastDelegate OnFavoritesChanged;
	};
} // namespace UE::Subsonic
