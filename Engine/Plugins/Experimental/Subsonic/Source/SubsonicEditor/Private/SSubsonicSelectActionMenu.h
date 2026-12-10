// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class ITableRow;
class SSearchBox;
class STableViewBase;
class UScriptStruct;
template <typename ItemType> class STreeView;

namespace UE::Subsonic::Editor::SelectActionMenu
{
	// Whether the Add Action menu lists the action type: neither meta = (Hidden) nor meta = (Abstract).
	bool IsListed(const UScriptStruct& ActionStruct);

	// The group the Add Action menu lists the action type under: its USTRUCT's meta = (Category = "..."), or the
	// nearest parent's when it names none, so an abstract base can group its subclasses. Empty for a type the menu
	// lists at the top level.
	FString GetCategory(const UScriptStruct& ActionStruct);
} // namespace UE::Subsonic::Editor::SelectActionMenu

namespace UE::Subsonic::Editor
{
	/**
	 * The action type dropdown, for the event card's Add Action button and an action row's type picker; laid out like the engine's struct picker that the Sound Mode row opens: a
	 * search box over a tree, and the item count under it. Each action type sits under its group (see
	 * SelectActionMenu::GetCategory); a type with none follows the groups at the top level. Groups start expanded, and a
	 * search lists every action whose name or group holds each word, with its group expanded.
	 *
	 * Up and Down move through the rows from the search box. Enter picks the highlighted action, or opens or closes a
	 * highlighted group. A search highlights its first match, so typing then Enter picks it; with no search, the
	 * SelectedActionStruct row is highlighted.
	 */
	class SSubsonicSelectActionMenu : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_OneParam(FOnActionStructPicked, const UScriptStruct& /*ActionStruct*/);

		SLATE_BEGIN_ARGS(SSubsonicSelectActionMenu)
			: _SelectedActionStruct(nullptr)
		{ }
			// The action types to offer; the menu drops any that IsListed rejects.
			SLATE_ARGUMENT(TArray<const UScriptStruct*>, ActionStructs)

			// The type to highlight while there is no search, such as the replaced action's own. Picking it fires too.
			SLATE_ARGUMENT(const UScriptStruct*, SelectedActionStruct)

			// Fired after the menu dismisses itself, so the handler may rebuild the widget that opened it.
			SLATE_EVENT(FOnActionStructPicked, OnActionStructPicked)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		struct FNode;
		using FNodePtr = TSharedPtr<FNode>;

		void BuildNodes(TConstArrayView<const UScriptStruct*> ActionStructs, const UScriptStruct* SelectedActionStruct);

		// Rebuilds the shown rows from the filter text.
		void Populate();

		TSharedRef<ITableRow> OnGenerateRow(FNodePtr Node, const TSharedRef<STableViewBase>& OwnerTable);
		void OnGetChildren(FNodePtr Node, TArray<FNodePtr>& OutChildren) const;
		void OnExpansionChanged(FNodePtr Node, bool bIsExpanded);
		void OnMouseButtonClick(FNodePtr Node);
		void OnSelectionChanged(FNodePtr Node, ESelectInfo::Type SelectInfo);
		void OnFilterTextChanged(const FText& InFilterText);

		void ToggleGroup(const FNodePtr& Node);
		void Pick(const FNode& Node);

		FText GetFilterText() const;
		FText GetItemCountText() const;

		FOnActionStructPicked OnActionStructPicked;

		// Every group and ungrouped action, unfiltered.
		TArray<FNodePtr> AllRootNodes;

		// The SelectedActionStruct row, if listed.
		FNodePtr SelectedNode;

		// The rows the tree shows under the filter.
		TArray<FNodePtr> RootNodes;

		// The groups closed while there is no filter, restored when a search is cleared.
		TSet<FNodePtr> UnfilteredCollapsedGroups;

		FText FilterText;
		int32 NumShownActions = 0;

		// Set while Populate drives expansion, so OnExpansionChanged records only the user's.
		bool bIsPopulating = false;

		TSharedPtr<SSearchBox> SearchBox;
		TSharedPtr<STreeView<FNodePtr>> Tree;
	};
} // namespace UE::Subsonic::Editor
