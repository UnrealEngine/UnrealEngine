// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/UEdMode.h"
#include "DataStorage/Handles.h"
#include "UnrealEdMisc.h"
#include "UObject/ObjectSaveContext.h"

#include "EntityPrefabEditorMode.generated.h"

#define UE_API ENTITYEDITOR_API

class AActor;
class UEntityPrefab;
namespace verse
{
class entity;
}

/**
 * Editor mode class for entity prefab in-place editing.
 * 
 * The mode may "enter" instances of prefabs in a level to edit their archetypes through the level editor. This places the archetype directly into
 * the level at the position of the instance, while hiding the instance. The archetype is parented to a temporary transient entity to prevent it from
 * being saved in the level. Nested prefabs may be entered consecutively resulting in a path of prefabs that are being edited.
 */
UCLASS(MinimalAPI)
class UEntityPrefabEditorMode : public UEdMode
{
	GENERATED_BODY()
public:
	static UE_API const FEditorModeID EM_EntityPrefabEditorModeId;
	
public:
	struct FEntry
	{
		/** The entity instance that is part of the level. */
		TObjectPtr<verse::entity> Instance;
		/** The archetype the instance is based on. */
		TObjectPtr<verse::entity> Archetype;
		/** A transient entity which the archetype is parented to during editing. */
		TObjectPtr<verse::entity> TempParent;
		/** The prefab asset that's being edited. */
		TObjectPtr<UEntityPrefab> Prefab;
	};

	enum class EHandleChanges
	{
		/** Ignore changes made and let version control handle them. */
		Ignore,
		/** Save all changes to the assets. */
		Save,
		/** Discard all changes. */
		Discard,
		/** Ask the user whether they want to save or discard the changes. */
		PromptUser,
	};
	
	struct FSearchResult
	{
		/** The root entity instance that is part of the level. */
		TNotNull<verse::entity*> Instance;
		/** The CDO archetype the instance is based on. */
		TNotNull<verse::entity*> Archetype;
		/** The entity prefab of the CDO archetype. */
		TNotNull<UEntityPrefab*> Prefab;
	};	

public:
	/**
	 * Checks if the in-place editor mode cvar is enabled.
	 * @returns True if the in-place editor mode cvar is enabled, otherwise false.
	 */
	static UE_API bool IsEnabled();
	/**
	 * Helper function to start the entity prefab editor mode for the given entity (if possible).
	 * @param EditorModeTools The editor mode tools in which the mode should be started.
	 * @param Entity The entity instance whose prefab asset should be opened in the mode.
	 * @returns True if entity's prefab asset was successfully opened in the mode.
	 */
	static UE_API bool TryStartEditMode(FEditorModeTools& EditorModeTools, TNotNull<verse::entity*> Entity);
	/**
	 * Helper function to find an entity prefab for the entity instance that may be edited by the mode.
	 * @param EditorModeTools The editor mode tools in which the mode would reside.
	 * @param Entity The entity instance to inspect for a prefab asset to open in the mode.
	 * @returns A valid search result if the entity has a prefab asset that may be opened in the mode.
	 */
	static UE_API TOptional<FSearchResult> FindPrefabForEditMode(const FEditorModeTools& EditorModeTools, TNotNull<verse::entity*> Entity);
	/**
	 * Tries to find a valid prefab instance in the entity's hierarchy to be edited, without considering already opened prefab assets.
	 * @param Entity The entity instance to inspect for a prefab asset to open in the mode.
	 * @returns A valid search result if the entity has a prefab asset that may be opened in the mode.
	 */
	static UE_API TOptional<FSearchResult> FindPotentiallyEditablePrefab(TNotNull<verse::entity*> Entity);

