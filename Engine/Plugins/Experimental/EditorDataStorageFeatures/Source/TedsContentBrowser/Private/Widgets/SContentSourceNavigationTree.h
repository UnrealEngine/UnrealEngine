// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FNavigableContentViewSpec;
class SBox;
class SNavigableContentView;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class SHierarchyViewer;

	namespace QueryStack
	{
		class IRowNode;
	}
}

namespace TedsContentBrowser::Private
{
	/**
	 * The navigation tree of SNavigableContentView, in the sources panel: the navigable rows below the root of the view, as the path
	 * view of SContentBrowser. A click on a folder goes to it, and a Ctrl+click goes to several folders
	 */
	class SContentSourceNavigationTree final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SContentSourceNavigationTree) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView);

	private:
		// The tests read the tree and click its rows
		friend class ::FNavigableContentViewSpec;

		// Makes NavigationTree, which shows the rows of MakeNavigationTreeQueryStack
		TSharedRef<SWidget> MakeNavigationTree();

		// Returns a new query stack for the navigation tree: every navigable row below the root of InView
		TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeNavigationTreeQueryStack(const SNavigableContentView& InView) const;

		// Replaces NavigationTree by a new tree with the same expanded rows
		void RebuildNavigationTree();

		// Rebuilds the tree when the view shows or hides its root as the All folder
		void OnShowSettingChanged();

		// Returns the paths of the rows of NavigationTree which are expanded, including the rows below a collapsed row, and each path of
		// PendingExpandedTreePaths
		TArray<FString> FindExpandedTreePaths(const SNavigableContentView& InView) const;

		// Keeps the paths of the expanded rows for the next view of the settings name of the view
		void SaveExpandedTreePaths(const SNavigableContentView& InView);

		// Expands the rows of PendingExpandedTreePaths once the tree has its rows, and tells the view that the navigable rows changed
		void OnNavigableRowsChanged();

		// Goes to the rows selected in the tree
		void OnNavigationTreeSelectionChanged(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo);

		void SelectCurrentFoldersInTree();

		TWeakPtr<SNavigableContentView> View;

		UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;

		TSharedPtr<UE::Editor::DataStorage::SHierarchyViewer> NavigationTree;

		// The rows of NavigationTree, from MakeNavigationTreeQueryStack
		TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode> NavigationTreeRows;

		// Holds NavigationTree, which RebuildNavigationTree replaces
		TSharedPtr<SBox> NavigationTreeBox;

		// The paths of the rows which OnNavigableRowsChanged expands once NavigationTree has its rows
		TArray<FString> PendingExpandedTreePaths;

		// The current folders of the view, and their paths, when SelectCurrentFoldersInTree last opened their parents in a tree with rows
		TArray<UE::Editor::DataStorage::RowHandle> ParentsExpandedFolders;
		TArray<FString> ParentsExpandedFolderPaths;

		// True while NavigationTree shows the root of the view as the All folder
		bool bShowsAllFolder = false;

		// True while this widget sets the tree selection itself, so the selection change does not navigate again
		bool bSuppressTreeSelectionNavigation = false;

		// True while a selection in the tree changes the current folders
		bool bIsNavigatingFromTree = false;
	};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceNavigationTree>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
