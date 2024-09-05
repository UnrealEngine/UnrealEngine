// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "UObject/NameTypes.h"
#include "WorldHierarchyColumns.h"

class SWorldHierarchyImpl;

namespace UE::WorldBrowser
{
	/**
	 * Saves the column visibilities that SWorldHierarchyImpls should have as they are re-created.
	 * Remember: SWorldHierarchyImpls is recreated every time a UWorld is opened. This class saves the column visibility states, so it can be restored.
	 */
	class FColumnVisibilityState
	{
	public:

		/** Makes Widget show the columns saved in this object. */
		void ApplyStateTo(SWorldHierarchyImpl& Widget) const;
		
		/** Saves the column visibility state from Widget into this object.*/
		void CaptureState(const SWorldHierarchyImpl& Widget);

		/** @return Whether the column is known and supposed to be visible */
		bool IsColumnVisible(FName ColumnId) const;
		
		/** @return Whether ColumnId was a known column and was set to bShouldBeVisible. */
		bool SetVisibilityIfValidColumn(FName ColumnId, bool bShouldBeVisible);

	private:

		TMap<FName, bool> VisibilityStates
		{
			{ WorldHierarchy::HierarchyColumns::ColumnID_LevelLabel, true },
			{ WorldHierarchy::HierarchyColumns::ColumnID_EditorVisibility, true },
			{ WorldHierarchy::HierarchyColumns::ColumnID_GameVisibility, false }, // Hidden by default
			{ WorldHierarchy::HierarchyColumns::ColumnID_LightingScenario, true },
			{ WorldHierarchy::HierarchyColumns::ColumnID_Lock, true },
			{ WorldHierarchy::HierarchyColumns::ColumnID_Save, true },
			{ WorldHierarchy::HierarchyColumns::ColumnID_Color, true },
			{ WorldHierarchy::HierarchyColumns::ColumnID_Kismet, true },
		};
	};
}