	/**
	 * Checks whether an entity may be used as a parent/drop target given the active in-place editing session. While a prefab is being edited in 
	 * place, only entities that belong to that prefab (the current archetype or one of its descendants) are valid targets.
	 * @param Entity The candidate target entity.
	 * @param OutOptionalError Optional message populated with the reason when the target is rejected.
	 * @returns False only when editing in place and the entity is outside the prefab being edited, otherwise true.
	 */
	static UE_API bool IsValidEditInPlaceDropTarget(TNotNull<const verse::entity*> Entity, FText* OutOptionalError = nullptr);

	UE_API UEntityPrefabEditorMode();
	UE_API virtual ~UEntityPrefabEditorMode() override;

	// Begin UEdMode
	UE_API virtual void Enter() override;
	UE_API virtual void Exit() override;
	UE_API virtual void ModeTick(float DeltaTime) override;
	UE_API virtual void CreateToolkit() override;
	UE_API virtual bool IsCompatibleWith(FEditorModeID OtherModeID) const override;
	UE_API virtual bool IsSelectionAllowed(const FTypedElementHandle& InHandle, bool bInSelection) const override;
	UE_API virtual bool IsSelectionDisallowed(const FTypedElementHandle& InHandle, bool bInSelection) const override;
	UE_API virtual bool IsEditingDisallowed(AActor* InActor) const override;
	UE_API virtual bool IsOperationSupportedForCurrentAsset(EAssetOperation InOperation) const override;
	// End UEdMode

	/** Returns the current entity instance that's being edited. */
	UE_API verse::entity* GetCurrentInstance() const;
	/** Returns the current entity CDO archetype that's being edited. */
	UE_API verse::entity* GetCurrentArchetype() const;
	/** Returns the current entity that's being edited. */
	UE_API UEntityPrefab* GetCurrentPrefab() const;
	/** The prefab "path". Returns all entries that were stepped into to be edited. The last element is the "current" entry. */
	const TArray<FEntry>& GetEntries() const { return Entries; }
	
	/**
	 * Tries to find a valid prefab instance in the entity's hierarchy to be edited by this mode, also considering already opened prefab assets.
	 * @param Entity The entity instance to inspect for a prefab asset to open in the mode.
	 * @returns A valid search result if the entity has a prefab asset that may be opened in the mode.
	 */
	UE_API TOptional<FSearchResult> FindEditablePrefab(TNotNull<verse::entity*> Entity) const;
	/**
	 * Opens the entity's prefab asset in the level, if it valid for editing.
	 * @param Entity The entity instance whose prefab asset should be opened in the level.
	 * @returns True if the mode successfully opened the entity's prefab asset in the level.
	 */
	UE_API bool StepInto(TNotNull<verse::entity*> Entity);
	/**
	 * Leaves the editing mode of the current entry.
	 */
	UE_API void StepOut();
	/**
	 * Leaves the editing mode of all entries and optionally process changes.
	 * @param HandleChanges A setting on how changes to the opened prefab assets should be handled.
	 */
	UE_API void StepOutAll(EHandleChanges HandleChanges);
	/**
	 * Helper function to exit the mode entirely through its mode manager.
	 * @param HandleChanges A setting on how changes to the opened prefab assets should be handled.
	 */
	UE_API void Deactivate(EHandleChanges HandleChanges);
	/**
	 * Tries to open the currently selected entity's prefab asset in the level.
	 * @returns True if the mode successfully opened the selected entity's prefab asset.
	 */
	UE_API bool StepIntoSelection();
	/**
	 * Checks if opening the currently selected entity's prefab asset is possible for this mode.
	 * @returns True if opening the currently selected entity's prefab asset is possible for this mode, otherwise false.
	 */
	UE_API bool CanStepIntoSelection() const;

protected:
	UE_API void SelectEntity(verse::entity* Entity);
	UE_API bool CheckOutPrefab(TNotNull<UEntityPrefab*> Prefab);
	UE_API bool StepIntoInternal(TNotNull<verse::entity*> Instance, TNotNull<verse::entity*> Archetype, TNotNull<UEntityPrefab*> Prefab);
	UE_API void ProcessChanges(EHandleChanges HandleChanges);
	UE_API void OnPreBeginPIE(bool bSimulate);
	UE_API void OnAssetsPreDelete(const TArray<UObject*>& Objects);
	UE_API void OnPackageReload(EPackageReloadPhase Phase, FPackageReloadedEvent* Event);
	UE_API void OnObjectsReplaced(const TMap<UObject*, UObject*>& Map);
	UE_API void OnObjectPreSave(UObject* Object, FObjectPreSaveContext Context);
	UE_API void OnAssetOpen(UObject* Asset);
	UE_API void OnActorDestroyed(AActor* InActor);
	UE_API void OnMapChanged(UWorld* World, EMapChangeType ChangeType);
	UE_API void OnEditorPreExit();
	UE_API void OnPasteActors(const TArray<AActor*>& Actors);
	
