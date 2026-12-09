// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "EditorSubsystem.h"
#include "Modules/ModuleManager.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicEditorUserSettings.h"
#include "SubsonicEventCollectionEdits.h"
#include "SubsonicSoundContainer.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SubsonicEditorSubsystem.generated.h"

struct FAssetData;
class FTransactionObjectEvent;

namespace UE::Subsonic::Editor
{
	class FEventCollectionBrowserPreview;
	class FEventCollectionEditor;
	class FSoundContainerPreview;
}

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

		// Returns true when CandidateClass is, or derives from, the class of an object member some action declares that a
		// binding takes, one NoBinding leaves unmarked: on the action, in a nested UStruct, or in any UStruct an instanced
		// UStruct member may hold, such as Play Sound's Attenuation modifier. The object classes the parameter types offer
		// (see USubsonicParameterBagSchema).
		bool IsActionBindableObjectClass(const UClass* CandidateClass) const;

		// Returns true when CandidateClass is, or derives from, the class of an object member some action declares,
		// bindable or not: on the action, in a nested UStruct, or in any UStruct an instanced UStruct member may hold.
		// The asset types actions take, such as the Content Browser tab's first filters.
		bool IsActionObjectClass(const UClass* CandidateClass) const;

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

		// Broadcast after a collection is edited outside its asset editor, such as from a script.
		DECLARE_MULTICAST_DELEGATE_OneParam(FOnCollectionEdited, const USubsonicEventCollection& /*Collection*/);
		FOnCollectionEdited& GetOnCollectionEditedDelegate();

		// Each open Event Collection Editor's selection, held here so an edit made outside the editor can carry it along.
		void SetSelection(const Editor::FEventCollectionEditor& Editor, const USubsonicEventCollection& Collection, const Core::FActionHandle& Selection);
		Core::FActionHandle GetSelection(const Editor::FEventCollectionEditor& Editor) const;
		void RemoveSelection(const Editor::FEventCollectionEditor& Editor);

		// Records what each selection on Collection or a collection inheriting from it points at. Call before an edit made
		// outside Collection's editor.
		void BeginCollectionEdit(const USubsonicEventCollection& Collection);

		// Moves each selection recorded by BeginCollectionEdit to where the edit left it (see Editor::ResolveSelection).
		void EndCollectionEdit(const USubsonicEventCollection& Collection);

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

		/**
		 * Plays the wave of the entry at EntryIndex of Sounds as Play Sound plays it, with the container's values and the
		 * entry's own, on the editor's audio device, so a sound container is heard without a collection asset to play it from.
		 * A preview already playing stops first, as do the collection preview and the editor's own preview of a sound, such as
		 * the Content Browser's.
		 * Returns the preview's id, or -1 when nothing plays: no such entry, an entry with no sound, a sound that fails to
		 * load or that Play Sound does not play there, or no audio device.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		int32 PlaySoundContainerPreview(const FSoundContainer& Sounds, int32 EntryIndex = 0);

		/** Stops the preview playing, fading it out over its entry's release time. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void StopSoundContainerPreview();

		/** Whether PreviewId is the last preview played, and it has not ended or been stopped. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		bool IsSoundContainerPreviewPlaying(int32 PreviewId) const;

		/**
		 * Brings the preview PreviewId, while it plays, in line with the same entry of Sounds: its level, pitch and filters,
		 * and where its window ends. Its start, its fade in, its playback mode and a change of its wave take effect when it
		 * plays again.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void UpdateSoundContainerPreview(int32 PreviewId, const FSoundContainer& Sounds);

		/**
		 * Plays the collection's preview event, as the Content Browser's play button does: on the editor's audio device, until
		 * stopped or until the collection's preview timeout ends it. A preview already playing stops first, as do the sound
		 * container preview and the editor's own preview of a sound. Returns whether it plays: false when the collection has no
		 * public preview event, the event does not execute, or there is no audio device.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		bool PlayEventCollectionPreview(USubsonicEventCollection* Collection);

		/** Stops the collection preview playing, and what it started, at once. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void StopEventCollectionPreview();

		/** Whether the collection's preview plays. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		bool IsEventCollectionPreviewPlaying(const USubsonicEventCollection* Collection) const;

		// Whether the preview of the collection at CollectionPath plays, which the Content Browser asks without loading it.
		bool IsEventCollectionPreviewPlayingAt(const FSoftObjectPath& CollectionPath) const;

		// Favorites

		/**
		 * Returns the events of Collection, local and inherited, that the user has starred, sorted. Favorites are per-user
		 * editor settings, so they are not undoable and don't change the asset.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		TArray<FName> GetFavoriteEvents(USubsonicEventCollection* Collection) const;

		/**
		 * Stars an event, pinning it to the top of the Copy Existing Event menu. An inherited event is
		 * starred in the collection that defines it, so it shows starred in every collection that inherits it. Not undoable.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void AddFavoriteEvent(USubsonicEventCollection* Collection, FName EventName);

		/** Removes an event's star. Not undoable. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void RemoveFavoriteEvent(USubsonicEventCollection* Collection, FName EventName);

		// View settings

		/** How the Copy Existing Event menu groups events. A per-user editor setting. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		ESubsonicEventPickerOrganization GetEventPickerOrganization() const;

		/** Sets how the Copy Existing Event menu groups events, from the next time it opens. Not undoable. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetEventPickerOrganization(ESubsonicEventPickerOrganization Organization);

		/**
		 * Where the user chose to edit actions of ActionType: in the lane editor under their row (Simple) or in the Details panel
		 * (Advanced). A per-user editor setting; an action type with no lane editor always edits in the Details panel.
		 */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		ESubsonicActionEventViewMode GetActionEventViewMode(UScriptStruct* ActionType) const;

		/** Sets where actions of ActionType edit, in every open Event Collection Editor. Not undoable. */
		UFUNCTION(meta = (PythonCallable), Category = "Audio|Subsonic")
		void SetActionEventViewMode(UScriptStruct* ActionType, ESubsonicActionEventViewMode Mode);

	private:
		// Rescans every action struct, the object classes they declare as bindable properties, and the object classes of
		// all their members (see IsActionObjectClass). A compiled-in struct is resident for as long as its module is
		// loaded, so this only runs when a module has come or gone.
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

		// Keeps the registry and favorites current after an undo or redo, including for collections no editor has open.
		void HandleObjectTransacted(UObject* Object, const FTransactionObjectEvent& TransactionEvent);

		// Weak: a module's reflected types are destroyed before the unload notification that marks this
		// stale, so a raw pointer would outlive its class.
		mutable TArray<TWeakObjectPtr<const UScriptStruct>> ActionStructs;
		mutable TSet<TWeakObjectPtr<const UClass>> ActionBindableObjectClasses;
		mutable TSet<TWeakObjectPtr<const UClass>> ActionObjectClasses;
		mutable bool bActionStructCacheStale = true;

		// Collection path -> its local events, local parameters and inheritance parents.
		TMap<FSoftObjectPath, FSubsonicCollectionRegistryEntry> CollectionsByPath;

		FSimpleMulticastDelegate OnCollectionRegistryChanged;

		FSimpleMulticastDelegate OnFavoritesChanged;

		FOnCollectionEdited OnCollectionEdited;

		struct FEditorSelection
		{
			// Identifies the editor only; it removes its entry when destroyed.
			const Editor::FEventCollectionEditor* Editor = nullptr;

			TWeakObjectPtr<const USubsonicEventCollection> Collection;
			Editor::FEventCollectionSelectionSnapshot Snapshot;
		};
		TArray<FEditorSelection> EditorSelections;

		// Set once the first full scan has filled the registry.
		bool bIsCollectionRegistryPopulated = false;
		bool bIsFavoritesReconcilePending = false;

		Editor::AudioHandleTypes::FNameRecency NameRecency;

		// Made by the first preview played.
		TSharedPtr<Editor::FSoundContainerPreview> SoundContainerPreview;

		// Made by the first collection preview played.
		TSharedPtr<Editor::FEventCollectionBrowserPreview> EventCollectionBrowserPreview;
	};
} // namespace UE::Subsonic
