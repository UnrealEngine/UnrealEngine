// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Context/TedsPickerContextUtil.h"

#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "DataStorage/MapKey.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"

#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Framework/TypedElementQueryContext.h"

#include "QueryStack/HierarchyAncestorsNode.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/STedsTableViewer.h"

#include "Widgets/SEverythingPicker.h"
#include "Widgets/STedsSearchBox.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"

#include "TedsRelationNode.h"
#include "TedsRowArrayNode.h"
#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsRowMergeNode.h"
#include "TedsRowFilterNode.h"
#include "EditorModeTedsViewportPicker.h"

#define LOCTEXT_NAMESPACE "TedsPickerContextUtil"

namespace UE::Editor::DataStorage::Picker
{
	void SObjectReferenceContextView::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);

		if (!ensureMsgf(Storage, TEXT("Cannot create a TEDS ObjectReferenceContext widget before TEDS is initialized")))
		{
			ChildSlot
				[
					SNew(STextBlock)
						.Text(LOCTEXT("ObjectReferenceErrorCheck", "No valid editor data storage available."))
				];
			return;
		}

		TSharedPtr<QueryStack::IRowNode> FinalNode = nullptr;
		if (!InArgs._QueryStack.IsValid())
		{
			TSharedRef<QueryStack::FQueryNode> ReferenceQueryNode =
				MakeShared<QueryStack::FQueryNode>(*Storage, InArgs._Query);

			if (ReferenceQueryNode->GetQuery() != InvalidQueryHandle)
			{
				FinalNode =
					MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
						ReferenceQueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::ForceRefreshOnUpdate);
			}
			else
			{
				FinalNode = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
			}
		}
		else
		{
			FinalNode = InArgs._QueryStack;
		}

		// Determines rows that eyedropper can pick, purposefully does not include search filtering
		TSharedPtr<QueryStack::IRowNode> EyedropperPickableNode = FinalNode;

		// Append a search node on the end
		TSharedPtr<QueryStack::IRowNode> SearchNode;
		TSharedPtr<STedsSearchBox> SearchBox;
		TSharedPtr<SBox> SearchBoxContainer = SNew(SBox);
		if(InArgs._SearchingEnabled)
		{
			SearchBox = SNew(STedsSearchBox)
				.InSearchableRowNode(FinalNode)
				.OutSearchNode(&SearchNode)
				.FocusSearchBoxWhenOpened(InArgs._FocusSearchBoxWhenOpened);

			SearchBoxContainer->SetContent(SearchBox.ToSharedRef());
		}

		if(SearchNode)
		{
			FinalNode = SearchNode;
		}
		
		// Using the Teds Outliner Purpose for matching customization for now
		IUiProvider::FPurposeID PurposeId = IUiProvider::FPurposeInfo("SceneOutliner", "RowLabel", NAME_None).GeneratePurposeID();

		TSharedPtr<FHierarchyViewerData> HierarchyData = MakeShared<FHierarchyViewerData>(*Storage, InArgs._HierarchyHandle);
		
		FTedsConditionalUIRowTags ConditionalUIRowTags;
		if (InArgs._ShowAncestors)
		{
			// After the search node, so each match keeps its parents rather than the parents being filtered out by the search too.
			// Stop above the requested root, and at rows the hierarchy viewer hides: their children would show as top-level rows anyway, so
			// anything above them would only appear as unconnected rows.
			FinalNode = MakeShared<QueryStack::FHierarchyAncestorsNode>(*Storage, HierarchyData, FinalNode,
				[AncestorsRoot = InArgs._AncestorsRoot, HierarchyData](const ICoreProvider& InStorage, RowHandle Ancestor)
				{
					if (InStorage.HasColumns<FHideRowFromUITag>(Ancestor))
					{
						return true;
					}
					if (!InStorage.IsRowAvailable(AncestorsRoot))
					{
						return false;
					}
					// The root itself is still shown; only the rows above it are left out
					for (RowHandle AboveRoot = HierarchyData->GetParent(InStorage, AncestorsRoot); InStorage.IsRowAvailable(AboveRoot);
						AboveRoot = HierarchyData->GetParent(InStorage, AboveRoot))
					{
						if (AboveRoot == Ancestor)
						{
							return true;
						}
					}
					return false;
				});

			// Only the listed rows can be picked. The parents that were added for context are shown, but can't be selected.
			ConditionalUIRowTags.Add({ FTedsTableViewerUnselectableRowTag::StaticStruct() },
				[EyedropperPickableNode](const ICoreProvider&, RowHandle Item)
				{
					return !EyedropperPickableNode->GetRows().Contains(Item);
				});
		}

		TSharedPtr<SHierarchyViewer> ReferenceView = SNew(SHierarchyViewer, HierarchyData)
			.AllNodeProvider(FinalNode)
			.Columns(InArgs._Columns)
			.PrimaryColumn(InArgs._PrimaryColumn)
			.CellWidgetPurpose(PurposeId)
			.ColumnMetaData(InArgs._ColumnMetaData)
			.OnSelectionChanged(InArgs._OnSelectionChanged)
			.GenerateRowToolTip(InArgs._GenerateRowToolTips)
			.ConditionalUIRowTags(MoveTemp(ConditionalUIRowTags));

		if (SearchBox)
		{
			SearchBox->SetTableViewerOwner(ReferenceView);
		}

		ReferenceView->ExpandAll();

		// Close only the options menu so the reference picker stays open.
		FMenuBuilder ViewOptionsMenu(true, nullptr, nullptr, true);
		ViewOptionsMenu.BeginSection("Hierarchy", LOCTEXT("HierarchyHeading", "Hierarchy"));
		ViewOptionsMenu.AddMenuEntry(
			LOCTEXT("ExpandAll", "Expand All"),
			LOCTEXT("ExpandAllToolTip", "Expand all items in the hierarchy"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(ReferenceView.ToSharedRef(), &SHierarchyViewer::ExpandAll)));
		ViewOptionsMenu.AddMenuEntry(
			LOCTEXT("CollapseAll", "Collapse All"),
			LOCTEXT("CollapseAllToolTip", "Collapse all items in the hierarchy"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(ReferenceView.ToSharedRef(), &SHierarchyViewer::CollapseAll)));
		ViewOptionsMenu.EndSection();

		// The viewport eyedropper requires ShowViewportPicker to be passed in as true and a valid PickerModeTools to be passed in; otherwise the button is hidden.
		const bool bShowViewportPicker = InArgs._ShowViewportPicker && InArgs._PickerModeTools.IsValid();
		// Filters what the eyedropper can validly select based on the same filter as the everything picker query stack besides the search filtering.
		TFunction<bool(RowHandle)> FilterEyedropper = [EyedropperPickableNode](RowHandle Row)
			{
				return EyedropperPickableNode->GetRows().Contains(Row);
			};
		TFunction<void(RowHandle)> OnObjectRowSelected = [OnSelectionChanged = InArgs._OnSelectionChanged](RowHandle PickedRow)
			{
				OnSelectionChanged.ExecuteIfBound(PickedRow, ESelectInfo::OnMouseClick);
			};
		
		ChildSlot
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(4.0f, 4.0f)
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						[
							SearchBoxContainer.ToSharedRef()
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.0f, 0.0f, 0.0f, 0.0f)
						[
							// Eye-dropper: pick a row by clicking its object in the viewport. Uses the same
							// row-pickability filter as the list except for the search filter.
							SNew(SButton)
								.Visibility(bShowViewportPicker ? EVisibility::Visible : EVisibility::Collapsed)
								.ButtonStyle(FAppStyle::Get(), "SimpleButton")
								.ToolTipText(LOCTEXT("ViewportPickerToolTip", "Pick an object by clicking it in the viewport"))
								.OnClicked_Lambda([ModeTools = InArgs._PickerModeTools, FilterEyedropper, OnObjectRowSelected]()
									{
										FSlateApplication::Get().DismissAllMenus();
										BeginTedsViewportPickingMode(ModeTools.Pin().Get(), FilterEyedropper, OnObjectRowSelected);
										return FReply::Handled();
									})
								[
									SNew(SImage)
										.Image(FAppStyle::GetBrush("Icons.EyeDropper"))
										.ColorAndOpacity(FSlateColor::UseForeground())
								]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SComboButton)
								.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButtonWithIcon")
								.HasDownArrow(false)
								.ToolTipText(LOCTEXT("ViewOptionsToolTip", "View options"))
								.MenuContent()
								[
									ViewOptionsMenu.MakeWidget()
								]
								.ButtonContent()
								[
									SNew(SImage)
										.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
										.ColorAndOpacity(FSlateColor::UseForeground())
								]
						]
				]
				+ SVerticalBox::Slot()
				[
					ReferenceView.ToSharedRef()
				]
			];
	}

	void STypeListContextView::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);

		if (!ensureMsgf(Storage, TEXT("Cannot create a TEDS TypeListContext widget before TEDS is initialized")))
		{
			ChildSlot
				[
					SNew(STextBlock)
						.Text(LOCTEXT("TypeListErrorText", "No valid editor data storage available."))
				];
			return;
		}

		// The node to hold the query (or query node) the user provided
        TSharedPtr<QueryStack::IRowNode> QueryNode = nullptr;
        
        // The node to hold the hierarchical type view of the base class
        TSharedPtr<QueryStack::IRowNode> HierarchyNode = nullptr;
        
        // The final node will be the intersection of the two nodes
        TSharedPtr<QueryStack::IRowNode> FinalNode = nullptr;

		if (InArgs._QueryStack.IsValid())
		{
			QueryNode = InArgs._QueryStack;
		}
		else if (InArgs._Query.IsSet())
		{
			TSharedRef<QueryStack::FQueryNode> TypeQueryNode =
				MakeShared<QueryStack::FQueryNode>(*Storage, InArgs._Query.GetValue());
			
			if (TypeQueryNode->GetQuery() != InvalidQueryHandle)
			{
				QueryNode =
					MakeShared<QueryStack::FRowQueryResultsNode>(*Storage,
						TypeQueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::ForceRefreshOnUpdate);
			}
			// else: leave QueryNode null so a BaseType-only view resolves to the hierarchy directly rather than intersecting it against an empty query result 
		}

		if (InArgs._BaseType)
		{
			const RelationTypeHandle TypeRelation = Storage->FindRelationType(TypeInfo::TypeInheritsFromRelationName);
			const RowHandle BaseClassRowHandle = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(InArgs._BaseType));
			if (Storage->IsValidRelationType(TypeRelation) && Storage->IsRowAvailable(BaseClassRowHandle))
			{
				FRowHandleArray BaseClassHandleArray;
				BaseClassHandleArray.Add(BaseClassRowHandle);
				const TSharedPtr<QueryStack::IRowNode> BaseClassRowNode = MakeShared<QueryStack::FRowArrayNode>(BaseClassHandleArray);

				QueryStack::FRelationRowNode::FOptions Options
				{
					.Direction = QueryStack::FRelationRowNode::ERelationDirection::ObjectToSubject,
					.bRecursive = true,
					.bIncludeSourceRows = InArgs._ShowBaseType,
					.bRefreshOnUpdate = true,
				};
				HierarchyNode = MakeShared<QueryStack::FRelationRowNode>(*Storage, BaseClassRowNode, TypeRelation, MoveTemp(Options));
			}
		}
		
		if (HierarchyNode)
		{
			// If we had a valid query and a valid base class we will take the intersection of the two lists as our final
			if (QueryNode)
			{
				TSharedPtr<QueryStack::IRowNode> MergeNodes[] = { QueryNode, HierarchyNode };
				
				FinalNode =	MakeShared<QueryStack::FRowMergeNode>(MergeNodes, QueryStack::FRowMergeNode::EMergeApproach::Repeating);
			}
			// If we only have a valid base class we will use it as the final node
			else
			{
				FinalNode = HierarchyNode;
			}
		}
		// If there is no valid base class, intentionally leave FinalNode as empty to display an empty list
		else
		{
			FinalNode = MakeShared<QueryStack::FRowArrayNode>(FRowHandleArray());
		}

		// Optional per-row filter, applied over the resolved row set so filtering runs only on the BaseType-derived
		// (or query) rows rather than the full class table.
		if (InArgs._RowFilter.Function)
		{
			FinalNode = MakeShared<QueryStack::FRowFilterNode>(Storage, FinalNode, InArgs._RowFilter);
		}

		TSharedPtr<QueryStack::IRowNode> SearchNode;
		TSharedPtr<STedsSearchBox> SearchBox;
		TSharedPtr<SBox> SearchBoxContainer = SNew(SBox);
		if (InArgs._SearchingEnabled)
		{
			SearchBox = SNew(STedsSearchBox)
				.InSearchableRowNode(FinalNode)
				.OutSearchNode(&SearchNode)
				.FocusSearchBoxWhenOpened(InArgs._FocusSearchBoxWhenOpened);

			SearchBoxContainer->SetContent(SearchBox.ToSharedRef());
		}

		if (SearchNode)
		{
			FinalNode = SearchNode;
		}

		TSharedPtr<STedsTableViewer> TypeListView = SNew(STedsTableViewer)
			.QueryStack(FinalNode)
			.Columns(InArgs._Columns)
			.PrimaryColumn(InArgs._PrimaryColumn)
			.CellWidgetPurpose(InArgs._CellWidgetPurpose)
			.OnSelectionChanged(InArgs._OnSelectionChanged)
			.GenerateRowToolTip(InArgs._GenerateRowToolTips)
			.ColumnMetaData(InArgs._ColumnMetaData);

		if (SearchBox)
		{
			SearchBox->SetTableViewerOwner(TypeListView);
		}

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
						TypeListView.ToSharedRef()
					]
			];
	}
}
#undef LOCTEXT_NAMESPACE // TedsPickerContextUtil