	bool IsEditingObject(TNotNull<const UObject*> Object) const;
	
protected:
	/** Ordered entries for entities that have been "opened" for editing. */
	TArray<FEntry> Entries;
	/** Ordered entries for prefab assets that have been "opened" for editing. Includes all prefabs of the session that were "stepped into". */
	TArray<TObjectPtr<UEntityPrefab>> OpenPrefabs;

	FDelegateHandle OnActorDestroyedHandle;

private:
	void UpdateEngineShowFlags();
	bool IsEntitySelectionAllowed(verse::entity* Entity) const;

	/** Pushes a scope row carrying the prefab's escalated verse scope under the level editors root (anchor) scope */
	void PushPrefabScope();
	/** Pops the current prefab scope row and reparents the level editor anchor toward the level editor root scope. */
	void PopPrefabScope();

	/** Tags every entity and component row in the current prefab's subtree with FEditInPlaceTag so per-row consumers can resolve the escalated scope. */
	void AddEditInPlaceTagsToActivePrefab();
	/** Removes FEditInPlaceTag from every entity and component row this mode tagged. */
	void RemoveEditInPlaceTags();

	/** Registers the observers that tag rows added to the active prefab while editing */
	void RegisterEditInPlaceObservers();
	void UnregisterEditInPlaceObservers();

	/** True if Entity is the current prefab archetype or a descendant of it. */
	bool IsEntityInActivePrefab(const verse::entity* Entity) const;

	bool bAllowIsolateRendering = true;

	/** The level editor anchor row reparented beneath the prefab stack while editing. Snapshotted in Enter(). */
	UE::Editor::DataStorage::RowHandle LevelEditorAnchorRow = UE::Editor::DataStorage::InvalidRowHandle;
	/** The anchor's original parent (the level editor root holder), restored when the stack empties and in Exit(). */
	UE::Editor::DataStorage::RowHandle SavedAnchorParentRow = UE::Editor::DataStorage::InvalidRowHandle;

	/** One scope row per stepped-into prefab, each carrying that prefab's FEscalatedEditingVerseScope. The last element is the current prefab. */
	TArray<UE::Editor::DataStorage::RowHandle> PrefabScopeStack;
	/** Entity/Component rows this mode tagged with FEditInPlaceTag. Tracked so they can be easily untagged on step out / exit. */
	TArray<UE::Editor::DataStorage::RowHandle> EditInPlaceTaggedRows;

	/** Observers that tag rows added to the active prefab while editing. Registered in Enter(), unregistered in Exit(). */
	UE::Editor::DataStorage::QueryHandle EntityAddObserverQuery = UE::Editor::DataStorage::InvalidQueryHandle;
	UE::Editor::DataStorage::QueryHandle ComponentAddObserverQuery = UE::Editor::DataStorage::InvalidQueryHandle;

	/** Set by TEDS observers when an entity or component joins the prefab, triggers update to isolate rendering in next ModeTick. */
	bool bPendingRenderUpdate = false;
};

#undef UE_API
