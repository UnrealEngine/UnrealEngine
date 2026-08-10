// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

class SDockTab;
class SWindow;

namespace UE::Editor::DataStorage
{
	class FHierarchyViewerData;
	class SHierarchyViewer;
	namespace QueryStack
	{
		class FHierarchyAncestorsNode;
		class FQueryNode;
		class FRowQueryResultsNode;
	}
}

class SPlaceholderFixupTool : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPlaceholderFixupTool) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<SDockTab>& InOwnerTab, const TSharedPtr<SWindow>& InOwnerWindow);

private:
	TSharedPtr<UE::Editor::DataStorage::FHierarchyViewerData> HierarchyData;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::FQueryNode> PlaceholderQueryNode;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::FRowQueryResultsNode> PlaceholderRowsNode;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::FHierarchyAncestorsNode> HierarchyAncestorsNode;
	TSharedPtr<UE::Editor::DataStorage::SHierarchyViewer> HierarchyViewer;
};
