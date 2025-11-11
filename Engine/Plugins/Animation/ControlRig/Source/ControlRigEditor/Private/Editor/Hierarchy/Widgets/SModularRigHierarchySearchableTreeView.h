// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Hierarchy/ModularRigHierarchyTreeDelegates.h"
#include "Widgets/SCompoundWidget.h"

class SModularRigHierarchyTreeView;

class SModularRigHierarchySearchableTreeView : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SModularRigHierarchySearchableTreeView) {}
		SLATE_ARGUMENT(FModularRigHierarchyTreeDelegates, RigTreeDelegates)
		SLATE_ARGUMENT(FText, InitialFilterText)
	SLATE_END_ARGS()

	/** 
	 * Constructs this widget 
	 * 
	 * @param InArgs			Slate Arguments
	 * @param InViewName		The name of this view to clearly identify it amongst other rig hierarchies in the control rig editor
	 */
	void Construct(const FArguments& InArgs, const FName& InViewName);

	virtual ~SModularRigHierarchySearchableTreeView() = default;
	TSharedRef<SModularRigHierarchyTreeView> GetTreeView() const { return TreeView.ToSharedRef(); }

private:

	TSharedPtr<SModularRigHierarchyTreeView> TreeView;
};
