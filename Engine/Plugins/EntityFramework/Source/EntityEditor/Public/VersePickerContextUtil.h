// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Context/TedsPickerContextUtil.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Templates/Function.h"
#include "Widgets/SCompoundWidget.h"

class FEditorModeTools;

namespace UE::Editor::DataStorage
{
	class FColumnMetaData;
}

namespace UE::Editor::DataStorage::QueryStack
{
	class IRowNode;
}

namespace UE::Editor::DataStorage::Picker
{
	/**
	 * Verse-aware wrapper around SObjectReferenceContextView: lists the same rows, minus the ones whose Verse access
	 * specifiers hide them from the scope the picker was opened in.
	 *
	 * Without specifying a scope row the access checks fail open and the view behaves like the plain SObjectReferenceContextView.
	 *
	 * Every SObjectReferenceContextView argument is mirrored here and forwarded.
	 */
	class SVerseObjectReferenceContextView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SVerseObjectReferenceContextView)
			: _ScopeRow(InvalidRowHandle)
			, _ScopeQueryRow(InvalidRowHandle)
			, _SearchingEnabled(false)
			, _FocusSearchBoxWhenOpened(false)
			, _Columns({ FTypedElementLabelColumn::StaticStruct(), FTypedElementClassTypeInfoColumn::StaticStruct() })
			, _PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
			, _CellWidgetPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID())
			, _GenerateRowToolTips(false)
			, _ShowViewportPicker(false)
			, _ShowAncestors(false)
			, _AncestorsRoot(InvalidRowHandle)
			{}
			SLATE_ARGUMENT(RowHandle, ScopeRow) // The scope row used for access specifier checks
			SLATE_ARGUMENT(RowHandle, ScopeQueryRow) // Row the scope is resolved against. @see SceneGraphEditorUtil::ResolveEditingScopeVerseRow
			SLATE_ARGUMENT(FQueryDescription, Query)
			SLATE_ARGUMENT(TSharedPtr<QueryStack::IRowNode>, QueryStack) // Advanced: QueryStack allows finer control over displayed data. Will be used instead of Query if specified
			SLATE_ARGUMENT(FOnSelectionChanged, OnSelectionChanged)
			SLATE_ARGUMENT(FHierarchyHandle, HierarchyHandle)
			SLATE_ARGUMENT(bool, SearchingEnabled)
			SLATE_ARGUMENT(bool, FocusSearchBoxWhenOpened)
			SLATE_ARGUMENT(TArray<TWeakObjectPtr<const UScriptStruct>>, Columns) // Advanced: Columns to display in the view.
			SLATE_ARGUMENT(TWeakObjectPtr<const UScriptStruct>, PrimaryColumn) // Advanced: Column sorted by default and holding the expander arrow.
			SLATE_ARGUMENT(IUiProvider::FPurposeID, CellWidgetPurpose) // Advanced: Widget purpose used to construct cell widgets.
			SLATE_ARGUMENT(bool, GenerateRowToolTips) // If true, each row builds an SRowToolTip and cell widgets suppress their own tooltips.
			SLATE_ARGUMENT(TArray<TSharedPtr<FColumnMetaData>>, ColumnMetaData) // Advanced: per-column widget metadata forwarded to constructed cell widgets.
			SLATE_ARGUMENT(bool, ShowViewportPicker) // If true and PickerModeTools is valid, shows an eyedropper button that picks a row by clicking its object in the viewport.
			SLATE_ARGUMENT(TWeakPtr<FEditorModeTools>, PickerModeTools) // Mode manager the viewport pick runs in. Required to show viewport picker eyedropper button.
			SLATE_ARGUMENT(bool, ShowAncestors) // If true, the hierarchy parents of the listed rows are shown above them, dimmed and unselectable unless listed themselves.
			SLATE_ARGUMENT(RowHandle, AncestorsRoot) // With ShowAncestors, parents are only added up to this row, e.g. the editing scope's root entity: the root itself can be shown, nothing above it. Invalid means no limit.
		SLATE_END_ARGS()

		ENTITYEDITOR_API void Construct(const FArguments& InArgs);
	};

	/**
	 * Verse-aware wrapper around STypeListContextView: lists the same types, minus the ones the Verse access
	 * specifiers hide from the scope the picker was opened in.
	 *
	 * Which specifier is consulted depends on AccessVerb, and the two are not interchangeable. Construct is defined
	 * for class paths only: the provider denies it for every other path kind, so a picker listing interfaces (or
	 * anything else that cannot be instantiated) has to ask for Read or it comes back empty.
	 *
	 * Construct additionally excludes types that are abstract or flagged out of pickers, which Read leaves in.
	 *
	 * Without specifying a scope row the access checks fail open and the view behaves like the plain STypeListContextView.
	 *
	 * Every STypeListContextView argument is mirrored here and forwarded except RowFilter which this context specifies; ClassFilter adds to it.
	 */
	class SVerseTypeListContextView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SVerseTypeListContextView)
			: _ScopeRow(InvalidRowHandle)
			, _ScopeQueryRow(InvalidRowHandle)
			, _AccessVerb(EVerseAccessVerb::Construct)
			, _ShowBaseType(true)
			, _SearchingEnabled(false)
			, _FocusSearchBoxWhenOpened(false)
			, _Columns({ FTypedElementLabelColumn::StaticStruct(), FTypedElementClassTypeInfoColumn::StaticStruct() })
			, _PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
			, _CellWidgetPurpose(IUiProvider::FPurposeInfo("General", "Cell", NAME_None).GeneratePurposeID())
			, _GenerateRowToolTips(false)
			{}
			SLATE_ARGUMENT(RowHandle, ScopeRow) // The scope row used for access specifier checks
			SLATE_ARGUMENT(RowHandle, ScopeQueryRow) // Row the scope is resolved against. @see SceneGraphEditorUtil::ResolveEditingScopeVerseRow
			SLATE_ARGUMENT(EVerseAccessVerb, AccessVerb) // What the listed type is for: Construct to instantiate it, Read to only name it. Write is not meaningful for a type.
			SLATE_ARGUMENT(TFunction<bool(const UClass& Class)>, ClassFilter) // If set, a listed class must also pass this filter, on top of the access check
			SLATE_ARGUMENT(TOptional<FQueryDescription>, Query) // If set will perform the requested query. Ex: Select().Where().All<FClassTypeInfoTag>().Compile(). Results Intersect with BaseType
			SLATE_ARGUMENT(TSharedPtr<QueryStack::IRowNode>, QueryStack) // Advanced: QueryStack allows finer control over displayed data. Will be used instead of Query if specified
			SLATE_ARGUMENT(UStruct*, BaseType) // If set, will collect a list of BaseType + SubTypes. Results intersect with Query
			SLATE_ARGUMENT(bool, ShowBaseType) // If false, BaseType itself will not be included in the results
			SLATE_ARGUMENT(FOnSelectionChanged, OnSelectionChanged)
			SLATE_ARGUMENT(bool, SearchingEnabled)
			SLATE_ARGUMENT(bool, FocusSearchBoxWhenOpened)
			SLATE_ARGUMENT(TArray<TWeakObjectPtr<const UScriptStruct>>, Columns) // Advanced: Columns to display in the view.
			SLATE_ARGUMENT(TWeakObjectPtr<const UScriptStruct>, PrimaryColumn) // Advanced: Column sorted by default.
			SLATE_ARGUMENT(IUiProvider::FPurposeID, CellWidgetPurpose) // Advanced: Widget purpose used to construct cell widgets.
			SLATE_ARGUMENT(bool, GenerateRowToolTips) // If true, each row builds an SRowToolTip and cell widgets suppress their own tooltips.
			SLATE_ARGUMENT(TArray<TSharedPtr<FColumnMetaData>>, ColumnMetaData) // Advanced: per-column widget metadata forwarded to constructed cell widgets.
		SLATE_END_ARGS()

		ENTITYEDITOR_API void Construct(const FArguments& InArgs);
	};
}
