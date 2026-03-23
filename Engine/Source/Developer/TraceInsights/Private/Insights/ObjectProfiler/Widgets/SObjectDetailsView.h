// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

#include "Insights/ObjectProfiler/ViewModels/AssetInfoNode.h"

namespace UE::Insights::ObjectProfiler
{
class SMemoryView;
////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * A widget that displays a list of matched asset names for the current object selection.
 */
class SObjectDetailsView : public SCompoundWidget
{
public:
	/** Default constructor. */
	SObjectDetailsView();

	/** Virtual destructor. */
	virtual ~SObjectDetailsView();

	SLATE_BEGIN_ARGS(SObjectDetailsView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TWeakPtr<SMemoryView> MemoryView);

	void SetMatchedAssets(const FAssetData& AssetData);

protected:
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FAssetInfoNode> InItem, const TSharedRef<STableViewBase>& OwnerTable);

private:
	TSharedPtr<SListView<TSharedPtr<FAssetInfoNode>>> ListView;

	TSharedPtr<SScrollBar> ExternalScrollbar;

	/** List of matched asset info nodes shown in the list view. */
	TArray<TSharedPtr<FAssetInfoNode>> AssetEntries;

	TWeakPtr<SMemoryView> ParentMemoryView;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler
