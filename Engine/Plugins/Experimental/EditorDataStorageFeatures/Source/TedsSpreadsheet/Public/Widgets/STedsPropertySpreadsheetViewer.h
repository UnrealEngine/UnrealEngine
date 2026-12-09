// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "TedsPinnedPropertyColumns.h"
#include "Templates/SharedPointer.h"
#include "Widgets/STedsSpreadsheetViewer.h"

#define UE_API TEDSSPREADSHEET_API

class FProperty;

namespace UE::Editor::DataStorage
{
	class FTedsRowRefreshPropertiesNode;

	// Whether a row's property content may be shown (ECellAccess::Read) or edited (ECellAccess::Write). Property is
	// the leaf property being read/written and ParentProperties is the chain from the source object.
	DECLARE_DELEGATE_RetVal_FourParams(bool, FTedsIsRowPropertyAccessible, RowHandle /*OwnerRow*/,
		const FProperty& /*Property*/, TConstArrayView<const FProperty*> /*ParentProperties*/, ECellAccess /*AccessType*/);

	/**
	 * A spreadsheet whose columns are the given base TedsColumns and properties of the objects its rows stand for
	 *
	 *	SNew(STedsPropertySpreadsheetViewer, MyPropertyColumns)
	 *		.QueryStack(MakeShared<UE::Editor::DataStorage::QueryStack::FRowArrayNode>(MoveTemp(Rows)))
	 *		.Columns({FTypedElementLabelColumn::StaticStruct()});
	 */
	class STedsPropertySpreadsheetViewer : public STedsSpreadsheetViewer
	{
	public:
		using FArguments = STedsSpreadsheetViewer::FArguments;

		UE_API virtual ~STedsPropertySpreadsheetViewer() override;

		UE_API void Construct(const FArguments& InArgs, TSharedRef<FTedsPinnedPropertyColumns> InPropertyColumns,
			IUiProvider::FPurposeInfo InPropertyCellPurpose = IUiProvider::FPurposeInfo("PropertyEditor", "Cell", "Inline"));

		TSharedRef<FTedsPinnedPropertyColumns> GetPropertyColumns() const { return PropertyColumns.ToSharedRef(); }

		UE_API virtual bool IsCellAccessible(const FCellKey& Cell, ECellAccess Verb) const override;
		UE_API void SetCellAccessibilityDelegate(FTedsIsRowPropertyAccessible InDelegate);

		// How to resolve a pinned cell's owning row and property, abstracting away its source's representation
		UE_API void SetResolveCellOwnerAndPropertyDelegate(FTedsResolveCellOwnerAndProperty InDelegate);

		// Rebuilds pinned cell widgets. Bound into FTedsPinnedPropertyColumns so a pinned cell's own widget (e.g.
		// an Optional property's Set-to-Value/Clear buttons) can ask to be rebuilt after it changes its own structure
		UE_API void RefreshPinnedColumnWidgets();

		// Notified whenever the underlying row set changes (rows added/removed), not just the selection
		UE_API void SetOnRowsChangedDelegate(FSimpleDelegate InDelegate);

	protected:
		// The base columns, then one per given property column
		UE_API virtual void ApplyColumns() override;

	private:
		// Bound to FTedsPinnedPropertyColumns::OnPinnedColumnsChanged
		void HandlePinnedColumnsChanged();
		// Bound to Model->GetOnModelChanged(), which also fires for row set changes that aren't a pinned-column rebuild
		void NotifyRowsChanged();
		// How to read and write each property column
		void ApplyCellValueAccessors();
		// Rebuilds the property column widgets and accessors without touching the base TEDS columns
		void RebuildPropertyColumns();
		
		// The owning row, leaf property, and parent property chain behind a cell
		bool GetCellOwnerRowAndProperty(const FCellKey& Cell, RowHandle& OutOwnerRow, const FProperty*& OutProperty,
			TArray<const FProperty*>& OutParentProperties) const;
		
		struct FPinnedColumnInfo
		{
			FName SourceToken;
			TArray<FName> PropertyPath;
		};
		
		// The shared columns being displayed
		TSharedPtr<FTedsPinnedPropertyColumns> PropertyColumns;
		
		FDelegateHandle PropertyColumnsChangedHandle;
		FSimpleDelegate OnRowsChangedDelegate;
		FTedsIsRowPropertyAccessible CellAccessibilityDelegate;
		FTedsResolveCellOwnerAndProperty ResolveCellOwnerAndPropertyDelegate;
		
		TArray<FName> RegisteredAccessorColumnIds;
		TMap<FName, FPinnedColumnInfo> PropertyColumnsByColumnId;

		// Wraps the caller's query stack so a property edit can re-trigger sorting
		TSharedPtr<FTedsRowRefreshPropertiesNode> RefreshNode;
	};
}

#undef UE_API
