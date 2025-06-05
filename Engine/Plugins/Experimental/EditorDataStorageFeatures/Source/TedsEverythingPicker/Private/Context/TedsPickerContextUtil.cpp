// Copyright Epic Games, Inc. All Rights Reserved.

#include "Context/TedsPickerContextUtil.h"

#include "Elements/Common/EditorDataStorageFeatures.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"

#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/SEverythingPicker.h"

#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"

namespace UE::Editor::DataStorage::Picker
{
	void SObjectReferenceContextView::Construct(const FArguments& InArgs)
	{
		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);

		ensure(Storage);

		TSharedRef<QueryStack::FQueryNode> ReferenceQueryNode =
			MakeShared<QueryStack::FQueryNode>(*Storage, InArgs._Query);

		TSharedRef<QueryStack::FRowQueryResultsNode> ReferenceQueryResultsNode =
			MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
				ReferenceQueryNode, QueryStack::FRowQueryResultsNode::ESyncFlags::RefreshOnUpdate);

		// Using the Teds Outliner Purpose for matching customization for now
		IUiProvider::FPurposeID PurposeId = IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID();

		TSharedPtr<SHierarchyViewer> ReferenceView = SNew(SHierarchyViewer)
			.QueryStack(ReferenceQueryResultsNode)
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