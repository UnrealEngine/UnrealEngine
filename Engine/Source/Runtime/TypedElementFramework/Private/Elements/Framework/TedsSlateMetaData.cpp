// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/Framework/TedsSlateMetaData.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Widgets/SWidget.h"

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

	FSlateTedsRowMetaData::FSlateTedsRowMetaData(RowHandle InWidgetRow)
		: Storage(GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		, WidgetRow(InWidgetRow)
	{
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
				Storage->RemoveColumns<FTedsWidgetDataColumn>(WidgetRow);
			}

		}
	}
	
	RowHandle FSlateTedsRowMetaData::GetWidgetRow() const
	{
		return WidgetRow;
	}
	
	RowHandle FindTedsMetadata(ICoreProvider& Storage, const TSharedRef<SWidget>& Widget, TFunctionRef<RowHandle(RowHandle)> RowSelector, bool bCheckParents)
	{
		TSharedPtr<SWidget> WalkingWidget = Widget;
		while (WalkingWidget)
		{
			if (TSharedPtr<FSlateTedsRowMetaData> Metadata = WalkingWidget->GetMetaData<FSlateTedsRowMetaData>())
			{
				const RowHandle WidgetRow = Metadata->GetWidgetRow();
				if (Storage.IsRowAvailable(WidgetRow))
				{
					const RowHandle ResultRow = RowSelector(WidgetRow);
					if (ResultRow != InvalidRowHandle)
					{
						return ResultRow;
					}
				}
			}
			
			if (!bCheckParents)
			{
				break;
			}
			
			WalkingWidget = WalkingWidget->GetParentWidget();
		}
		return InvalidRowHandle;
	}

	RowHandle FindTedsMetadata(const TSharedRef<SWidget>& Widget, TFunctionRef<RowHandle(RowHandle)> RowSelector, bool bCheckParents)
	{
		if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			return FindTedsMetadata(*Storage, Widget, RowSelector, bCheckParents);
		}
		return InvalidRowHandle;
	}
}
