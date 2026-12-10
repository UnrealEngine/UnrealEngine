// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Fonts/SlateFontInfo.h"
#include "Misc/Attribute.h"
#include "MetaDataViewer/EntityMetaDataGridModel.h"
#include "Styling/SlateColor.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class ITableRow;
class SHeaderRow;
class STableViewBase;
class SWidget;
struct FSlateBrush;

namespace UE::EntityMetaData::Editor::Viewer
{
	/**
	 * InText as the Outliner shows an entity's name.
	 *
	 * Results:
	 *   - each of InNames that has a unique suffix (ParseUniversallyUniqueObjectName): its base name in InColor, its suffix in the subdued
	 *     foreground color;
	 *   - the rest of InText: in InColor;
	 *   - InFont: the text style's font when unset.
	 *
	 * Steps: InNames are found in InText in the order given, each after the previous one.
	 *
	 * Edge cases:
	 *   - a name without a unique suffix, or not in InText, changes nothing.
	 *
	 * Example: an entity named Truck_efo8jhe355zy (the base name Truck, then the suffix _efo8jhe355zy that makes the name unique), the InText
	 * "Removed at Truck_efo8jhe355zy" and the InNames { Truck_efo8jhe355zy }:
	 *   - "Removed at Truck" in InColor, then "_efo8jhe355zy" subdued.
	 */
	TSharedRef<SWidget> MakeObjectNameText(const FString& InText, TConstArrayView<FName> InNames, const FSlateColor& InColor, const TAttribute<FSlateFontInfo>& InFont = TAttribute<FSlateFontInfo>());

	/**
	 * The property x inheritance level grid of the metadata viewer's side panel: shows an FGridModel.
	 *
	 * Results:
	 *   - a tree: rows grouped by component, subobjects and metadata structs nested;
	 *   - one column per model column, after the property column. The columns are the model's view (FGridOptions::View): Result (Composed,
	 *     the levels, Class defaults) or Saved records (the levels);
	 *   - each cell shows its value with the details view's override icon for its state (DetailsView.Override*), and the bar of the level its
	 *     value comes from (FGridCell::Bar);
	 *   - each level column's name has a bar of the level's color under it (GetLevelColor); the Class defaults column has a grey one;
	 *   - entity and level names show their unique suffix subdued, as the Outliner shows them (MakeObjectNameText).
	 */
	class SEntityMetaDataGrid : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SEntityMetaDataGrid)
		{
		}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		/**
		 * Shows InModel: rebuilds the columns and the rows, the entity and its components expanded, or with bInExpandAll every row that has children
		 * (subobjects, structs, metadata structs). Keeps a copy of the rows (shared), not of InModel.
		 */
		void SetModel(const FGridModel& InModel, bool bInExpandAll = false);

		/** The id of the property column. */
		static const FName PropertyColumnId;

		/** The details view's override brush for a cell state; null for NotTouched and InWholeComponent (no icon). */
		static const FSlateBrush* GetCellBrush(EGridCellState InState);

	private:
		/** The tests' access to the widgets the grid builds (defined with the tests). */
		friend struct FEntityMetaDataGridTestAccess;

		using FRowPtr = TSharedPtr<FGridRow>;

		TSharedRef<ITableRow> OnGenerateRow(FRowPtr InRow, const TSharedRef<STableViewBase>& InOwnerTable);
		void OnGetChildren(FRowPtr InRow, TArray<FRowPtr>& OutChildren);
		/** Opens InRows as SetModel says, and with bInExpandAll their descendants too. */
		void ApplyExpansion(const TArray<FRowPtr>& InRows, bool bInExpandAll);
		/** Opens the contents of a row collapsed by default (a removed component) when the user opens it while every row is asked open. */
		void OnExpansionChanged(FRowPtr InRow, bool bInExpanded);

		TSharedPtr<SHeaderRow> HeaderRow;
		TSharedPtr<STreeView<FRowPtr>> TreeView;
		TArray<FGridColumn> Columns;
		TArray<FRowPtr> RootRows;
		/** SetModel's bInExpandAll: every row is asked open. */
		bool bExpandAll = false;
		/** The rows collapsed by default whose contents were opened once since SetModel: the tree view remembers their contents from then on. */
		TSet<FRowPtr> RowsOpenedOnce;
	};
}
