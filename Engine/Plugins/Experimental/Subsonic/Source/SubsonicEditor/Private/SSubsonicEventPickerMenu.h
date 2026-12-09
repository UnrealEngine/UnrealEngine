// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEditorUserSettings.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class ITableRow;
class SSearchBox;
class STableViewBase;

namespace UE::Subsonic::Editor
{
	// Invoked with the chosen event's (event name, authoring collection) when a leaf row is picked.
	DECLARE_DELEGATE_TwoParams(FOnSubsonicEventPicked, FName /*EventName*/, const FSoftObjectPath& /*SourceCollection*/);

	// Cross-collection event picker for the Add Event split button. A tree grouped by collection-event
	// inheritance: collections are branch nodes nested by inheritance, and each event a collection defines
	// or overrides is a leaf under it. Favorited events are grouped at the top under a non-expandable
	// Favorites header. The tree structure is sourced from the editor collection registry without loading
	// any asset; per-row description and action count resolve lazily on demand.
	class SSubsonicEventPickerMenu : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicEventPickerMenu) { }
			SLATE_EVENT(FOnSubsonicEventPicked, OnEventPicked)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		~SSubsonicEventPickerMenu();

	private:
		struct FPickerNode
		{
			enum class ENodeKind : uint8
			{
				Favorites, // non-expandable section header; its children are the favorited event leaves
				Collection,
				Folder,    // content-directory grouping node, used by the Folder organization mode
				Event
			};

			ENodeKind Kind = ENodeKind::Collection;

			FSoftObjectPath Collection;

			FName EventName;
			bool bIsOverride = false;
			bool bIsFavorite = false;

			// Folder nodes only: the directory segment shown on the row, the accumulated display path shown
			// as the row tooltip, and the real accumulated package path used to pick the folder icon.
			FString FolderName;
			FString FolderPath;
			FString FolderPackagePath;

			TArray<TSharedPtr<FPickerNode>> Children;
		};

		// Lazily-loaded per-event detail (not in the registry tag)
		struct FResolvedDetail
		{
			FText Description;
			int32 ActionCount = 0;
			bool bRequested = false;
			bool bResolved = false;
		};

		using FDetailKey = TPair<FSoftObjectPath, FName>;

		void BuildTree();

		// Populates RootNodes for the Composition mode: collections nested by inheritance, each with its
		// matching event leaves.
		void BuildCompositionNodes();

		// Populates RootNodes for the Folder mode: collections grouped by the content directory they are
		// saved in, each with its matching event leaves. Only directories that contain a collection appear.
		void BuildFolderNodes();

		// Recursively builds a branch for Collection under ParentCollection (null for a root). Adds this
		// collection's matching event leaves and its derived-collection children. An override leaf is listed
		// only when ParentCollection's effective event set contains it, so a collection inheriting from
		// multiple parents does not show an override under a parent whose lineage lacks that event. Returns
		// null when the subtree contains no event leaf (an empty branch is pruned). BranchAncestors breaks
		// reference cycles while still allowing a diamond collection to appear under each of its parents.
		TSharedPtr<FPickerNode> BuildCollectionNode(const FSoftObjectPath& Collection, const FSoftObjectPath& ParentCollection, TSet<FSoftObjectPath>& BranchAncestors);

		// Builds a single collection node with its matching local-event leaves (no inheritance nesting).
		// Returns null when no local event matches the filter.
		TSharedPtr<FPickerNode> BuildFolderCollectionNode(const FSoftObjectPath& Collection);

		// Orders each node's children folders-first, preserving the existing order within each group.
		void SortFolderChildren(TArray<TSharedPtr<FPickerNode>>& Nodes) const;

		// True when EventName is defined by an in-set ancestor of Collection (Collection's entry overrides it).
		bool IsEventOverride(const FSoftObjectPath& Collection, FName EventName) const;

		// True when Collection defines EventName locally or inherits it from an ancestor (its effective set).
		bool DoesCollectionProvideEvent(const FSoftObjectPath& Collection, FName EventName) const;

		// True when the event name or its owning collection name matches the current search filter.
		bool MatchesFilter(const FSoftObjectPath& Collection, FName EventName) const;

		// Lazily resolves an event row's description + action count by loading its source collection on
		// demand (the registry tag carries neither), caching the result for the widget's life.
		void RequestDetail(const FSoftObjectPath& Collection, FName EventName);
		const FResolvedDetail* FindDetail(const FSoftObjectPath& Collection, FName EventName) const;

		void OnGetChildren(TSharedPtr<FPickerNode> Node, TArray<TSharedPtr<FPickerNode>>& OutChildren);
		TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FPickerNode> Node, const TSharedRef<STableViewBase>& OwnerTable);
		void OnNodeClicked(TSharedPtr<FPickerNode> Node);
		void OnFilterTextChanged(const FText& InText);

		// One-shot active timer that moves keyboard focus to the search box once the menu is shown, so the
		// user can type immediately after opening the picker.
		EActiveTimerReturnType FocusSearchBox(double InCurrentTime, float InDeltaTime);

		void ExpandCollectionsRecursive(const TArray<TSharedPtr<FPickerNode>>& Nodes);

		bool IsNodeFavorited(const FSoftObjectPath& Collection, FName EventName) const;
		void ToggleNodeFavorite(const FSoftObjectPath& Collection, FName EventName);

		// Radio menu (Composition / Folder) opened by the filter button beside the search box.
		TSharedRef<SWidget> BuildOrganizationMenu();
		void SetOrganization(ESubsonicEventPickerOrganization NewOrganization);
		bool IsOrganization(ESubsonicEventPickerOrganization Candidate) const;

		FOnSubsonicEventPicked OnEventPicked;

		TArray<TSharedPtr<FPickerNode>> RootNodes;
		TSharedPtr<STreeView<TSharedPtr<FPickerNode>>> TreeView;
		TSharedPtr<SSearchBox> SearchBox;
		FString FilterText;

		// Current tree grouping; initialized from and written back to the per-user editor settings.
		ESubsonicEventPickerOrganization Organization = ESubsonicEventPickerOrganization::Composition;

		TMap<FDetailKey, FResolvedDetail> DetailCache;

		TMap<FSoftObjectPath, FSubsonicCollectionRegistryEntry> Collections;
		TMap<FSoftObjectPath, TArray<FSoftObjectPath>> ChildrenByParent;

		TSet<FSoftObjectPath> VisitedCollections;

		int32 PickerNodeBudget = 0;
		bool bLoggedNodeBudget = false;

		FDelegateHandle FavoritesChangedHandle;
		FDelegateHandle RegistryChangedHandle;
	};
} // namespace UE::Subsonic::Editor
