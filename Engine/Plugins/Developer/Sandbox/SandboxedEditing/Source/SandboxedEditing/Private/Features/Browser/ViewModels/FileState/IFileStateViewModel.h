// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"

namespace UE::SandboxedEditing
{
struct FFileStateItem;

/** 
 * View model for UI that shows the files added / removed / edited in the sandbox. 
 * 
 * The implementation can vary based on where the UI is displayed, e.g.
 * - Persist files (part of workflow for leaving sandbox)
 * - Sandbox changed files (part of UI for displaying current sandbox details)
 */
class IFileStateViewModel
{
public:
	
	/** @return The items to display */
	virtual const TArray<TSharedPtr<FFileStateItem>>& GetItems() const = 0;
	
	/** @return The columns that should be displayed. */
	virtual TArray<FName> GetDisplayedColumns() const = 0;
	
	/** Invoked when the items change. */
	virtual FSimpleMulticastDelegate& OnItemsChanged() = 0;
	
	virtual ~IFileStateViewModel() = default;
};
}
