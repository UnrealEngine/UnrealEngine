// Copyright Epic Games, Inc. All Rights Reserved.

#include "SPlaceholderFixupTool.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "HierarchyViewerIntefaces.h"
#include "InstanceDataObjectFixupDataStorageFactory.h"
#include "QueryStack/HierarchyAncestorsNode.h"
#include "TedsQueryNode.h"
#include "TedsRowQueryResultsNode.h"
#include "Widgets/STedsHierarchyViewer.h"

#define LOCTEXT_NAMESPACE "SPlaceholderFixupTool"

void SPlaceholderFixupTool::Construct(const FArguments& InArgs, const TSharedRef<SDockTab>& InOwnerTab, const TSharedPtr<SWindow>& InOwnerWindow)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		const FHierarchyHandle HierarchyHandle = Storage->FindHierarchyByName(UInstanceDataObjectFixupDataStorageFactory::PlaceholderFixupHierarchyName);

		if (Storage->IsValidHierarchyHandle(HierarchyHandle))
		{
			FQueryDescription QueryDesc = Select()
				.Where()
					.All<FTypedElementPropertyBagPlaceholderTag>()
				.Compile();

			PlaceholderQueryNode = MakeShared<QueryStack::FQueryNode>(*Storage, MoveTemp(QueryDesc));
			
			PlaceholderRowsNode = MakeShared<QueryStack::FRowQueryResultsNode>(
				*Storage, PlaceholderQueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);
			
			HierarchyData = MakeShared<FHierarchyViewerData>(*Storage, HierarchyHandle);

			HierarchyAncestorsNode = MakeShared<QueryStack::FHierarchyAncestorsNode>(
				*Storage, HierarchyData, PlaceholderRowsNode);

			HierarchyViewer = SNew(SHierarchyViewer, HierarchyData)
				.TableViewerIdentifier(TEXT("PlaceholderFixupHierarchy"))
				.AllNodeProvider(HierarchyAncestorsNode)
				.EmptyRowsMessage(LOCTEXT("PlaceholderFixupEmptyRows", "No placeholders in the loaded assets."))
				.CellWidgetPurpose(IUiProvider::FPurposeInfo("PlaceholderFixup", "Cell", NAME_None).GeneratePurposeID())
				.HeaderWidgetPurpose(IUiProvider::FPurposeInfo("PlaceholderFixup", "Header", NAME_None).GeneratePurposeID())
				.Columns({
					FTypedElementLabelColumn::StaticStruct(),
					FTypedElementUObjectColumn::StaticStruct()
				})
				.PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
				.ExpandNewRows(false);

			ChildSlot
			[
				HierarchyViewer.ToSharedRef()
			];
		}
	}
}

#undef LOCTEXT_NAMESPACE
