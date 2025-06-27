// Copyright Epic Games, Inc. All Rights Reserved.

#include "Context/TedsPickerContextUtil.h"

#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"

#include "Elements/Framework/TypedElementQueryContext.h"

#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/SEverythingPicker.h"

#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"

namespace UE::Editor::DataStorage::Picker
{
	void SObjectReferenceContextView::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);

		ensure(Storage);

		TSharedRef<QueryStack::FQueryNode> ReferenceQueryNode =
			MakeShared<QueryStack::FQueryNode>(*Storage, InArgs._Query);

		TSharedRef<QueryStack::FRowQueryResultsNode> ReferenceQueryResultsNode =
			MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
				ReferenceQueryNode, QueryStack::FRowQueryResultsNode::ESyncFlags::RefreshOnUpdate);

		// Node that filters out the ReferenceQueryResultsNode to generate all the top level nodes
		TSharedRef<QueryStack::IRowNode> TopLevelNode =
			MakeShared<QueryStack::FRowFilterNode>(Storage, ReferenceQueryResultsNode.ToSharedPtr(),
				[](TQueryContext<SingleRowInfo>& Context)
				{
					return !Context.CurrentRowHasColumns<FTableRowParentColumn>();
				});

		// Using the Teds Outliner Purpose for matching customization for now
		IUiProvider::FPurposeID PurposeId = IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID();

		auto ParentExtractionFunction = [](const void* Column, const UScriptStruct*)->RowHandle
		{
			const FTableRowParentColumn* ParentColumn = static_cast<const FTableRowParentColumn*>(Column);
			return ParentColumn->Parent;
		};

		TSharedPtr<SHierarchyViewer> ReferenceView = SNew(SHierarchyViewer, FTableRowParentColumn::StaticStruct(), ParentExtractionFunction)
			.AllNodeProvider(ReferenceQueryResultsNode)
			.TopLevelNodeProvider(TopLevelNode)
			.Columns({ FTypedElementLabelColumn::StaticStruct(), FTypedElementClassTypeInfoColumn::StaticStruct() })
			.CellWidgetPurpose(PurposeId)
			.OnSelectionChanged(InArgs._OnSelectionChanged)
			.DefaultExpansionState(SHierarchyViewer::EExpansionState::Expanded);

		ChildSlot
			[
				ReferenceView.ToSharedRef()
			];
	}
}