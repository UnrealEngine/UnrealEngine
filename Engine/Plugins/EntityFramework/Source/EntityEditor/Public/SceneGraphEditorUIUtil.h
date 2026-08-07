// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
#include "DataStorage/Handles.h"
#include "ToolMenus.h"

namespace verse
{
	class entity;
	class mesh_component;
}

class UToolMenu;
class SLayeredImage;
class UTypedElementSelectionSet;
struct FTypedElementSelectionOptions;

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
	 *        Pass InvalidRowHandle to skip verse gating.
	 */
	ENTITYEDITOR_API void FillAddEntityMenu(UToolMenu* InMenu, verse::entity* OwningEntity,
		const TFunction<void(verse::entity* CreatedEntity)>& OnEntityCreated = TFunction<void(verse::entity*)>(),
		UE::Editor::DataStorage::RowHandle EditingScopeRow = UE::Editor::DataStorage::InvalidRowHandle);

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

	/**
	  * Uses DisplayEntityErrorNotification to display a standard "entities could not be {operation}" warning notification.
	  *
	  * @param InFailedEntities Entities that failed CanExportEntity in this operation.
	  * @param InOperationName Verb fragment used in the title ("copied", "cut", "duplicated").
	  */
	ENTITYEDITOR_API void NotifyOfFailedExport(
		const TArrayView<const verse::entity*> InFailedEntities,
		const FText& InOperationName);

	/*
	 * Add an "Attach To" submenu to InSection that shows an entity picker for reparenting. SelectedEntities
	 *  is expected to have entities from the same UWorld. Candidates for attachment will be other entities
	 *  in the same world that are not in the subtree of any selected entities.
	 */
	ENTITYEDITOR_API void AddAttachToEntitySubMenu(
		FToolMenuSection& InSection,
		TArrayView<const TNotNull<verse::entity*>> SelectedEntities);
	
	/** Adds override operation menu entries like Reset Prefab to the given section if the selection allows it. */
	ENTITYEDITOR_API void AddEntityOverrideOperationsMenuOptions(FToolMenuSection& Section, TConstArrayView<TNotNull<verse::entity*>> Selection);

	/**
	 * Helper that takes a list of entities and splits it based on whether each entry has some owner
	 *  in the given list. Avoids retraversing hierarchies when possible.
	 *
	 * @param InputToSplit The input we're partitioning
	 * @param ListToCheck The list we're checking against, can be same as InputToSplit if we're looking for top level elements
	 * @param OutHasOwnerInSet If not null, included items are placed here (function resets it before use)
	 * @param OutNoOwnerInSet If not null, excluded items are placed here (function resets it before use)
	 * @param bIncludeSelfAsOwner When true, self is considered an owner to include. You'd use false when
	 *   looking for top level entities, for example, and true when just getting anything covered by subtrees.
	 */
	void SplitByHasOwnerInList(
		const TArrayView<const verse::entity*>& InputToSplit,
		const TArrayView<const verse::entity*>& ListToCheck,
		TArray<const verse::entity*>* OutHasOwnerInSet,
		TArray<const verse::entity*>* OutNoOwnerInSet,
		bool bIncludeSelfAsOwner);

	/**
	 * Deselects EntitiesIn from SelectionSet, along with any of their descendants that are currently selected.
	 */
	void DeselectIncludingChildren(
		UTypedElementSelectionSet& SelectionSet,
		const TArrayView<const verse::entity*>& EntitiesIn,
		const FTypedElementSelectionOptions& SelectionOptions);
}//end UE::SceneGraphEditorUIUtil
