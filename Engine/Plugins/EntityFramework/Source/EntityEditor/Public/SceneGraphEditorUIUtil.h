// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "DataStorage/Handles.h"
#include "Templates/FunctionFwd.h"
#include "Textures/SlateIcon.h"
#include "ToolMenus.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

namespace verse
{
	class entity;
	class level_entity;
	class mesh_component;
}

struct FAssetData;
class UToolMenu;
class SLayeredImage;
class UTypedElementSelectionSet;
struct FTypedElementSelectionOptions;
class FEditorModeTools;

// TODO: This is a place to put scene graph and entity helper functions that directly interact with Editor UI
// If a helper function does not interact with any UI systems, it should go in SceneGraphEditorUtil or SceneGraphUtil

namespace UE::SceneGraphEditorUIUtil
{
	/*
	 * Populate the given InMenu with entries to create a new entity from all the available types (including prefabs)
	 * When an item is selected, a new entity of that type is created with OwningEntity as the parent.
	 *
	 * @param OnEntityCreated Callback to run after creating an entity via the menu.
	 * @param EditingScopeRow The surface's verse editing scope row. The menu resolves construct access against it.
	 *        Invalid means the current scope.
	 */
	ENTITYEDITOR_API void FillAddEntityMenu(UToolMenu* InMenu, verse::entity* OwningEntity,
		const TFunction<void(verse::entity* CreatedEntity)>& OnEntityCreated = TFunction<void(verse::entity*)>(),
		FTedsRowHandle EditingScopeRow = FTedsRowHandle{});

	/**
	 * Adds the "Add Entity" submenu to InSection. Without a ParentEntity, new entities go under the root of the current editing scope: the
	 * level entity in the level editor, the archetype while a prefab is edited in place, the root entity in the prefab editor.
	 * The new entity is selected in the editing scope's selection set. Must be called while the surface's editing scope is pushed, i.e. from
	 * the context menu fill.
	 *
	 * @param OnEntityCreated Optional callback to run after creating an entity via the menu, e.g. to reveal it in the surface's tree.
	 */
	ENTITYEDITOR_API void AddAddEntitySubMenu(FToolMenuSection& InSection, verse::entity* ParentEntity,
		TFunction<void(verse::entity* ParentEntity, verse::entity* CreatedEntity)> OnEntityCreated = nullptr);

	/*
	 * Util function to add a command that has not been implemented yet to a menu section. This automatically disables
	 * the menu entry with a tooltip explaining it has not been implemented yet.
	 */
	ENTITYEDITOR_API FToolMenuEntry& AddNYIMenuEntry(FToolMenuSection& InSection, const TSharedPtr<const FUICommandInfo>& InCommand);

	/*
	 * Util function to add a menu entry not been implemented yet to a menu section. This automatically disables
	 * the menu entry with a tooltip explaining it has not been implemented yet.
	 */
	ENTITYEDITOR_API FToolMenuEntry& AddNYIMenuEntry(FToolMenuSection& InSection, const FName InName, const TAttribute<FText>& InLabel, const TAttribute<FText>& InToolTip, const TAttribute<FSlateIcon>& InIcon, const FToolUIActionChoice& InAction, const EUserInterfaceActionType UserInterfaceActionType = EUserInterfaceActionType::Button, const FName InTutorialHighlightName = NAME_None);

	/*
	 * Display a standard notification for any entity related editor workflows that are not supported (e.g rename and copy/paste)
	 */
	ENTITYEDITOR_API void DisplayEntityErrorNotification(const FText& NotificationTitle, const FText& NotificationSubText);

	/** Shows a failure editor notification. */
	ENTITYEDITOR_API void ShowFailureNotification(const FText& InText);

	/**
	  * Uses DisplayEntityErrorNotification to display a standard "entities could not be {operation}" warning notification.
	  *
	  * @param InFailedEntities Entities that failed CanExportEntity in this operation.
	  * @param InOperationName Verb fragment used in the title ("copied", "cut", "duplicated").
	  */
	ENTITYEDITOR_API void NotifyOfFailedExport(
		TArrayView<const TNotNull<const verse::entity*>> InFailedEntities,
		const FText& InOperationName);

