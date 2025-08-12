// Copyright Epic Games, Inc. All Rights Reserved.

#include "SActorComponentTreeWidget.h"

#include "TedsHierarchyNode.h"
#include "TedsQueryNode.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Widgets/STedsHierarchyViewer.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ActorComponentTree"

SActorComponentTreeWidget::~SActorComponentTreeWidget() = default;

void SActorComponentTreeWidget::Construct(
	const FArguments& InArgs,
	UE::Editor::DataStorage::FHierarchyHandle InHierarchyHandle,
	TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode>& InTopLevelRowProvider)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	TopLevelRowProvider = InTopLevelRowProvider;
	HierarchyHandle = InHierarchyHandle;

	ICoreProvider* DataStorageInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	
	TFunction<RowHandle(const void*, const UScriptStruct*)> GetParentRowFromColumnPredicate = DataStorageInterface->CreateParentExtractionFunction(HierarchyHandle);
	
	const UScriptStruct* HierarchyStruct = DataStorageInterface->GetHierarchyDataColumnType(HierarchyHandle);

	TSharedRef<QueryStack::IRowNode> HierarchyRowNode = MakeShared<FHierarchyRowNode>(
		*DataStorageInterface,
		HierarchyHandle,
		TopLevelRowProvider,
		FHierarchyRowNode::ESyncFlags::IncrementWhenDifferent);
	
	TSharedPtr<QueryStack::IRowNode> HierarchyRowNodePtr = HierarchyRowNode.ToSharedPtr();

	TSharedPtr<FHierarchyViewerLegacyData> HierarchyData = MakeShared<FHierarchyViewerLegacyData>(HierarchyStruct, MoveTemp(GetParentRowFromColumnPredicate));
	
	TSharedRef<SHierarchyViewer> HierarchyViewer =
		SNew(SHierarchyViewer,
			MoveTemp(HierarchyData))
			.AllNodeProvider(HierarchyRowNode)
			.TopLevelNodeProvider(TopLevelRowProvider)
			.EmptyRowsMessage(LOCTEXT("EmptyRowsMessage", "The provided query has no results."))
			.CellWidgetPurpose(IUiProvider::FPurposeInfo("General", "RowLabel", NAME_None).GeneratePurposeID())
			.Columns({FTypedElementLabelColumn::StaticStruct()});

	ChildSlot
	[
		HierarchyViewer
	];
}

bool SActorComponentTreeWidget::TickProvider(float)
{
	TopLevelRowProvider->Update();
	return true; // Keep ticking
}

#undef LOCTEXT_NAMESPACE

