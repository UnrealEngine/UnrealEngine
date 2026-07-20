// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/Framework/TedsSlateMetaData.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"

namespace UE::Editor::DataStorage
{
	FSlateTedsRowMetaData::FSlateTedsRowMetaData()
	{
		Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage)
		{
			TableHandle ExternalWidgetTable = Storage->FindTable("Editor_ExternalWidgetTable");
			
			if (Storage->IsTableValid(ExternalWidgetTable))
			{
				WidgetRow = Storage->AddRow(ExternalWidgetTable);
			}
		}
	}

	FSlateTedsRowMetaData::FSlateTedsRowMetaData(RowCreationCallbackRef RowCreationCallback)
	{
		Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage)
		{
			TableHandle ExternalWidgetTable = Storage->FindTable("Editor_ExternalWidgetTable");
			
			if (Storage->IsTableValid(ExternalWidgetTable))
			{
				WidgetRow = Storage->AddRow(ExternalWidgetTable, RowCreationCallback);
			}
		}
	}

	FSlateTedsRowMetaData::~FSlateTedsRowMetaData()
	{
		if (Storage && Storage->IsRowAvailable(WidgetRow))
		{
			// If this widget row is marked for deletion when the widget instance is deleted, remove the row
			if (Storage->HasColumns<FTypedElementSlateWidgetReferenceDeletesRowTag>(WidgetRow))
			{
				Storage->RemoveRow(WidgetRow);
			}
			// Otherwise unlink the widget reference columns
			else
			{
				Storage->RemoveColumns<FTypedElementSlateWidgetReferenceColumn>(WidgetRow);
			}
			
		}
	}
	
	RowHandle FSlateTedsRowMetaData::GetWidgetRow() const
	{
		return WidgetRow;
	}
}
