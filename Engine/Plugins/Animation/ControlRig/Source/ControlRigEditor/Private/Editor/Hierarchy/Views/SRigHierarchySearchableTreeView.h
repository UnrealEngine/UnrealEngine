// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Hierarchy/RigHierarchyTreeDelegates.h"
#include "Editor/Hierarchy/RigHierarchyTreeDisplaySettings.h"
#include "Internationalization/Text.h"
#include "Widgets/SCompoundWidget.h"

class SRigHierarchyTreeView;
class SSearchBox;

class SRigHierarchySearchableTreeView : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SRigHierarchySearchableTreeView)
		{
		}
		SLATE_ARGUMENT(FRigHierarchyTreeDelegates, RigTreeDelegates)
		SLATE_ARGUMENT(FText, InitialFilterText)
	SLATE_END_ARGS()

	/**
	 * Constructs this widget
	 *
	 * @param InArgs			Slate Arguments
	 * @param InViewName		The name of this view to clearly identify it amongst other rig hierarchies in the control rig editor
	 */
	void Construct(const FArguments& InArgs, const FName& InViewName);

	TSharedRef<SSearchBox> GetSearchBox() const { return SearchBox.ToSharedRef(); }
	TSharedRef<SRigHierarchyTreeView> GetTreeView() const { return TreeView.ToSharedRef(); }
	const FRigHierarchyTreeDisplaySettings& GetDisplaySettings();

private:

	void OnFilterTextChanged(const FText& SearchText);

	FOnGetRigTreeDisplaySettings SuperGetRigTreeDisplaySettings;
	FText FilterText;
	FRigHierarchyTreeDisplaySettings Settings;
	TSharedPtr<SSearchBox> SearchBox;
	TSharedPtr<SRigHierarchyTreeView> TreeView;
};
