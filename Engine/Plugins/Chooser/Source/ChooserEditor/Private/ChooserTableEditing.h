// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FProperty;
class UChooserTable;
class UFunction;
class UObject;
class UScriptStruct;
class UStruct;
struct FBindingChainElement;
struct FChooserColumnBase;
struct FInstancedStruct;

// Non-UI chooser table editing operations, shared between the chooser table editor and the editor scripting library.
// None of these functions open transactions, call Modify/PostEditChange, or broadcast change delegates - callers are responsible for that.
namespace UE::ChooserEditor::TableEditing
{
	// Add a new column of ColumnType, at the position the editor would place it:
	// randomize columns go last (only one allowed), output columns go before any randomize column, filter columns go before outputs.
	// Returns the index of the new column, or INDEX_NONE if no column was added.
	int32 AddColumn(UChooserTable* Chooser, const UScriptStruct* ColumnType);

	// Move a column to TargetIndex (an insertion index, from before the column is removed), never placing a column after a randomize column.
	// Returns the final index of the moved column.
	int32 MoveColumn(UChooserTable* Chooser, int32 SourceIndex, int32 TargetIndex);

	// Duplicate a column, including its cell data, inserting the copy after it.  Returns the index of the copy.
	int32 DuplicateColumn(UChooserTable* Chooser, int32 ColumnIndex);

	// Copy rows [0, NumRows) and the fallback value from Source to Target (which must be the same column type), replacing Target's cell data.
	// Goes through CopyRow/CopyFallback rather than copying the column struct, because columns can hold per row references which must be
	// re-created for the target chooser (eg PoseSearch columns null their Database references when copied).
	void CopyColumnData(FChooserColumnBase& Target, FChooserColumnBase& Source, int32 NumRows);

	// Delete rows (including ChooserColumn_SpecialIndex_Fallback to remove the fallback result) from the chooser and all its columns.
	// Fallback cell values are kept (as they are when deleting the fallback row in the editor).
	// Returns RowIndexToRemember, adjusted for any rows deleted before it.
	int32 DeleteRows(UChooserTable* Chooser, TConstArrayView<int32> RowsToDelete, int32 RowIndexToRemember = 0);

	// Move rows (keeping their relative order) so that they are inserted before TargetIndex (an index from before the move, or NumRows for the end).
	// Returns the new index of the first moved row.
	int32 MoveRows(UChooserTable* Chooser, TConstArrayView<int32> RowIndices, int32 TargetIndex);

	// Make sure DisabledRows and each column have the same number of row datas as there are results
	void SyncRowCounts(UChooserTable* Chooser);

	// Returns false if a column's cell data doesn't cover RowIndex (ie the chooser needs SyncRowCounts).
	// Only detectable for columns which report their RowValuesPropertyName, others are assumed to be in sync.
	bool HasRowData(FInstancedStruct& ColumnData, int32 RowIndex);

	// Choosers already duplicated during one copy operation, so that choosers referenced from several rows stay shared in the copy
	using FDuplicatedChoosers = TMap<const UChooserTable*, UChooserTable*>;

	// Deep copy a nested chooser into NewOuter, registering it (and any choosers nested inside it) with NewOuter's root chooser.
	// The copy keeps the source's name if it's available.
	// bReuseExistingByName: if NewOuter's root already has a nested chooser with the same name, use it instead of making a copy.  The editor's
	// paste relies on this to move rows (it deletes the rows, then pastes a clipboard copy of them, which must refer to the original choosers).
	UChooserTable* DuplicateNestedChooser(UChooserTable* Chooser, UChooserTable* NewOuter, FDuplicatedChoosers& DuplicatedChoosers, bool bReuseExistingByName = false);

	// Copy rows (which may include ChooserColumn_SpecialIndex_Fallback) or a column into a new transient "clipboard" chooser, which can be
	// pasted into any chooser with Paste.  The clipboard holds its own copies of any nested choosers, and a snapshot of the source's signature.
	UChooserTable* CopyRowsToClipboard(UChooserTable* Chooser, TConstArrayView<int32> RowIndices);
	UChooserTable* CopyColumnToClipboard(UChooserTable* Chooser, int32 ColumnIndex);

