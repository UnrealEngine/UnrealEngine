// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePickerContextUtil.h"

#include "ClassAccess/ClassAccessValidator.h"
#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "AccessSpecifier/VerseAccessUtil.h"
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
		TSharedPtr<QueryStack::FRowFilterNode> AccessSpecifierFilterNode =
			MakeShared<QueryStack::FRowFilterNode>(Storage, BaseNode,
				[Storage, ScopeVerseRow](TConstQueryContext<CurrentRowInfo> Context)
				{
					return UE::EntityEditor::AccessSpecifier::CanReadValueFieldFromScope(
						*Storage, ScopeVerseRow, Context.GetCurrentRow(), UE::EntityEditor::AccessSpecifier::EVisibleAs::OwnClass).bAllowed;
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
					.ShowAncestors(InArgs._ShowAncestors)
					.AncestorsRoot(InArgs._AncestorsRoot)
			];
	}

	void SVerseTypeListContextView::Construct(const FArguments& InArgs)
	{
		using namespace UE::EntityEditor;

		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		
		if (!ensureMsgf(Storage, TEXT("Cannot initialize SVerseTypeListContextView without TEDS enabled")))
		{
			return;
		}
		
		const FClassAccessValidator AccessValidator = FClassAccessValidator::ForEditingScope(InArgs._ScopeRow, InArgs._ScopeQueryRow);
		const EVerseAccessVerb AccessVerb = InArgs._AccessVerb;
		ensureMsgf(AccessVerb != EVerseAccessVerb::Write,
			TEXT("Write is not a meaningful access verb for a type; SVerseTypeListContextView is treating it as Construct"));
		const EClassAccessVerb Verb = (AccessVerb == EVerseAccessVerb::Read) ? EClassAccessVerb::Read : EClassAccessVerb::Construct;

		ChildSlot
			[
				SNew(STypeListContextView)
					.RowFilter(BuildConstQueryFunction<bool>(
						[AccessValidator, Verb, ClassFilter = InArgs._ClassFilter](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementClassTypeInfoColumn& ClassTypeInfoColumn) -> bool
						{
							const UClass* Class = ClassTypeInfoColumn.TypeInfo.Get();
							return CanPickClass(AccessValidator, Class, Verb) && (!ClassFilter || (Class && ClassFilter(*Class)));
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
