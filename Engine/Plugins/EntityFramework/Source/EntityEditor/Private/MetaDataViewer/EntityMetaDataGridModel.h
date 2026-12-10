// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MetaData/Read/EntityMetaDataComponentReaders.h"
#include "Read/EntityMetaDataInheritanceLevelsReport.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

namespace UE::EntityMetaData::Editor::Viewer
{
	/**
	 * Why a grid cell shows what it shows: picks the details view's override icon. Level columns only, except Alert, Removed and
	 * Undetermined, which the Composed column shows too (the Composed column has no override icon).
	 */
	enum class EGridCellState : uint8
	{
		/**
		 * The level does not touch the value: blank, or in the Result view's metadata rows the value at that level, greyed. In the Composed
		 * and Class defaults columns: a value without an icon.
		 */
		NotTouched,
		/**
		 * The level's record has an override operation on the value (DetailsView.OverrideHere). For a per-component metadata struct's field:
		 * the level's record changed (added or modified) the component the field is read from, and the field's value at that level differs
		 * from the next farther level's (the class default for the farthest level), or the field a farther level gives is gone there.
		 */
		Written,
		/** The level wrote values inside this struct or subobject, not the row itself (DetailsView.OverrideInside). */
		WrittenInside,
		/** The level wrote the row itself and values inside it (DetailsView.OverrideHereInside). */
		WrittenHereAndInside,
		/**
		 * The value is the level's as a whole (DetailsView.OverrideInherited): on the component row, the level set the whole component; on a
		 * value, the level created the subobject the value is in, or set whole the struct or container the value is in.
		 */
		SetWhole,
		/** The level set the whole component, which its component row shows once: the value is the level's, without an icon of its own. */
		InWholeComponent,
		/** Component rows: the level adds the component (DetailsView.OverrideAdded). */
		Added,
		/** Component rows: the level removes the component (DetailsView.OverrideRemoved). */
		Removed,
		/**
		 * The value may differ from loading (stale), or the level's values could not be read, or the entity cannot be read
		 * (DetailsView.OverrideAlert).
		 */
		Alert,
		/**
		 * The level's component operations could not be read (DetailsView.OverrideUndetermined). In the Composed column of a metadata field: the
		 * source is unknown, because a level whose values of the component could not be read may write the field, and either no level read
		 * writes it, or the nearest level read that writes it is farther than that level. In the Composed column of a removed component: a
		 * level whose component operations could not be read, nearer than the level that removes it, may have added it again.
		 */
		Undetermined,
	};

	/** The colored bar a cell shows at its left edge: which level supplies the Composed value. */
	enum class EGridCellBar : uint8
	{
		/** No bar. */
		None,
		/** The color of the level FGridCell::SourceLevel (GetLevelColor). */
		Level,
		/** Grey (GetClassDefaultsColor): the value comes from the class defaults, no level sets it. */
		ClassDefaults,
	};

	/** What a grid column shows. */
	enum class EGridColumnKind : uint8
	{
		/** What loading builds, every level folded. */
		Composed,
		/** One inheritance level. */
		Level,
		/** The class defaults of each component (the values no level overrides), and the entity's class. */
		ClassDefaults,
	};

	/**
	 * One column of the grid after the property column. Result view: Composed, then each inheritance level nearest first, then Class
	 * defaults. Saved records view: the inheritance levels only.
	 */
	struct FGridColumn
	{
		/** "Composed", "Level<N>" with N the index of the level in FEntityInheritanceLevelsReport::Levels, or "ClassDefaults". */
		FName Id;
		/** "Composed", what the level is named after (the entity's name, a prefab asset's name), or "Class defaults". */
		FText Label;
		/**
		 * A Level column: the name Label shows (FEntityInheritanceLevelsReport::FLevel::DisplayName), which the grid shows as the Outliner shows
		 * an entity's name (MakeObjectNameText: its unique suffix subdued). NAME_None for the other columns.
		 */
		FName ObjectName;
		/** The level's full object path and package, its issues, and what a cell of the column shows in the current view. */
		FText Tooltip;
		EGridColumnKind Kind = EGridColumnKind::Composed;
		/** The level's index for a Level column, INDEX_NONE otherwise. */
		int32 LevelIndex = INDEX_NONE;
	};

