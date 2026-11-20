// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "EditorSubsystem.h"
#include "Modules/ModuleManager.h"
#include "SubsonicAudioHandleTypes.h"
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

	// One collection's contribution to the cross-collection event graph: the events and parameters it
	// defines or overrides locally, and the collections it inherits from. Sourced from the
	// Subsonic.CollectionGraph asset tag (or the live definition for unsaved edits) so the editor never
	// loads the assets to enumerate them.
	struct FSubsonicCollectionRegistryEntry
	{
		TArray<FName> LocalEvents;
		TArray<FName> LocalParameters;
		TArray<FSoftObjectPath> Parents;

		// Every tag the collection's own names carry, sorted.
		TArray<FName> AudioHandleTags;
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

		// Iterates the cached action structs, ordered by display name. Rescans first when a module has
		// loaded or unloaded since the last scan.
		void ForEachActionStruct(TFunctionRef<void(const UScriptStruct& Struct)> StructIter) const;

		// Returns true when CandidateClass is, or derives from, an object class that some action declares
		// as a bindable property.
		bool IsActionBindableObjectClass(const UClass* CandidateClass) const;

		// Collection registry: aggregates, across all SubsonicEventCollection assets, each collection's
		// locally defined / overridden events, its locally declared parameters, its inheritance
		// parents, and the tags of its own names. Populated from the asset tag without loading the assets, and kept live as assets are
		// added / saved / removed / renamed and as the open editor edits events, parameters or
		// references in-process.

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

		// Which data names the user used most recently, for ordering the name lists. Kept for the editor session.
		Editor::AudioHandleTypes::FNameRecency& GetNameRecency();
		const Editor::AudioHandleTypes::FNameRecency& GetNameRecency() const;

	private:
		// Rescans every action struct and the object classes they declare as bindable properties. A
		// compiled-in struct is resident for as long as its module is loaded, so this only runs when a
		// module has come or gone.
		void RebuildActionStructCache() const;

		// Full rescan of every SubsonicEventCollection asset from the asset registry (tags only).
		void RefreshCollectionRegistry();

		// Fills OutEntry from a live collection definition: local event names, local parameter names,
		// parent paths and the tags of its own names, each sorted.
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
		void HandleModulesChanged(FName ModuleName, EModuleChangeReason ChangeReason);

		// Weak: a module's reflected types are destroyed before the unload notification that marks this
		// stale, so a raw pointer would outlive its class.
		mutable TArray<TWeakObjectPtr<const UScriptStruct>> ActionStructs;
		mutable TSet<TWeakObjectPtr<const UClass>> ActionBindableObjectClasses;
		mutable bool bActionStructCacheStale = true;

		// Collection path -> its local events, local parameters and inheritance parents.
		TMap<FSoftObjectPath, FSubsonicCollectionRegistryEntry> CollectionsByPath;

		FSimpleMulticastDelegate OnCollectionRegistryChanged;

		FSimpleMulticastDelegate OnFavoritesChanged;

		Editor::AudioHandleTypes::FNameRecency NameRecency;
	};
} // namespace UE::Subsonic
