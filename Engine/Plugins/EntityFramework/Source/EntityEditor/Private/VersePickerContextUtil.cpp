// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePickerContextUtil.h"

#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "SceneGraphEditorUtil.h"
#include "TedsQueryNode.h"
#include "TedsRowArrayNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VersePickerContextUtil"

namespace UE::Editor::DataStorage::Picker
{
	void SVerseObjectReferenceContextView::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		
		if (!ensureMsgf(Storage, TEXT("Cannot initialize SVerseObjectReferenceContextView without TEDS enabled")))
		{
			return;
		}
		
		RowHandle ScopeVerseRow = SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, InArgs._ScopeRow, InArgs._ScopeQueryRow);
		
		// SObjectReferenceContextView has no per-row filter argument, so the access check has to be appended to the
		// query stack. That means resolving Query into a node here, the same way SObjectReferenceContextView would
		// have, and handing the wrapped node over as QueryStack instead.
		TSharedPtr<QueryStack::IRowNode> BaseNode = InArgs._QueryStack;
		if (!BaseNode.IsValid())
		{
			TSharedRef<QueryStack::FQueryNode> ReferenceQueryNode =
				MakeShared<QueryStack::FQueryNode>(*Storage, InArgs._Query);

			if (ReferenceQueryNode->GetQuery() != InvalidQueryHandle)
			{
				BaseNode = MakeShared<QueryStack::FRowQueryResultsNode>(*Storage, ReferenceQueryNode,
					QueryStack::FRowQueryResultsNode::ESyncActions::ForceRefreshOnUpdate);
			}
			else
			{
				BaseNode = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
			}
		}

		// Filter the rows by any access specifiers applicable for the scope. 
		// This resolves the VerseFieldValueOf relation on the value row to reach its declaration row, which is where the access specifier is stored.
		const EAccessResult MinAccessLevel = InArgs._MinAccessLevel;
		
		TSharedPtr<QueryStack::FRowFilterNode> AccessSpecifierFilterNode =
			MakeShared<QueryStack::FRowFilterNode>(Storage, BaseNode,
				[Storage, ScopeVerseRow, MinAccessLevel](TConstQueryContext<CurrentRowInfo> Context)
				{
					return UE::SceneGraphEditorUtil::CanReadValueFieldFromScope(
						*Storage, ScopeVerseRow, Context.GetCurrentRow(), MinAccessLevel);
				});

		ChildSlot
			[
				SNew(SObjectReferenceContextView)
					.QueryStack(AccessSpecifierFilterNode)
					.OnSelectionChanged(InArgs._OnSelectionChanged)
					.HierarchyHandle(InArgs._HierarchyHandle)
					.SearchingEnabled(InArgs._SearchingEnabled)
					.FocusSearchBoxWhenOpened(InArgs._FocusSearchBoxWhenOpened)
					.Columns(InArgs._Columns)
					.PrimaryColumn(InArgs._PrimaryColumn)
					.CellWidgetPurpose(InArgs._CellWidgetPurpose)
					.GenerateRowToolTips(InArgs._GenerateRowToolTips)
					.ColumnMetaData(InArgs._ColumnMetaData)
					.ShowViewportPicker(InArgs._ShowViewportPicker)
					.PickerModeTools(InArgs._PickerModeTools)
			];
	}

	void SVerseTypeListContextView::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		
		if (!ensureMsgf(Storage, TEXT("Cannot initialize SVerseTypeListContextView without TEDS enabled")))
		{
			return;
		}
		
		RowHandle ScopeVerseRow = SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, InArgs._ScopeRow, InArgs._ScopeQueryRow);

		const EAccessResult MinAccessLevel = InArgs._MinAccessLevel;
		const bool bConstructing = InArgs._AccessVerb != EVerseAccessVerb::Read;
		ensureMsgf(InArgs._AccessVerb != EVerseAccessVerb::Write,
			TEXT("Write is not a meaningful access verb for a type; SVerseTypeListContextView is treating it as Construct"));

		ChildSlot
			[
				SNew(STypeListContextView)
					.RowFilter(BuildConstQueryFunction<bool>(
						[Storage, ScopeVerseRow, MinAccessLevel, bConstructing](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementClassTypeInfoColumn& ClassTypeInfoColumn)
						{
							// Also apply a filter to not show classes that are hidden from pickers
							const UClass* Class = ClassTypeInfoColumn.TypeInfo.Get();
							if (Class == nullptr || Class->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_Deprecated))
							{
								return false;
							}

							if (!bConstructing)
							{
								return UE::SceneGraphEditorUtil::CanReadClassFromScope(*Storage, ScopeVerseRow, Class, MinAccessLevel);
							}

							// The access provider refuses abstract class paths for Construct already, but only once it has a provider, an enforcing CVar 
							// and a mapped Verse path for the class. 
							// Everything else fails open, so when constructing we filter out abstract types manually as a fail-safe.
							if (Class->HasAnyClassFlags(CLASS_Abstract))
							{
								return false;
							}

							// Hide classes that can't be created without supplying values for fields that have no default
							if (!UE::SceneGraphEditorUtil::IsVerseClassConstructible(Class))
							{
								return false;
							}

							return UE::SceneGraphEditorUtil::CanConstructClassFromScope(*Storage, ScopeVerseRow, Class, MinAccessLevel);
						}))
					.Query(InArgs._Query)
					.QueryStack(InArgs._QueryStack)
					.BaseType(InArgs._BaseType)
					.ShowBaseType(InArgs._ShowBaseType)
					.OnSelectionChanged(InArgs._OnSelectionChanged)
					.SearchingEnabled(InArgs._SearchingEnabled)
					.FocusSearchBoxWhenOpened(InArgs._FocusSearchBoxWhenOpened)
					.Columns(InArgs._Columns)
					.PrimaryColumn(InArgs._PrimaryColumn)
					.CellWidgetPurpose(InArgs._CellWidgetPurpose)
					.GenerateRowToolTips(InArgs._GenerateRowToolTips)
					.ColumnMetaData(InArgs._ColumnMetaData)
			];
	}
}

#undef LOCTEXT_NAMESPACE
