// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Hierarchy/ModularRigHierarchyTreeDelegates.h"
#include "Widgets/SCompoundWidget.h"

class SModularRigTreeView;

class SModularRigHierarchySearchableTreeView : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SModularRigHierarchySearchableTreeView) {}
		SLATE_ARGUMENT(FModularRigHierarchyTreeDelegates, RigTreeDelegates)
		SLATE_ARGUMENT(FText, InitialFilterText)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SModularRigHierarchySearchableTreeView() = default;
	TSharedRef<SModularRigTreeView> GetTreeView() const { return TreeView.ToSharedRef(); }

private:

	TSharedPtr<SModularRigTreeView> TreeView;
};
