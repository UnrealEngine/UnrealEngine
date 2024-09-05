// Copyright Epic Games, Inc. All Rights Reserved.

#include "ColumnVisibilityState.h"

#include "SWorldHierarchyImpl.h"

namespace UE::WorldBrowser
{
	void FColumnVisibilityState::ApplyStateTo(SWorldHierarchyImpl& Widget) const
	{
		for (const TPair<FName, bool>& VisibilityState : VisibilityStates)
		{
			Widget.SetColumnVisible(VisibilityState.Key, VisibilityState.Value);
		}
	}

	void FColumnVisibilityState::CaptureState(const SWorldHierarchyImpl& Widget)
	{
		for (TPair<FName, bool>& VisibilityState : VisibilityStates)
		{
			VisibilityState.Value = Widget.IsColumnVisible(VisibilityState.Key);
		}
	}

	bool FColumnVisibilityState::IsColumnVisible(FName ColumnId) const
	{
		const bool* bIsVisible = VisibilityStates.Find(ColumnId);
		return bIsVisible && *bIsVisible;
	}

	bool FColumnVisibilityState::SetVisibilityIfValidColumn(FName ColumnId, bool bShouldBeVisible)
	{
		if (ColumnId == WorldHierarchy::HierarchyColumns::ColumnID_LevelLabel)
		{
			return false;
		}

		if (bool* bIsVisible = VisibilityStates.Find(ColumnId))
		{
			*bIsVisible = bShouldBeVisible;
			return true;
		}
		return false;
	}
}
