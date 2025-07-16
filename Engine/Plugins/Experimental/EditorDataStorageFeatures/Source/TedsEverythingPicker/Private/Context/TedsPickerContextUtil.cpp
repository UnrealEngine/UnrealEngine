// Copyright Epic Games, Inc. All Rights Reserved.

#include "Context/TedsPickerContextUtil.h"

#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"

#include "Elements/Framework/TypedElementQueryContext.h"

#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/SEverythingPicker.h"
#include "Widgets/STedsSearchBox.h"

#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"

namespace UE::Editor::DataStorage::Picker
{
	// A custom query stack node to get top level rows of the given rows to display in the hierarchy viewer
	class FGatherTopLevelRowsNode : public UE::Editor::DataStorage::QueryStack::IRowNode
	{
	public:
		
		FGatherTopLevelRowsNode(const UE::Editor::DataStorage::ICoreProvider* InStorage, TSharedPtr<IRowNode> InParent)
			: Storage(InStorage)
			, Parent(MoveTemp(InParent))
		{
			UpdateRows();
		}
		
		virtual ~FGatherTopLevelRowsNode() override = default;
		
		/** Retrieve access to the rows used by this node. */
		virtual UE::Editor::DataStorage::FRowHandleArrayView GetRows() const override
		{
			return Rows.GetRows();
		}
		
		virtual UE::Editor::DataStorage::FRowHandleArray& GetMutableRows() override
		{
			return Rows;
		}
		
		virtual RevisionId GetRevision() const override
		{
			return Revision;
		}
		
		virtual void Update() override
		{
			Parent->Update();
			if (Parent->GetRevision() != CachedParentRevision)
			{
				UpdateRows();
				CachedParentRevision = Parent->GetRevision();
				Revision++;
			}
		}

		void UpdateRows()
		{
			Rows.Empty();

			UE::Editor::DataStorage::FRowHandleArray RowsToCheck(Parent->GetRows());
			RowsToCheck.Sort();
			for (UE::Editor::DataStorage::RowHandle Row : Parent->GetRows())
			{
				// If the row doesn't have a parent, it is a top level node and can be added
				if (const FTableRowParentColumn* ParentColumn = Storage->GetColumn<FTableRowParentColumn>(Row))
				{
					// If the filtered list contains the parent of the row, it has a visible parent and thus is not a top-level node
					if(!RowsToCheck.Contains(ParentColumn->Parent))
					{
						Rows.Add(Row);
					}
				}
				else
				{
					Rows.Add(Row);
				}
			}
		}

	protected:
		RevisionId Revision = 0;
		const UE::Editor::DataStorage::ICoreProvider* Storage;
		TSharedPtr<IRowNode> Parent;
		UE::Editor::DataStorage::FRowHandleArray Rows;
		RevisionId CachedParentRevision = TNumericLimits<RevisionId>::Max();
	};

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

		TSharedPtr<QueryStack::IRowNode> SearchNode;
		TSharedPtr<SBox> SearchBoxContainer = SNew(SBox);
		if(InArgs._SearchingEnabled)
		{
			SearchBoxContainer->SetContent(SNew(STedsSearchBox)
				.OutSearchNode(&SearchNode)
				.QueryResultsNode(ReferenceQueryResultsNode.ToSharedPtr()));			
		}

		// If there is no SearchNode available, either disabled or there is an internal error, assign it to be the 
		// ReferenceQueryResultsNode so that won't be null
		if(!SearchNode)
		{
			SearchNode = ReferenceQueryResultsNode.ToSharedPtr();
		}

		// Node that filters out the ReferenceQueryResultsNode or SearchNode (if enabled) to generate all the top level nodes
		TSharedRef<FGatherTopLevelRowsNode> TopLevelNode =
			MakeShared<FGatherTopLevelRowsNode>(Storage, SearchNode);

		// Using the Teds Outliner Purpose for matching customization for now
		IUiProvider::FPurposeID PurposeId = IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID();

		auto ParentExtractionFunction = [](const void* Column, const UScriptStruct*)->RowHandle
		{
			const FTableRowParentColumn* ParentColumn = static_cast<const FTableRowParentColumn*>(Column);
			return ParentColumn->Parent;
		};

		TSharedPtr<SHierarchyViewer> ReferenceView = SNew(SHierarchyViewer, FTableRowParentColumn::StaticStruct(), ParentExtractionFunction)
			.AllNodeProvider(SearchNode)
			.TopLevelNodeProvider(TopLevelNode)
			.Columns({ FTypedElementLabelColumn::StaticStruct(), FTypedElementClassTypeInfoColumn::StaticStruct() })
			.CellWidgetPurpose(PurposeId)
			.OnSelectionChanged(InArgs._OnSelectionChanged)
			.DefaultExpansionState(SHierarchyViewer::EExpansionState::Expanded);

		ChildSlot
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f, 4.0f)
				[
					SearchBoxContainer.ToSharedRef()
				]
				+ SVerticalBox::Slot()
				[
					ReferenceView.ToSharedRef()
				]
			];
	}
}