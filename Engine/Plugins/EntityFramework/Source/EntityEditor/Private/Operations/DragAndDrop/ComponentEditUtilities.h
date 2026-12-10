// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "DataStorage/Handles.h"
#include "Templates/NonNullPointer.h"
#include "UObject/SoftObjectPath.h"

struct FAssetData;
namespace verse
{
	class entity;
}

/** Adding a component class to an entity, for the PlaceComponentClass drop operation */
namespace UE::EntityEditor::ComponentEdit
{
	/**
	 * Checks whether ComponentClass can be added to Target, replacing the component in the same <final_super> slot.
	 * Refused for the level entity, an entity in a locked level or outside the prefab edited in place, one that already has exactly
	 * that class, or a class the scope can't construct.
	 *
	 * @param OutReason Why it is refused, or what placing it would do.
	 */
	bool CanAddOrReplaceComponent(TNotNull<verse::entity*> Target, TSubclassOf<verse::component> ComponentClass,
		FText* OutReason = nullptr, FTedsRowHandle EditingScopeRow = FTedsRowHandle{});

	/** The component of Target in ComponentClass's <final_super> slot, which adding ComponentClass would replace; null when the slot is free or holds exactly that class. */
	verse::component* FindComponentToReplace(TNotNull<const verse::entity*> Target, TSubclassOf<verse::component> ComponentClass);

	/** Adds ComponentClass to Target if CanAddOrReplaceComponent allows it, destroying the slot's current occupant. Returns the new component. */
	verse::component* AddOrReplaceComponent(TNotNull<verse::entity*> Target, TSubclassOf<verse::component> ComponentClass,
		FText* OutReason = nullptr, FTedsRowHandle EditingScopeRow = FTedsRowHandle{});

	/** Selects Entity again if the editing scope's selection set has it, so Details shows a component just added to it. Invalid scope row means the current scope. */
	void RefreshEntitySelection(TNotNull<verse::entity*> Entity, FTedsRowHandle EditingScopeRow = FTedsRowHandle{});

	/**
	 * Gives a class a TEDS asset row while it lives, so drop operations can read a dragged class: classes aren't in the asset registry.
	 * Does nothing when the class already has a row, and only removes the row it added.
	 */
	class FScopedClassAssetRow
	{
	public:
		explicit FScopedClassAssetRow(const FAssetData& ClassAssetData);
		~FScopedClassAssetRow();
		UE_NONCOPYABLE(FScopedClassAssetRow);

	private:
		UE::Editor::DataStorage::RowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;
		FSoftObjectPath Path;
	};
}