	struct FPasteResult
	{
		// rows inserted
		int32 FirstRow = INDEX_NONE;
		int32 NumRows = 0;
		bool bPastedFallback = false;

		// columns inserted (when pasting a column)
		int32 FirstColumn = INDEX_NONE;
		int32 NumColumns = 0;
	};

	// Paste the contents of a clipboard chooser.
	// Pasting rows inserts them before RowInsertIndex, copies cell data in to columns which match by type and input name, and adds columns for
	// the cell data which doesn't match an existing column.  Pasting a column inserts it before ColumnInsertIndex (but never after a randomize column).
	// Column bindings' parameter indices are not remapped, so the target should have compatible parameters.
	// Nested choosers are copied as for DuplicateNestedChooser.
	FPasteResult Paste(UChooserTable* Chooser, UChooserTable* PastedContent, int32 RowInsertIndex, int32 ColumnInsertIndex, bool bReuseNestedChoosersByName = false);

	// Find a struct type by full path name ("/Script/Chooser.BoolColumn"), short name ("BoolColumn" or "FBoolColumn"),
	// or display name ("Bool"), which must be a child of RequiredBase (and not RequiredBase itself).
	const UScriptStruct* FindStructType(const FString& TypeName, const UScriptStruct* RequiredBase, FString& OutError);

	// All non-hidden struct types deriving from Base, as full path names
	TArray<FString> GetAvailableTypes(const UScriptStruct* Base);

	// Get or Set a property value in Unreal text format, by property path.
	// Paths are '.' separated property names, with optional [Index] for array or static array elements, or [Key] for map values.
	// Paths step transparently into the contents of FInstancedStruct properties.
	// An empty path refers to the whole struct (Struct must then be a UScriptStruct).
	bool ExportPropertyPath(const UStruct* Struct, const void* Memory, const FString& Path, UObject* Owner, FString& OutValue, FString& OutError);

	// Import validates the value (by importing it in to a temporary value) before writing anything.  On failure nothing is changed, and
	// BeforeWrite isn't called.  On success, BeforeWrite is called (eg to open a transaction) and then the value is imported in place - values
	// are never copied, since some types don't copy all their data (eg PoseSearch columns).
	bool ImportPropertyPath(const UStruct* Struct, void* Memory, const FString& Path, UObject* Owner, const FString& Value, FString& OutError, TFunctionRef<void()> BeforeWrite);

	// The rules the editor's binding menus use to decide what a chooser property binding can bind to.
	// TypeFilter and bAllowFunctions come from the binding property's BindingType and BindingAllowFunctions metadata.
	struct FBindingFilter
	{
		FString TypeFilter;
		bool bAllowFunctions = true;

		explicit FBindingFilter(const FString& InTypeFilter, bool bInAllowFunctions = true);

		// Can the binding's value be this property (or function return value)
		bool CanBindProperty(const FProperty* Property) const;
		// Can the binding's value be the return value of this member function (which must take no parameters)
		bool CanBindFunction(const UFunction* Function) const;
		// Can the binding refer directly to a struct parameter of this type
		bool CanBindToContextStruct(const UStruct* StructType) const;

		// Can a property be used in a binding chain at all (bindings only see blueprint visible, non editor only properties)
		static bool CanAccessProperty(const FProperty* Property);
		// Can a member function be called by a binding (blueprint callable, thread safe, no parameters)
		static bool CanCallFunction(const UFunction* Function);

	private:
		FString AlternateTypeFilter;
	};

	// Validate a binding chain from a context parameter's type, through a property chain, and convert it to the property access editor's format.
	// Intermediate links must be struct properties, or functions returning objects (bindings can't follow object properties directly).
	// An empty PropertyChain binds directly to the parameter, which only struct parameters support.
	bool ResolveBindingChain(const FBindingFilter& Filter, const UStruct* ContextType, bool bContextIsStruct, int32 ContextMenuIndex,
		TConstArrayView<FName> PropertyChain, TArray<FBindingChainElement>& OutBindingChain, FString& OutError);
}
