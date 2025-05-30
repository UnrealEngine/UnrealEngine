// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISceneOutlinerColumn.h"
#include "TedsTableViewerColumn.h"
#include "Columns/TedsOutlinerColumns.h"
#include "Elements/Common/TypedElementHandles.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

namespace UE::Editor::Outliner
{
	class FTedsOutlinerUiColumn : public ISceneOutlinerColumn
	{
	public:
		
		FTedsOutlinerUiColumn(
			DataStorage::FQueryDescription& InQuery,
			DataStorage::ICoreProvider& InStorage, 
			DataStorage::IUiProvider& InStorageUi, 
			DataStorage::ICompatibilityProvider& InStorageCompatibility,
			FName InNameId, 
			TArray<TWeakObjectPtr<const UScriptStruct>> InColumnTypes,
			TSharedPtr<FTypedElementWidgetConstructor> InHeaderWidgetConstructor,
			TSharedPtr<FTypedElementWidgetConstructor> InCellWidgetConstructor,
			FName InFallbackColumnName,
			TWeakPtr<ISceneOutliner> InOwningOutliner,
			const FTreeItemIDDealiaser& InDealiaser);
		
		FName GetColumnID() override;

		virtual void Tick(double InCurrentTime, float InDeltaTime) override;
		virtual SHeaderRow::FColumn::FArguments ConstructHeaderRowColumn() override;
		virtual void SortItems(TArray<FSceneOutlinerTreeItemPtr>& RootItems, const EColumnSortMode::Type SortMode) const override;
		virtual bool SupportsSorting() const override;
		const TSharedRef<SWidget> ConstructRowWidget(FSceneOutlinerTreeItemRef TreeItem, const STableRow<FSceneOutlinerTreeItemPtr>& Row) override;
		virtual void PopulateSearchStrings( const ISceneOutlinerTreeItem& Item, TArray< FString >& OutSearchStrings ) const override;
		
		void SetHighlightText(SWidget& Widget);
		bool IsRowVisible(const DataStorage::RowHandle InRowHandle) const;

	protected:

		// The table viewer implementation that we internally use to create our widgets
		TUniquePtr<DataStorage::FTedsTableViewerColumn> TableViewerColumnImpl;
		
		DataStorage::ICoreProvider& Storage;
		DataStorage::IUiProvider& StorageUi;
		DataStorage::ICompatibilityProvider& StorageCompatibility;
		DataStorage::FQueryDescription QueryDescription;
		DataStorage::FMetaData MetaData;
		FName NameId;
		TSharedPtr<ISceneOutlinerColumn> FallbackColumn;
		TWeakPtr<ISceneOutliner> OwningOutliner;
		FTreeItemIDDealiaser Dealiaser;
	};

}
