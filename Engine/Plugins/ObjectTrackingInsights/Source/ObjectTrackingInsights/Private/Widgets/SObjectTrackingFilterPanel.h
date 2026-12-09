// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class FObjectTrackingSpatialPlotViewExtender;
class SVerticalBox;

/**
 * Panel for the Tracked Objects Spatial layer
 * Controls visibility of categories, events, and related settings.
 */
class SObjectTrackingFilterPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SObjectTrackingFilterPanel)
		: _Extender(nullptr)
	{}
		/**
		 * Source extender for this panel.
		 */
		SLATE_ARGUMENT(FObjectTrackingSpatialPlotViewExtender*, Extender)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	/** A property key (tree root) or one of its values (child) in the property tree. */
	struct FPropertyItem
	{
		// Interned session strings (equal strings share a pointer). The panel resyncs when the session ends, before they die.
		const TCHAR* Key = nullptr;
		// Null for key items.
		const TCHAR* Value = nullptr;

		// Value items only.
		FString DisplayName;
		TWeakPtr<FPropertyItem> KeyItem;

		// Key items only. ListedValues are those shown in the tree, in display order.
		bool bTooManyValues = false;
		TArray<TSharedPtr<FPropertyItem>> AllValues;
		TArray<TSharedPtr<FPropertyItem>> ListedValues;

		bool IsKey() const
		{
			return Value == nullptr;
		}
	};
	using FPropertyItemPtr = TSharedPtr<FPropertyItem>;

	// Trails
	ECheckBoxState GetShowTrailsState() const;
	void OnShowTrailsChanged(ECheckBoxState InState);
	bool IsTrailLengthEnabled() const;
	float GetTrailLength() const;
	void OnTrailLengthChanged(float InValue);

	// Dynamic category / event / property filter lists
	void RebuildDynamicFilters();

	// Property tree
	void SyncPropertyItems();
	void RefreshPropertyTree();
	TSharedRef<ITableRow> OnGeneratePropertyRow(FPropertyItemPtr InItem, const TSharedRef<STableViewBase>& InOwnerTable);

	FObjectTrackingSpatialPlotViewExtender* Extender = nullptr;

	TSharedPtr<SVerticalBox> CategoryContainer;
	TSharedPtr<SVerticalBox> EventContainer;

	// Key items, in first-seen order. Kept across syncs so the tree keeps their expansion state.
	TArray<FPropertyItemPtr> PropertyKeyItems;
	TArray<FPropertyItemPtr> ListedPropertyKeyItems;
	TSharedPtr<STreeView<FPropertyItemPtr>> PropertyTree;

	FString PropertySearchText;

	// Off by default: empty values are usually most of the list.
	bool bShowEmptyPropertyValues = false;
	bool bSortPropertyValuesByCount = true;

	// Slate time.
	double LastPropertyTreeRefreshTime = 0.0;

	// Filter-set serial as of the last rebuild.
	uint32 CachedFilterSetSerial = 0;
	uint32 CachedSessionSerial = 0;
};
