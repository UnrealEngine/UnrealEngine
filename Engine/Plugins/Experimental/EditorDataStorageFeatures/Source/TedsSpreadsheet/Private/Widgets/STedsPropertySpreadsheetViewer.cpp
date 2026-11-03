// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/STedsPropertySpreadsheetViewer.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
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
		STedsSpreadsheetViewer::Construct(InArgs);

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
		ApplyColumns();
		HandleModelChanged();
	}
	
	void STedsPropertySpreadsheetViewer::ApplyColumns()
	{
		STedsSpreadsheetViewer::ApplyColumns();

		PropertyColumnsByColumnId.Reset();
		for (const FTedsPropertyColumnInfo& Column : PropertyColumns->GetColumns())
		{
			PropertyColumnsByColumnId.Add(Column.GetColumnId(), FPinnedColumnInfo{ .SourceToken = Column.SourceToken, .PropertyPath = Column.PropertyPath });
		}
		
		// Append property columns to the viewer
		if (Model)
		{
			for (const TSharedRef<FTedsTableViewerColumn>& Column : PropertyColumns->CreateTableViewerColumns())
			{
				Model->AddCustomRowWidget(Column, /*bPrepend*/ false);
			}
		}
		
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
				.SetText = [GetPropertySources, SourceToken, PropertyPath](ICoreProvider& DataStorage, RowHandle Row, const FString& NewValue)
					{
						return FTedsObjectPropertyValue::SetTextForRow(GetPropertySources, DataStorage, Row, SourceToken, PropertyPath, NewValue);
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

		// Already built cells baked in the old policy
		if (Model && (bWasBound || CellAccessibilityDelegate.IsBound()))
		{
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
		if (Model)
		{
			RefreshColumnWidgets();
			if (GetListView())
			{
				GetListView()->RebuildList();
			}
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
