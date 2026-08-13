// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Widgets/Pickers/TedsPickerDelegates.h"

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/TopLevelAssetPath.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Editor::DataStorage::QueryStack
{
	class FQueryNode;
	class FRowFilterNode;
} // namespace UE::Editor::DataStorage::QueryStack

namespace UE::Editor::AssetData
{
	// An asset-picker context in the vein of the Content Browser's asset picker, expressed over TEDS:
	// translates a class filter into a query stack of Content Browser asset rows.
	class STedsAssetPickerContext : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STedsAssetPickerContext)
			: _RecursiveClasses(false)
			, _AutohideSearchBar(false)
			, _GenerateRowToolTips(true)
			, _ExpandToolTipsByDefault(true)
			{}
			// Asset classes to list, as class paths (mirrors FARFilter::ClassPaths). Empty lists every asset.
			SLATE_ARGUMENT(TArray<FTopLevelAssetPath>, ClassPaths)

			// When true, subclasses of ClassPaths are listed too.
			SLATE_ARGUMENT(bool, RecursiveClasses)

			// When true, the search bar is hidden and searching is disabled.
			SLATE_ARGUMENT(bool, AutohideSearchBar)

			// When true, each row builds an SRowToolTip.
			SLATE_ARGUMENT(bool, GenerateRowToolTips)

			// When true, row tooltips open with their extended details shown; when false they open collapsed to the summary until Ctrl+Alt is held.
			SLATE_ARGUMENT(bool, ExpandToolTipsByDefault)

			// Stable identity used to persist the picker options per picker instance.
			// When unset, the options are not persisted and last only for this widget's lifetime
			SLATE_ARGUMENT(FName, SaveSettingsName)

			// Fired when the selection changes, reporting the selected asset row.
			SLATE_EVENT(FOnSelectionChanged, OnSelectionChanged)
		SLATE_END_ARGS()

		TEDSASSETDATA_API void Construct(const FArguments& InArgs);

	private:
		// The all-assets query node, cached so it stays alive for this widget.
		TSharedPtr<DataStorage::QueryStack::FQueryNode> QueryNode;

		// Restricts the asset rows to the requested classes; null when no class filter was requested.
		TSharedPtr<DataStorage::QueryStack::FRowFilterNode> ClassFilterNode;
	};
} // namespace UE::Editor::AssetData