	/** One cell: a column's value of a row. */
	struct FGridCell
	{
		FString Value;
		EGridCellState State = EGridCellState::NotTouched;
		/** Shown greyed: a value from the class defaults, a removed component's, a level without a record, or a value the level did not set. */
		bool bGreyed = false;
		/**
		 * The level the shown value comes from: in a level column, the nearest level at or farther than that column that sets it; in the Composed
		 * column, the level that supplies the composed value. INDEX_NONE for a value no level sets, and in the Composed column for a value whose
		 * source is unknown (Undetermined).
		 */
		int32 SourceLevel = INDEX_NONE;
		/** Composed and Class defaults columns: the value comes from the class defaults (no level sets it). */
		bool bFromClassDefaults = false;
		/** The bar at the cell's left edge: on the Composed value, and on the level cell (or Class defaults cell) that supplies it. */
		EGridCellBar Bar = EGridCellBar::None;
		FText Tooltip;
		/**
		 * The object names Value shows, in the order Value shows them, which the grid shows as the Outliner shows an entity's name
		 * (MakeObjectNameText). Example: a removed component's Composed cell "removed at Truck_efo8jhe355zy" holds Truck_efo8jhe355zy, the
		 * level that removed it, so the suffix _efo8jhe355zy is subdued.
		 */
		TArray<FName> ObjectNames;
	};

	/** What a grid row is. */
	enum class EGridRowKind : uint8
	{
		/** The entity: its read status (Composed), per level whether it has a record and its issues, and its class (Class defaults). */
		Entity,
		/**
		 * Under the entity row: where the entity comes from, as a label: "created at <level>" (the entity's record says the entity was created
		 * at its own level), "inherited from <prefab>" otherwise.
		 */
		EntityOrigin,
		/**
		 * One component: its class and read status (Composed), what each level does to it (added, modified, set whole, removed, class
		 * replaced), and its class (Class defaults). Children: its per-component metadata structs in the Result view, the values the levels'
		 * records saved (Property rows) in the Saved records view.
		 */
		Component,
		/**
		 * Saved records view: one value some level's record saved, by its path: labelled with the Verse name of the path's last part, its
		 * payload field names (the saved, mangled names) in the tooltip; a struct or subobject a level wrote inside has children.
		 */
		Property,
		/**
		 * A per-component metadata struct (FEntityMetaDataMeshComponentValues, ...): its fields as children, built from each level's composed record.
		 */
		MetaDataStruct,
		/** One field of a per-component metadata struct, or one value of a struct field (LocalTransform.Translation). */
		MetaDataField,
	};

	/** One row of the grid. */
	struct FGridRow
	{
		EGridRowKind Kind = EGridRowKind::Property;
		/** The component the row belongs to (none for the entity rows). */
		FName Component;
		/** Property rows: the payload path (payload field names, a record path). Empty for the other rows. */
		FEntityMetaDataRecordPath Path;
		/** Metadata struct rows: the struct's name ("FEntityMetaDataMeshComponentValues"). Empty for the other rows. */
		FString StructName;
		/**
		 * Metadata field rows: the field's path in the struct ("TranslucencySortPriority", "LocalTransform.Translation", "<slot>.Material"),
		 * a path in a reader's values struct, not a record path. Empty for the other rows.
		 */
		FString FieldPath;
		/**
		 * Property rows: the path with each segment as shown (Read::MakeDisplayPath), what the tests look a row up by.
		 * The label shows the last segment as shown; the tooltip shows the payload path too.
		 */
		FString DisplayPath;
		FText Label;
		/**
		 * The object names Label shows, in the order Label shows them, which the grid shows as the Outliner shows an entity's name
		 * (MakeObjectNameText). Example: the origin row "created at Truck_efo8jhe355zy (instance of P_Truck)" holds Truck_efo8jhe355zy and
		 * P_Truck, so the suffix _efo8jhe355zy is subdued (P_Truck has no unique suffix and shows as it is).
		 */
		TArray<FName> ObjectNames;
		FText Tooltip;
		/** One per FGridModel::GetColumns() entry, in that order. */
		TArray<FGridCell> Cells;
		/** A metadata field row only "Show inherited fields" adds: no level sets the field. */
		bool bInheritedOnly = false;
		/** Shown greyed: a removed component and every row under it. */
		bool bGreyed = false;
		/** The grid opens the row only when the user does, "Auto-expand" or not: a removed component. */
		bool bCollapsedByDefault = false;
		TArray<TSharedPtr<FGridRow>> Children;
	};

	/** Which meaning the grid shows: one view at a time, never both in one view. */
	enum class EGridView : uint8
	{
		/**
		 * What the entity ends up with: a Composed column (every level folded, what loading builds), then each level's value with every
		 * farther level applied, then the class defaults; rows: the components and their decoded metadata structs.
		 */
		Result,
		/**
		 * What each level's own record saved, nothing inherited and nothing composed: the level columns only; rows: the components and the
		 * values the records saved, by their Verse names.
		 */
		SavedRecords,
	};

	struct FGridOptions
	{
		/** The view the grid shows. */
		EGridView View = EGridView::Result;

