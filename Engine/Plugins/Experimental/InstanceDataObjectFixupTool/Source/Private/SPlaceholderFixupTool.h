// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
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

	void SelectRow(UE::Editor::DataStorage::RowHandle Row);

private:
	void SelectRowInternal(UE::Editor::DataStorage::RowHandle Row);
	bool IsViewerPopulated() const;
	void OnViewerModelChanged();

	UE::Editor::DataStorage::RowHandle PendingRowToSelect = UE::Editor::DataStorage::InvalidRowHandle;

	TSharedPtr<UE::Editor::DataStorage::FHierarchyViewerData> HierarchyData;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::FQueryNode> PlaceholderQueryNode;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::FRowQueryResultsNode> PlaceholderRowsNode;
	TSharedPtr<UE::Editor::DataStorage::QueryStack::FHierarchyAncestorsNode> HierarchyAncestorsNode;
	TSharedPtr<UE::Editor::DataStorage::SHierarchyViewer> HierarchyViewer;
};
