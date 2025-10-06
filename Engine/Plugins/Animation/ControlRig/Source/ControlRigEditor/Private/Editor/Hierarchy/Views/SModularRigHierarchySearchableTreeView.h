// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Hierarchy/ModularRigHierarchyTreeDelegates.h"
#include "Widgets/SCompoundWidget.h"

class SModularRigTreeView;

class SSearchableModularRigTreeView : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SSearchableModularRigTreeView) {}
		SLATE_ARGUMENT(FModularRigTreeDelegates, RigTreeDelegates)
		SLATE_ARGUMENT(FText, InitialFilterText)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SSearchableModularRigTreeView() {}
	TSharedRef<SModularRigTreeView> GetTreeView() const { return TreeView.ToSharedRef(); }

private:

	TSharedPtr<SModularRigTreeView> TreeView;
};
