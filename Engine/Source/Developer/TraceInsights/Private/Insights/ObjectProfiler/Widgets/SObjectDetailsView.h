// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

// TraceInsights
#include "Insights/ObjectProfiler/ViewModels/AssetInfoNode.h"

namespace UE::Insights::ObjectProfiler
{

class IAssetInfoProvider;
class SObjectProfilerWindow;
class SMemoryView;
class FObjectNode;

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

	void Construct(const FArguments& InArgs);

	void Reset() {}
	void OnClose() {}

	void SetParentWindow(TSharedPtr<SObjectProfilerWindow> InParentWindow)
	{
		ParentWindow = InParentWindow.ToWeakPtr();
	}

	void SetParentMemoryView(TSharedPtr<SMemoryView> InParentMemoryView)
	{
		ParentMemoryView = InParentMemoryView.ToWeakPtr();
	}

	void SetAssetInfoProvider(TSharedPtr<IAssetInfoProvider> InAssetInfoProvider)
	{
		WeakAssetInfoProvider = InAssetInfoProvider.ToWeakPtr();
	}

	void SetObject(TSharedPtr<const FObjectNode> InObjectNode);

protected:
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FAssetInfoNode> InItem, const TSharedRef<STableViewBase>& OwnerTable);

	EVisibility GetSelectedObjectVisibility() const;
	EVisibility GetValidationIssuesVisibility() const;
	EVisibility GetActorsVisibility() const;
	FSlateColor GetColorForSelectedObjectName() const;
	FText GetSelectedObjectName() const;
	FText GetValidationIssuesText() const;
	FText GetSelectedObjectSizeText() const;
	FText GetSelectedObjectToolTip() const;
	FText GetSelectedObjectThumbnailToolTip() const;
	const FSlateBrush* GetSelectedObjectThumbnail() const;

private:
	TWeakPtr<IAssetInfoProvider> WeakAssetInfoProvider;

	TWeakPtr<SObjectProfilerWindow> ParentWindow;
	TWeakPtr<SMemoryView> ParentMemoryView;

	TSharedPtr<const FObjectNode> SelectedObjectNode;
	FAssetData SelectedAssetData;
	FName SelectedAssetClassName;
	TArray<FText> ValidationIssues;

	/** List of matched asset info nodes shown in the list view. */
	TArray<TSharedPtr<FAssetInfoNode>> AssetEntries;

	TSharedPtr<SListView<TSharedPtr<FAssetInfoNode>>> ListView;
	TSharedPtr<SScrollBar> ExternalScrollbar;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler
