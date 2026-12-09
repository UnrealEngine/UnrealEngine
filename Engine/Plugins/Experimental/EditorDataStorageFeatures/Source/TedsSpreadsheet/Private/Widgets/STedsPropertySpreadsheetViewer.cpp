// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/STedsPropertySpreadsheetViewer.h"

#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "QueryStack/TedsRowRefreshPropertiesNode.h"
#include "TedsObjectPropertyValue.h"
#include "TedsSpreadsheetCellWidget.h"
#include "TedsTableViewerColumn.h"

namespace UE::Editor::DataStorage
{
	STedsPropertySpreadsheetViewer::~STedsPropertySpreadsheetViewer()
	{
		if (PropertyColumns && PropertyColumnsChangedHandle.IsValid())
		{
			PropertyColumns->OnPinnedColumnsChanged().Remove(PropertyColumnsChangedHandle);
		}
		PropertyColumnsChangedHandle.Reset();
	}
	
	void STedsPropertySpreadsheetViewer::Construct(const FArguments& InArgs, TSharedRef<FTedsPinnedPropertyColumns> InPropertyColumns,
		IUiProvider::FPurposeInfo InPropertyCellPurpose)
	{
		PropertyColumns = InPropertyColumns;
		PropertyColumns->SetRequestRefreshDelegate(FSimpleDelegate::CreateSP(this, &STedsPropertySpreadsheetViewer::RefreshPinnedColumnWidgets));
		PropertyColumns->SetPropertyCellPurpose(MoveTemp(InPropertyCellPurpose));

		FArguments Args = InArgs;
		Args._GenericMetaData = InArgs._GenericMetaData ? MakeShared<FMetaData>(*InArgs._GenericMetaData) : MakeShared<FMetaData>();
		Args._GenericMetaData->AddOrSetMutableData("bPersistManualSort", true);
		if (Args._QueryStack)
		{
			RefreshNode = MakeShared<FTedsRowRefreshPropertiesNode>(Args._QueryStack);
			Args._QueryStack = RefreshNode;
		}
		STedsSpreadsheetViewer::Construct(Args);

		PropertyColumnsChangedHandle = PropertyColumns->OnPinnedColumnsChanged().AddSP(
			this, &STedsPropertySpreadsheetViewer::HandlePinnedColumnsChanged);
		if (Model)
		{
			Model->GetOnModelChanged().AddSP(this, &STedsPropertySpreadsheetViewer::NotifyRowsChanged);
		}
		if (!PropertyColumns->GetColumns().IsEmpty())
		{
			ApplyColumns();
			HandleModelChanged();
		}
	}
	
	void STedsPropertySpreadsheetViewer::HandlePinnedColumnsChanged()
	{
		RebuildPropertyColumns();
		HandleModelChanged();
	}

	void STedsPropertySpreadsheetViewer::ApplyColumns()
	{
		STedsSpreadsheetViewer::ApplyColumns();
		PropertyColumnsByColumnId.Reset();
		RebuildPropertyColumns();
	}

	void STedsPropertySpreadsheetViewer::RebuildPropertyColumns()
	{
		TMap<FName, FPinnedColumnInfo> NewColumnsById;
		for (const FTedsPropertyColumnInfo& Column : PropertyColumns->GetColumns())
		{
			NewColumnsById.Add(Column.GetColumnId(), FPinnedColumnInfo{ .SourceToken = Column.SourceToken, .PropertyPath = Column.PropertyPath });
		}

		// Only the unpinned and newly pinned columns change, leaving the others alone
		if (Model)
		{
			for (const TPair<FName, FPinnedColumnInfo>& Pair : PropertyColumnsByColumnId)
			{
				if (!NewColumnsById.Contains(Pair.Key))
				{
					Model->RemoveCustomRowWidget(Pair.Key);
				}
			}
			for (const TSharedRef<FTedsTableViewerColumn>& Column : PropertyColumns->CreateTableViewerColumns())
			{
				if (!PropertyColumnsByColumnId.Contains(Column->GetColumnName()))
				{
					Model->AddCustomRowWidget(Column, /*bPrepend*/ false);
				}
			}
		}
		PropertyColumnsByColumnId = MoveTemp(NewColumnsById);

		RefreshColumnWidgets();
		if (Model && GetListView())
		{
			GetListView()->RebuildList();
		}
		ApplyCellValueAccessors();
	}
	
	void STedsPropertySpreadsheetViewer::ApplyCellValueAccessors()
	{
		for (const FName ColumnId : RegisteredAccessorColumnIds)
		{
			RemoveCellValueAccessor(ColumnId);
		}
		RegisteredAccessorColumnIds.Reset();
		
		const FTedsGetPropertySources GetPropertySources = PropertyColumns->GetPropertySourcesDelegate();
		for (const FTedsPropertyColumnInfo& Column : PropertyColumns->GetColumns())
		{
			const FName SourceToken = Column.SourceToken;
			const TArray<FName> PropertyPath = Column.PropertyPath;
			const FName ColumnId = Column.GetColumnId();
			
			SetCellValueAccessor(ColumnId, FSpreadsheetCellValueAccessor{
				.GetText = [GetPropertySources, SourceToken, PropertyPath](ICoreProvider& DataStorage, RowHandle Row)
					{
						return FTedsObjectPropertyValue::GetTextForRow(GetPropertySources, DataStorage, Row, SourceToken, PropertyPath);
					},
				.SetText = [GetPropertySources, SourceToken, PropertyPath, IsFieldWritable = PropertyColumns->GetIsStructFieldWritableDelegate(),
					WeakRefreshNode = TWeakPtr<FTedsRowRefreshPropertiesNode>(RefreshNode)](ICoreProvider& DataStorage, RowHandle Row, const FString& NewValue)
					{
						const bool bSet = FTedsObjectPropertyValue::SetTextForRow(GetPropertySources, DataStorage, Row, SourceToken, PropertyPath, NewValue, IsFieldWritable);
						if (const TSharedPtr<FTedsRowRefreshPropertiesNode> Node = WeakRefreshNode.Pin(); bSet && Node)
						{
							Node->MarkDirty();
						}
						return bSet;
					}
				});
			RegisteredAccessorColumnIds.Add(ColumnId);
		}
	}
	
	bool STedsPropertySpreadsheetViewer::IsCellAccessible(const FCellKey& Cell, const ECellAccess Verb) const
	{
		if (CellAccessibilityDelegate.IsBound())
		{
			RowHandle OwnerRow = InvalidRowHandle;
			const FProperty* Property = nullptr;
			TArray<const FProperty*> ParentProperties;
			const bool bResolved = GetCellOwnerRowAndProperty(Cell, OwnerRow, Property, ParentProperties);
			if (!Property)
			{
				return !PropertyColumnsByColumnId.Contains(Cell.ColumnName);
			}
			if (!bResolved)
			{
				return false;
			}
			return CellAccessibilityDelegate.Execute(OwnerRow, *Property, ParentProperties, Verb);
		}
		return true;
	}
	
	void STedsPropertySpreadsheetViewer::SetCellAccessibilityDelegate(FTedsIsRowPropertyAccessible InDelegate)
	{
		const bool bWasBound = CellAccessibilityDelegate.IsBound();
		CellAccessibilityDelegate = MoveTemp(InDelegate);

		if (PropertyColumns)
		{
			if (CellAccessibilityDelegate.IsBound())
			{
				FTedsIsRowPropertyAccessible BoundDelegate = CellAccessibilityDelegate;
				PropertyColumns->SetIsStructFieldWritableDelegate(
					[BoundDelegate](const UObject* Object, const FProperty& Field, TConstArrayView<const FProperty*> ParentChain)
					{
						const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
						if (Compatibility && Object)
						{
							return BoundDelegate.Execute(Compatibility->FindRowWithCompatibleObject(Object), Field, ParentChain, ECellAccess::Write);
						}
						return BoundDelegate.Execute(InvalidRowHandle, Field, ParentChain, ECellAccess::Write);
					});
			}
			else
			{
				PropertyColumns->SetIsStructFieldWritableDelegate({});
			}
		}

		// The paste accessor still captures the write filter by value; the cell widget constructor looks it up live
		// via PropertyColumns, so only the former needs rebuilding here
		if (Model && (bWasBound || CellAccessibilityDelegate.IsBound()))
		{
			ApplyCellValueAccessors();
			RefreshColumnWidgets();
			if (GetListView())
			{
				GetListView()->RebuildList();
			}
		}
	}

	void STedsPropertySpreadsheetViewer::SetResolveCellOwnerAndPropertyDelegate(FTedsResolveCellOwnerAndProperty InDelegate)
	{
		const bool bWasBound = ResolveCellOwnerAndPropertyDelegate.IsBound();
		ResolveCellOwnerAndPropertyDelegate = MoveTemp(InDelegate);

		if (Model && (bWasBound || ResolveCellOwnerAndPropertyDelegate.IsBound()))
		{
			RefreshColumnWidgets();
			if (GetListView())
			{
				GetListView()->RebuildList();
			}
		}
	}

	void STedsPropertySpreadsheetViewer::RefreshPinnedColumnWidgets()
	{
		if (RefreshNode)
		{
			RefreshNode->MarkDirty();
		}
		if (Model && GetListView())
		{
			GetListView()->RebuildList();
		}
	}

	void STedsPropertySpreadsheetViewer::SetOnRowsChangedDelegate(FSimpleDelegate InDelegate)
	{
		OnRowsChangedDelegate = MoveTemp(InDelegate);
	}

	void STedsPropertySpreadsheetViewer::NotifyRowsChanged()
	{
		OnRowsChangedDelegate.ExecuteIfBound();
	}

	bool STedsPropertySpreadsheetViewer::GetCellOwnerRowAndProperty(const FCellKey& Cell, RowHandle& OutOwnerRow,
		const FProperty*& OutProperty, TArray<const FProperty*>& OutParentProperties) const
	{
		OutParentProperties.Reset();
		const FPinnedColumnInfo* Column = PropertyColumnsByColumnId.Find(Cell.ColumnName);

		if (!Column) // Not a pinned property column
		{
			OutProperty = FSpreadsheetCellValue::GetSingleProperty(ResolveColumnType(Cell.ColumnName));
			if (!OutProperty)
			{
				return false;
			}

			OutOwnerRow = Cell.Row;
			return true;
		}

		if (Model && ResolveCellOwnerAndPropertyDelegate.IsBound())
		{
			if (const ICoreProvider* Storage = Model->GetDataStorageInterface())
			{
				FTedsCellOwnerAndProperty Result;
				const bool bResolved = ResolveCellOwnerAndPropertyDelegate.Execute(*Storage, Cell.Row, Column->SourceToken, Column->PropertyPath, Result);
				OutOwnerRow = Result.OwnerRow;
				OutProperty = Result.Property;
				OutParentProperties = MoveTemp(Result.ParentProperties);
				return bResolved;
			}
		}
		return false;
	}
}
