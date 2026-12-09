// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DataStorage/Handles.h"
#include "Misc/Variant.h"
#include "TedsQueryStackInterfaces.h"
#include "TedsRowFilterNode.h"
#include "TedsQuerySearchNode.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Editor::DataStorage
{
	class ITableViewer;
	class STedsSearchBox;
	namespace QueryStack
	{
		class FRowQueryResultsNode;
	}
}

template <>
struct TWidgetTypeTraits<UE::Editor::DataStorage::STedsSearchBox>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace UE::Editor::DataStorage
{
	/*
	 * A search bar widget that can be used to search across a TEDS table viewer widget using a QueryStack Search node.
	 * Example future usage:
	 * 
	 *	SNew(STedsSearchBox)
	 *	.OutSearchNode(&OutSearchNode) // TSharedPtr<QueryStack::IRowNode> OutSearchNode
	 *	.InSearchableRowNode(ReferenceQueryResultsNode)
	 */
	class STedsSearchBox : public SCompoundWidget
	{
	public:
		using ESearchableQueryFlags = QueryStack::FQuerySearchNode::ESyncActions;

		SLATE_BEGIN_ARGS(STedsSearchBox)
			: _FocusSearchBoxWhenOpened(false)
			, _HintText( NSLOCTEXT("STedsSearchBox", "SearchHint", "Search") )
			, _DelayChangeNotificationsWhileTyping(false)
		{}

		/** 
		 * The node provider to search through.
		 * If InSearchableQueryNode is also set, this node will be ignored.
		 */
		SLATE_ARGUMENT(TSharedPtr<QueryStack::IRowNode>, InSearchableRowNode)

		/**
		 * Query node used for searching.If this and InSearchableRowNode are set, the query node will take priority
		 * and InSearchableRowNode will be ignored. If there's no active search this node will execute the query without
		 * filtering and collect the results.
		 */
		SLATE_ARGUMENT(TSharedPtr<QueryStack::IQueryNode>, InSearchableQueryNode)

		/** If a searchable query is set, this sets how updates happen that run the query. */
		SLATE_ARGUMENT(ESearchableQueryFlags, InSearchableQueryFlags)

		/** 
		 * The result node containing a list of rows. This can be used as an input to other
		 * nodes in the Query Stack.
		 * If a search is active this will result in a list of rows filtered to the search criteria.
		 * If there's no search than this will return the results of running the query if a query node was
		 * provided. If a row node was provided the original list of rows will be returned.
		 */
		SLATE_ARGUMENT(TSharedPtr<QueryStack::IRowNode>*, OutSearchNode)
			
		SLATE_ARGUMENT(bool, FocusSearchBoxWhenOpened)
	
		/**
		 * If using a row node, this can be set to override the default Filter function with custom logic. By
		 * default, it will search over the FTypedElementLabelColumn. GetSearchText() should be used to get 
		 * the current search string and batching should be used when possible.
		 */
		SLATE_ARGUMENT(Queries::TConstQueryFunction<bool>, InSearchQueryFunction)
		
		/** Placeholder text shown while the box is empty */
		SLATE_ATTRIBUTE(FText, HintText)
		
		/** Whether to delay the change notification until the user stops typing */
		SLATE_ARGUMENT(bool, DelayChangeNotificationsWhileTyping)
		
		/** Broadcasts the new search text when changed */
		SLATE_EVENT(FOnTextChanged, OnTextChanged)
		
		SLATE_END_ARGS()
		
		TEDSTABLEVIEWER_API void Construct(const FArguments& InArgs);
		
		TEDSTABLEVIEWER_API virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

		/** Set the table viewer this search box searches; its row widgets highlight the search text. */
		TEDSTABLEVIEWER_API void SetTableViewerOwner(TWeakPtr<ITableViewer> InTableViewerOwner);

		TEDSTABLEVIEWER_API void SetSearchText(const FText& InSearchText);
		const FText& GetSearchText() const { return SearchText; }
		
	private:
		void OnTextChanged(const FText& InSearchText);

		void SetHighlightText() const;

		bool bPendingFocusNextFrame = false;
		
		TSharedPtr<SSearchBox> SearchBox;

		FOnTextChanged OnTextChangedDelegate;

		TVariant<
			TSharedPtr<QueryStack::FRowFilterNode>,
			TSharedRef<QueryStack::FQuerySearchNode>
		> SearchNode;

		FText SearchText;

		TWeakPtr<ITableViewer> TableViewerOwner;
	};
}