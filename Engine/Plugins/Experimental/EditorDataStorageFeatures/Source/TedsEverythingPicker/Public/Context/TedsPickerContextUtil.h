// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Context/TedsPickerContext.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryFunctions.h" // TConstQueryFunction
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "Widgets/SCompoundWidget.h"

class FEditorModeTools;

#define UE_API TEDSEVERYTHINGPICKER_API

namespace UE::Editor::DataStorage
{
	class FColumnMetaData;
}

namespace UE::Editor::DataStorage::QueryStack
{
	class FRowFilterNode;
	class IRowNode;
}

namespace UE::Editor::DataStorage::Picker
{
	DECLARE_DELEGATE_TwoParams(FOnSelectionChanged, RowHandle, ESelectInfo::Type);

	class SObjectReferenceContextView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SObjectReferenceContextView)
			: _SearchingEnabled(false)
			, _FocusSearchBoxWhenOpened(false)
			, _Columns({ FTypedElementLabelColumn::StaticStruct(), FTypedElementClassTypeInfoColumn::StaticStruct() })
			, _PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
			, _CellWidgetPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID())
			, _GenerateRowToolTips(false)
			, _ShowViewportPicker(false)
			, _ShowAncestors(false)
			, _AncestorsRoot(InvalidRowHandle)
			{}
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
			SLATE_ARGUMENT(bool, ShowAncestors) // If true, the hierarchy parents of the listed rows are shown above them, added after search so matches stay under their parents. Parents that aren't listed rows themselves are dimmed and can't be selected. Parents stop at rows hidden from UI (FHideRowFromUITag), since nothing above those could connect.
			SLATE_ARGUMENT(RowHandle, AncestorsRoot) // With ShowAncestors, parents are only added up to this row (e.g. the editing scope's root): the root itself can be shown, everything above it is left out. Invalid means no limit.
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);
	};

	class STypeListContextView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STypeListContextView)
			: _ShowBaseType(true)
			, _SearchingEnabled(false)
			, _FocusSearchBoxWhenOpened(false)
			, _Columns({ FTypedElementLabelColumn::StaticStruct(), FTypedElementClassTypeInfoColumn::StaticStruct() })
			, _PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
			, _CellWidgetPurpose(IUiProvider::FPurposeInfo("General", "Cell", NAME_None).GeneratePurposeID())
			, _GenerateRowToolTips(false)
			{}
			SLATE_ARGUMENT(TOptional<FQueryDescription>, Query) // If set will perform the requested query. Ex: Select().Where().All<FClassTypeInfoTag>().Compile(). Results Intersect with BaseType
			SLATE_ARGUMENT(TSharedPtr<QueryStack::IRowNode>, QueryStack) // Advanced: QueryStack allows finer control over displayed data. Will be used instead of Query if specified
			SLATE_ARGUMENT(UStruct*, BaseType) // If set, will collect a list of BaseType + SubTypes. Results intersect with Query
			SLATE_ARGUMENT(bool, ShowBaseType) // If false, BaseType itself will not be included in the results
			SLATE_ARGUMENT(UE::Editor::DataStorage::Queries::TConstQueryFunction<bool>, RowFilter) // If set, applies a filter over the final row list resolved after the intersection
			SLATE_ARGUMENT(FOnSelectionChanged, OnSelectionChanged)
			SLATE_ARGUMENT(bool, SearchingEnabled)
			SLATE_ARGUMENT(bool, FocusSearchBoxWhenOpened)
			SLATE_ARGUMENT(TArray<TWeakObjectPtr<const UScriptStruct>>, Columns) // Advanced: Columns to display in the view.
			SLATE_ARGUMENT(TWeakObjectPtr<const UScriptStruct>, PrimaryColumn) // Advanced: Column sorted by default.
			SLATE_ARGUMENT(IUiProvider::FPurposeID, CellWidgetPurpose) // Advanced: Widget purpose used to construct cell widgets.
			SLATE_ARGUMENT(bool, GenerateRowToolTips) // If true, each row builds an SRowToolTip and cell widgets suppress their own tooltips.
			SLATE_ARGUMENT(TArray<TSharedPtr<FColumnMetaData>>, ColumnMetaData) // Advanced: per-column widget metadata forwarded to constructed cell widgets.
		SLATE_END_ARGS()

		UE_API void Construct(const FArguments& InArgs);
	};
}

#undef UE_API