	/**
	 * Add an "Attach To" submenu to InSection that shows an entity picker for reparenting. SelectedEntities
	 *  is expected to have entities from the same UWorld. Candidates for attachment will be other entities
	 *  in the same world that are not in the subtree of any selected entities.
	 * 
	 * @param InSection Menu section to add this menu to
	 * @param SelectedEntities Selected entities to attach to parent entity chosen via this menu.
	 * @param InPickerModeTools ModeManager, used to start the viewport picker using the eyedropper icon. Optional; if it's not used or not valid, the eyedropper button will not appear
	 */
	ENTITYEDITOR_API void AddAttachToEntitySubMenu(
		FToolMenuSection& InSection,
		TArrayView<const TNotNull<verse::entity*>> SelectedEntities,
		TWeakPtr<FEditorModeTools> InPickerModeTools = nullptr);
	
	/** Adds override operation menu entries like Reset Prefab to the given section if the selection allows it. */
	ENTITYEDITOR_API void AddEntityOverrideOperationsMenuOptions(FToolMenuSection& Section, TConstArrayView<TNotNull<verse::entity*>> Selection);

	/**
	 * Adds a "Replace With Prefab" submenu to InSection, listing the same entity types as the Add Entity submenu. Choosing a type
	 * replaces every selected entity that has a parent, other than a prefab's root entity, with a new instance of that type,
	 * keeping the world transform of the replaced entity (see UE::SceneGraphEditorUtil::ReplaceEntity).
	 * Prefabs derived from the selected prefabs are listed first.
	 * Nothing is added if no selected entity can be replaced.
	 * Must be called while the surface's verse editing scope is pushed, i.e. from the context menu fill; construct access
	 * is resolved against that scope like the Add Entity submenu.
	 *
	 * @param InSection Menu section to add the submenu to.
	 * @param SelectedEntities Selected entities to replace.
	 */
	ENTITYEDITOR_API void AddReplaceEntitySubMenu(FToolMenuSection& InSection, TConstArrayView<TNotNull<verse::entity*>> SelectedEntities);

	/**
	 * Adds the level entity's prefab operations to InSection: a "Replace With Prefab" submenu listing the prefabs created from
	 * level_entity that the level may reference, and "Reset to Default Level Entity" when the level entity is
	 * a prefab instance. Both keep the child entities added to the level but not its components or the previous prefab's
	 * children (see UE::SceneGraphEditorUtil::ReplaceLevelEntity). When the level entity cannot be replaced, a single disabled
	 * entry gives the reason instead (see UE::SceneGraphEditorUtil::CanReplaceLevelEntity).
	 *
	 * @param InSection Menu section to add the entries to.
	 * @param LevelEntity The level entity to replace.
	 */
	ENTITYEDITOR_API void AddReplaceLevelEntityMenuEntries(FToolMenuSection& InSection, TNotNull<verse::level_entity*> LevelEntity);

	/** A prefab created from level_entity, directly or through another level prefab, as listed by GatherLevelPrefabs. */
	struct FLevelPrefabEntry
	{
		FText DisplayName;
		FSlateIcon Icon;
		FTopLevelAssetPath ClassPath;
		FSoftObjectPath AssetPath;
	};

	/**
	 * Lists the level prefabs on disk or in memory, sorted by display name. The entity type registry keeps them out of its list because
	 * they are not placeable, so they come from the asset registry. Abstract and deprecated prefabs are left out.
	 *
	 * @param IsListed Whether the caller may use the prefab asset, e.g. by the asset reference rules of whoever would reference it.
	 */
	ENTITYEDITOR_API TArray<FLevelPrefabEntry> GatherLevelPrefabs(TFunctionRef<bool(const FAssetData& PrefabAsset)> IsListed);

}//end UE::SceneGraphEditorUIUtil