		/** Adds a row for every field of each per-component metadata struct, the ones no level sets greyed with their class default. */
		bool bShowInheritedFields = false;

		/** Keeps the components a level removed (greyed, "removed at <level>"). */
		bool bShowRemoved = true;

		/**
		 * Saved records view: only the entity's own level (its record in the world store, EInheritanceLevelKind::Instance) and what that
		 * record saved. A stored entity without a saved record keeps its column ("no record"); a prefab child the map does not save has none.
		 */
		bool bOnlyEntityLevel = false;
	};

	/**
	 * The metadata viewer's side panel for one entity: its columns and rows, independent of Slate (tested on hand-made level records).
	 *
	 * Results:
	 *   - one of two views (FGridOptions::View);
	 *   - rows grouped by component, as the details view groups them.
	 *
	 * Result view (the default):
	 *   - columns: Composed (every level folded: what loading builds), then each inheritance level nearest first, each named after the
	 *     level's object, then Class defaults;
	 *   - each component row has its per-component metadata structs: one per registered component reader that reads the component
	 *     (Read::ForEachComponentReader: FEntityMetaDataMeshComponentValues, FEntityMetaDataMeshComponentMaterials,
	 *     FEntityMetaDataTransformComponentValues);
	 *   - the reader builds each struct from each level's composed record, from the level's component of the row's name only;
	 *   - a level cell shows the value at that level, every farther level applied: with the details view's override icon where the level
	 *     wrote it, greyed where it did not;
	 *   - FGridOptions::bShowInheritedFields adds the metadata fields no level sets.
	 *
	 * Saved records view:
	 *   - columns: the level columns only, each named after the level's object;
	 *   - each component row has the values some level's record saved, by their Verse names (the payload field names in the tooltips), as a
	 *     tree split on '.';
	 *   - a level cell shows only what that level's own record saved, blank elsewhere;
	 *   - the value where the record saved the whole of it; only the state where the record changed a container element by element (the
	 *     container also holds the elements of farther levels);
	 *   - FGridOptions::bOnlyEntityLevel keeps the entity's own level only.
	 *
	 * Both views:
	 *   - FGridOptions::bShowRemoved keeps the removed components;
	 *   - each level has a color (GetLevelColor, nearest first): a bar under the level's column name;
	 *   - in the Result view, a bar too at the left of each Composed value and of the level cell that supplies it;
	 *   - a value from the class defaults is greyed, with a grey bar.
	 *
	 * Example: a prefab P_Truck with a mesh component; a prefab P_TruckLite derived from P_Truck that sets the mesh's TranslucencySortPriority
	 * to 13; Truck_1, an instance of P_TruckLite in a map, that sets the priority to 17.
	 *   - Result view: the columns are Composed | Truck_1 | P_TruckLite | P_Truck | Class defaults. The TranslucencySortPriority row reads
	 *     17 (Truck_1's color) | 17 (written, Truck_1's color) | 13 (written) | 0 (greyed: P_Truck does not touch the priority, its value is
	 *     the class default) | 0 (the mesh class's default, greyed).
	 *   - Saved records view: the columns are Truck_1 | P_TruckLite | P_Truck, and the row of the saved priority reads 17 | 13 | blank.
	 */
	class FGridModel
	{
	public:
		/** Rebuilds the columns and rows from InReport (GetEntityLevelsReport). */
		void Build(const Read::FEntityInheritanceLevelsReport& InReport, const FGridOptions& InOptions);
		void Reset();

		const TArray<FGridColumn>& GetColumns() const
		{
			return Columns;
		}

		const TArray<TSharedPtr<FGridRow>>& GetRootRows() const
		{
			return RootRows;
		}

		/** The index in GetColumns() of the column with the id InColumnId, or INDEX_NONE: a cell's index in each row's Cells. */
		int32 FindColumn(FName InColumnId) const;

		/** Every row, depth first, with its depth: for logs and tests. */
		void ForEachRow(TFunctionRef<void(const FGridRow& Row, int32 Depth)> InVisitor) const;

	private:
		TArray<FGridColumn> Columns;
		TArray<TSharedPtr<FGridRow>> RootRows;
	};

	/** The state's name, for logs and tests. */
	const TCHAR* LexToString(EGridCellState InState);

	/**
	 * The color of the level at InLevelIndex (nearest first), from a palette of 6 that repeats past 6 levels: blue #5B9BD5, amber #D9A65A,
	 * green #6FBF8E, purple #B48EDB, teal #5CC0C0, red #D9787A.
	 */
	FLinearColor GetLevelColor(int32 InLevelIndex);

	/** The grey of the Class defaults column and of the values that come from the class defaults. */
	FLinearColor GetClassDefaultsColor();
}
