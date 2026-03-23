// Copyright Epic Games, Inc. All Rights Reserved.

#include "SObjectTableTreeView.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetData.h"
#include "DesktopPlatformModule.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/ConfigCacheIni.h"
#include "SlateOptMacros.h"
#include "Styling/StarshipCoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSegmentedControl.h"

// TraceServices
#include "Common/ProviderLock.h"
#include "TraceServices/Model/ObjectProvider.h"

// TraceInsightsCore
#include "InsightsCore/Common/Stopwatch.h"
#include "InsightsCore/Table/ViewModels/Table.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/InsightsStyle.h"
#include "Insights/ObjectProfiler/ObjectProfilerManager.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectGroupingByOuter.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectNode.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectTable.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectTableViewPresets.h"
#include "Insights/ObjectProfiler/Widgets/SObjectDetailsView.h"

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler::SObjectTableTreeView"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

SObjectTableTreeView::SObjectTableTreeView()
{
	bRunInAsyncMode = true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SObjectTableTreeView::~SObjectTableTreeView()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::Construct(const FArguments& InArgs, TWeakPtr<SObjectDetailsView> InDetailsView)
{
	DetailsView = InDetailsView;

	TSharedRef<FObjectTable> TablePtr = MakeShared<FObjectTable>();
	TablePtr->Reset();
	TablePtr->SetDisplayName(LOCTEXT("ObjectsTableName", "Objects"));

	ConstructWidget(TablePtr);

	// Apply the default preset.
	check(GetAvailableViewPresets() != nullptr);
	check(GetAvailableViewPresets()->Num() > 0);
	ApplyViewPreset(*(*GetAvailableViewPresets())[0]);

	UpdateSelectionStatsText();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::ConstructHeaderArea(TSharedRef<SVerticalBox> InHostBox)
{
	TSharedPtr<SWidget> FilterToolbarWidget = ConstructFilterToolbar();
	if (FilterToolbarWidget.IsValid())
	{
		InHostBox->AddSlot()
			.AutoHeight()
			.Padding(4.0f, 2.0f, 4.0f, 2.0f)
			[
				FilterToolbarWidget.ToSharedRef()
			];
	}

	TSharedPtr<SWidget> HierarchyBreadcrumbTrailWidget = ConstructHierarchyBreadcrumbTrail();
	if (HierarchyBreadcrumbTrailWidget.IsValid())
	{
		InHostBox->AddSlot()
			.AutoHeight()
			.Padding(4.0f, 2.0f, 4.0f, -2.0f)
			[
				HierarchyBreadcrumbTrailWidget.ToSharedRef()
			];
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::ConstructFooterArea(TSharedRef<SVerticalBox> InHostBox)
{
	TSharedPtr<SWidget> FooterWidget = ConstructFooter();
	if (FooterWidget.IsValid())
	{
		InHostBox->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 6.0f, 0.0f, 0.0f)
			[
				FooterWidget.ToSharedRef()
			];
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedPtr<SWidget> SObjectTableTreeView::ConstructFilterToolbar()
{
	TSharedRef<SHorizontalBox> FilterLine = SNew(SHorizontalBox)

	+ SHorizontalBox::Slot()
	.FillWidth(1.0f)
	.VAlign(VAlign_Center)
	[
		ConstructSearchBox()
	]

	+ SHorizontalBox::Slot()
	.AutoWidth()
	.Padding(2.0f, 0.0f, 0.0f, 0.0f)
	.VAlign(VAlign_Center)
	[
		ConstructFilterConfiguratorButton()
	];

	ConstructViewPreset(FilterLine, 140.0f);

	return FilterLine;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedPtr<SWidget> SObjectTableTreeView::ConstructToolbar()
{
	return nullptr;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedPtr<SWidget> SObjectTableTreeView::ConstructFooter()
{
	return
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SObjectTableTreeView::GetNumSelectedObjectsText)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SObjectTableTreeView::GetSelectedObjectsText)
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(" (StructSize: ")))
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
			.Visibility_Lambda([this]() { return !NumSelectedObjectsText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SObjectTableTreeView::GetSelectionStructSizeText)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(", SystemMemSize: ")))
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
			.Visibility_Lambda([this]() { return !NumSelectedObjectsText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SObjectTableTreeView::GetSelectionSystemMemSizeText)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(", VideoMemSize: ")))
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
			.Visibility_Lambda([this]() { return !NumSelectedObjectsText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(this, &SObjectTableTreeView::GetSelectionVideoMemSizeText)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 2.0f, 0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(TEXT(")")))
			.ColorAndOpacity(FSlateColor(EStyleColor::White25))
			.Visibility_Lambda([this]() { return !NumSelectedObjectsText.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f);
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::FindMatchedAsset(const TArray<FTableTreeNodePtr>& SelectedNodes, FAssetData& OutAsset) const
{
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::Get().LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));

	for (const FTableTreeNodePtr& SelectedNode : SelectedNodes)
	{
		if (SelectedNode->Is<FObjectNode>())
		{
			const FObjectNode& ObjectNode = SelectedNode->As<FObjectNode>();

			FString Path;
			auto Package = ObjectNode.GetPackage();
			if (Package)
			{
				Path = Package->GetObjectName();
			}
			else
			{
				Path = ObjectNode.GetObjectName();
			}

			auto Outer = ObjectNode.GetOuter();
			bool Result = false;
			do
			{
				OutAsset = AssetRegistryModule.Get().GetAssetByObjectPath(Path, false, false);
				if (OutAsset.IsValid())
				{
					return;
				}
				if (Outer.IsValid())
				{
					auto PackageOuter = Outer->GetPackage();
					if (PackageOuter)
					{
						Path = PackageOuter->GetObjectPath();
					}
					else
					{
						Path = Outer->GetObjectName();
					}
					Outer = Outer->GetOuter();
				}
				else
				{
					break;
				}
			} while (!OutAsset.IsValid());
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::UpdateSelectionStatsText()
{
	TArray<FTableTreeNodePtr> SelectedNodes;
	const int32 NumSelectedNodes = TreeView->GetSelectedItems(SelectedNodes);

	if (NumSelectedNodes > 0)
	{
		int64 TotalCount = 0;
		int64 TotalStructSize = 0;
		int64 TotalSystemMemSize = 0;
		int64 TotalVideoMemSize = 0;
		for (const FTableTreeNodePtr& SelectedNode : SelectedNodes)
		{
			if (SelectedNode->Is<FObjectNode>())
			{
				const FObjectNode& ObjectNode = SelectedNode->As<FObjectNode>();
				++TotalCount;
				TotalStructSize += ObjectNode.GetStructureSize();
				TotalSystemMemSize += ObjectNode.GetSystemMemorySize();
				TotalVideoMemSize += ObjectNode.GetVideoMemorySize();
			}
		}

		FNumberFormattingOptions FormattingOptionsMem;
		FormattingOptionsMem.MaximumFractionalDigits = 2;

		NumSelectedObjectsText = FText::AsNumber(TotalCount);
		SelectedObjectsText = FText::Format(LOCTEXT("SelectionStatsFmt", "selected {0}|plural(one=object,other=objects)"), FText::AsNumber(TotalCount));
		SelectionStructSizeText = TotalStructSize == 0 ? FText::FromString(TEXT("0")) : FText::AsMemory(TotalStructSize, &FormattingOptionsMem);
		SelectionSystemMemSizeText = TotalSystemMemSize == 0 ? FText::FromString(TEXT("0")) : FText::AsMemory(TotalSystemMemSize, &FormattingOptionsMem);
		SelectionVideoMemSizeText = TotalVideoMemSize == 0 ? FText::FromString(TEXT("0")) : FText::AsMemory(TotalVideoMemSize, &FormattingOptionsMem);
	}
	else
	{
		NumSelectedObjectsText = FText::GetEmpty();
		SelectedObjectsText = LOCTEXT("NoSelectionStats", "No object selected");
		SelectionStructSizeText = FText::GetEmpty();
		SelectionSystemMemSizeText = FText::GetEmpty();
		SelectionVideoMemSizeText = FText::GetEmpty();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::TreeView_OnSelectionChanged(FTableTreeNodePtr SelectedItem, ESelectInfo::Type SelectInfo)
{
	UpdateSelectionStatsText();

	TArray<FTableTreeNodePtr> SelectedNodes;
	TreeView->GetSelectedItems(SelectedNodes);

	FAssetData Asset;
	FindMatchedAsset(SelectedNodes, Asset);

	TSharedPtr<SObjectDetailsView> DetailsViewShared = DetailsView.Pin();
	if (DetailsViewShared)
	{
		DetailsViewShared->SetMatchedAssets(Asset);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::TreeView_OnMouseButtonDoubleClick(FTableTreeNodePtr NodePtr)
{
	if (NodePtr->IsGroup())
	{
		const bool bIsGroupExpanded = TreeView->IsItemExpanded(NodePtr);
		TreeView->SetItemExpansion(NodePtr, !bIsGroupExpanded);
	}
	else if (NodePtr->Is<FObjectNode>())
	{
		FObjectNode& ObjectNode = NodePtr->As<FObjectNode>();
		//...
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// Grouping
////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::InternalCreateGroupings()
{
	STableTreeView::InternalCreateGroupings();

	AvailableGroupings.RemoveAll(
		[](TSharedPtr<FTreeNodeGrouping>& Grouping)
		{
			if (Grouping->Is<FTreeNodeGroupingByUniqueValue>())
			{
				const FName ColumnId = Grouping->As<FTreeNodeGroupingByUniqueValue>().GetColumnId();
				return (ColumnId == FObjectTableColumns::ObjectIdColumnId);
			}
			return false;
		});

	int32 Index = 1; // after the Flat ("All") grouping

	AvailableGroupings.Insert(MakeShared<FObjectGroupingByOuter>(), Index++);
	//AvailableGroupings.Insert(MakeShared<FUObjectByClassNodeGrouping>(SharedThis(this)), Index++);
	//AvailableGroupings.Insert(MakeShared<FUObjectByPackageNodeGrouping>(SharedThis(this)), Index++);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::InitAvailableViewPresets()
{
	AvailableViewPresets.Add(FObjectTableViewPresets::CreateAssetViewPreset(*this));
	AvailableViewPresets.Add(FObjectTableViewPresets::CreateObjectViewPreset(*this));
	AvailableViewPresets.Add(FObjectTableViewPresets::CreateClassViewPreset(*this));
	AvailableViewPresets.Add(FObjectTableViewPresets::CreateOuterViewPreset(*this));
	AvailableViewPresets.Add(FObjectTableViewPresets::CreatePackageViewPreset(*this));

	SelectedViewPreset = AvailableViewPresets[0];
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::Reset()
{
	STableTreeView::Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	STableTreeView::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// We need to check if the list of UObject snapshots has changed.
	// But, ensure we do not check too often.
	static uint64 NextTimestamp = 0;
	uint64 Time = FPlatformTime::Cycles64();
	if (Time > NextTimestamp && !bIsUpdateRunning)
	{
		RebuildTree(false);

		const int32 NumTags = GetTableRowNodes().Num();
		// 1000 objects --> check each 200ms
		// 10000 objects --> check each 1.1s
		// 100000 objects --> check each 10.1s
		const double WaitTimeSec = 0.1 + (double)NumTags / 10000.0;
		const uint64 WaitTime = static_cast<uint64>(WaitTimeSec / FPlatformTime::GetSecondsPerCycle64());
		NextTimestamp = Time + WaitTime;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::RebuildTree(bool bResync)
{
	FStopwatch Stopwatch;
	Stopwatch.Start();

	FStopwatch SyncStopwatch;
	SyncStopwatch.Start();

	bool bListHasChanged = false;

	if (bResync)
	{
		ObjectNodes.Empty();
		Classes.Empty();
		Packages.Empty();
		TableRowNodes.Empty();
		bListHasChanged = true;
	}

	if (bResync || PendingSnapshotId != CurrentSnapshotId)
	{
		if (Session.IsValid())
		{
			const TraceServices::IObjectProvider* ObjectProvider = TraceServices::ReadObjectProvider(*Session.Get());
			if (ObjectProvider)
			{
				TraceServices::FProviderReadScopeLock ProviderReadScope(*ObjectProvider);

				const TraceServices::IObjectSnapshot* Snapshot = ObjectProvider->GetSnapshot(PendingSnapshotId);
				if (Snapshot)
				{
					ObjectNodes.Empty();
					Classes.Empty();
					Packages.Empty();
					TableRowNodes.Empty();
					bListHasChanged = true;

					CurrentSnapshotId = PendingSnapshotId;

					const uint32 ObjectCount = Snapshot->GetNumObjects();
					ObjectNodes.AddDefaulted(ObjectCount); // index == object id

					uint32 ValidObjectCount = 0;
					uint32 PackageCount = 0;
					uint32 FunctionCount = 0;
					uint32 ClassCount = 0;
					uint32 StructCount = 0;
					uint32 FieldCount = 0;

					TSharedPtr<FObjectTable> ObjectTable = StaticCastSharedPtr<FObjectTable>(GetTable());
					for (uint32 ObjectId = 0; ObjectId < ObjectCount; ++ObjectId)
					{
						const TraceServices::FObjectInfo* Object = Snapshot->GetObject(ObjectId);
						if (Object && Object->Id == ObjectId)
						{
							TSharedPtr<FObjectNode> ObjectNode;
							if (EnumHasAnyFlags(Object->FlagsEx, TraceServices::EObjectInfoFlags::IsPackage))
							{
								auto PackageNode = MakeShared<FPackageObjectNode>(ObjectTable, *Object);
								Packages.Add(PackageNode);
								ObjectNode = PackageNode;
								++PackageCount;
							}
							else if (EnumHasAnyFlags(Object->FlagsEx, TraceServices::EObjectInfoFlags::IsFunction))
							{
								auto FunctionNode = MakeShared<FFunctionObjectNode>(ObjectTable, *Object);
								ObjectNode = FunctionNode;
								++FunctionCount;
							}
							else if (EnumHasAnyFlags(Object->FlagsEx, TraceServices::EObjectInfoFlags::IsClass))
							{
								auto ClassNode = MakeShared<FClassObjectNode>(ObjectTable, *Object);
								Classes.Add(ClassNode);
								ObjectNode = ClassNode;
								++ClassCount;
							}
							else if (EnumHasAnyFlags(Object->FlagsEx, TraceServices::EObjectInfoFlags::IsStruct))
							{
								auto StructNode = MakeShared<FStructObjectNode>(ObjectTable, *Object);
								ObjectNode = StructNode;
								++StructCount;
							}
							else if (EnumHasAnyFlags(Object->FlagsEx, TraceServices::EObjectInfoFlags::IsField))
							{
								auto FieldNode = MakeShared<FFieldObjectNode>(ObjectTable, *Object);
								ObjectNode = FieldNode;
								++FieldCount;
							}
							else
							{
								ObjectNode = MakeShared<FObjectNode>(ObjectTable, *Object);
							}
							ObjectNodes[ObjectId] = ObjectNode;
							++ValidObjectCount;
						}
					}

					UE_LOGF(LogObjectProfiler, Log, "[Obj] Created nodes for %u objects (%u packages, %u functions, %u classes, %u structs, %u fields)",
						ValidObjectCount, PackageCount, FunctionCount, ClassCount, StructCount, FieldCount);

					TableRowNodes.Reserve(ValidObjectCount);

					for (TSharedPtr<FObjectNode>& NodePtr : ObjectNodes)
					{
						if (NodePtr.IsValid())
						{
							// Resolve pointers to class and outer objects.
							NodePtr->SetClass(GetObjectNode(NodePtr->GetClassId()));
							NodePtr->SetOuter(GetObjectNode(NodePtr->GetOuterId()));
							TableRowNodes.Add(NodePtr);
						}
					}
				}

			}
		}
	}

	SyncStopwatch.Stop();

	if (bListHasChanged)
	{
		// Save selection.
		TArray<FTableTreeNodePtr> SelectedItems;
		TreeView->GetSelectedItems(SelectedItems);

		UpdateTree();

		TreeView->RebuildList();

		// Restore selection.
		if (SelectedItems.Num() > 0)
		{
			TreeView->ClearSelection();
			for (FTableTreeNodePtr& NodePtr : SelectedItems)
			{
				if (!NodePtr->Is<FObjectNode>())
				{
					NodePtr.Reset();
					continue;
				}
				NodePtr = GetObjectNode(NodePtr->As<FObjectNode>().GetObjectId());
			}
			SelectedItems.RemoveAll([](const FTableTreeNodePtr& NodePtr) { return !NodePtr.IsValid(); });
			if (SelectedItems.Num() > 0)
			{
				TreeView->SetItemSelection(SelectedItems, true);
				TreeView->RequestScrollIntoView(SelectedItems.Last());
			}
		}
	}

	Stopwatch.Stop();
	const double TotalTime = Stopwatch.GetAccumulatedTime();
	if (TotalTime > 0.01)
	{
		const double SyncTime = SyncStopwatch.GetAccumulatedTime();
		UE_LOGF(LogObjectProfiler, Log, "[Obj] Tree view rebuilt in %.4fs (sync: %.4fs + update: %.4fs) --> %d objects",
			TotalTime, SyncTime, TotalTime - SyncTime, TableRowNodes.Num());
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::ExtendMenu(TSharedRef<FExtender> Extender)
{
	Extender->AddMenuExtension("Misc", EExtensionHook::Before, nullptr, FMenuExtensionDelegate::CreateSP(this, &SObjectTableTreeView::ExtendMenuBeforeMisc));
	Extender->AddMenuExtension("Misc", EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateSP(this, &SObjectTableTreeView::ExtendMenuAfterMisc));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::ExtendMenuBeforeMisc(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.BeginSection("UObject1", LOCTEXT("ContextMenu_Section_UObject1", "UObject 1"));
	{
	}
	MenuBuilder.EndSection();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::ExtendMenuAfterMisc(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.BeginSection("UObject2", LOCTEXT("ContextMenu_Section_UObject2", "UObject 2"));
	{
	}
	MenuBuilder.EndSection();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SObjectTableTreeView::HasCustomNodeFilter() const
{
	return bHideObjectsWithZeroStructureSize
		|| bHideObjectsWithZeroEstimatedMemory
		|| bHideObjectsWithLowInclusiveEstimatedMemory
		|| bHideObjectsWithLowEstimatedMemory
		|| bHideObjectsWithLowImpact;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SObjectTableTreeView::FilterNodeCustom(const FTableTreeNode& InNode) const
{
	if (InNode.Is<FObjectNode>())
	{
		const FObjectNode& ObjectNode = InNode.As<FObjectNode>();
		if (bHideObjectsWithZeroStructureSize)
		{
			if (ObjectNode.GetStructureSize() == 0)
			{
				return false;
			}
		}
		if (bHideObjectsWithZeroEstimatedMemory)
		{
			if (ObjectNode.GetEstimatedMemorySize() == 0)
			{
				return false;
			}
		}
		if (bHideObjectsWithLowInclusiveEstimatedMemory)
		{
			const int64 EstimatedMemSize = ObjectNode.GetInclusiveEstimatedMemorySize();
			if (EstimatedMemSize < 1024 * 1024)
			{
				return false;
			}
		}
		if (bHideObjectsWithLowEstimatedMemory)
		{
			const int64 EstimatedMemSize = ObjectNode.GetEstimatedMemorySize();
			if (EstimatedMemSize < 1024 * 1024)
			{
				return false;
			}
		}
		if (bHideObjectsWithLowImpact)
		{
			const double EstimatedImpact = ObjectNode.GetEstimatedMemoryImpact();
			if (EstimatedImpact < 0.01)
			{
				return false;
			}
		}
	}
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FObjectNode> SObjectTableTreeView::GetObjectNode(uint32 ObjectId)
{
	return (ObjectId < uint32(ObjectNodes.Num())) ? ObjectNodes[ObjectId] :  nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectTableTreeView::SelectObjectNode(uint32 ObjectId)
{
	TSharedPtr<FObjectNode> NodePtr = GetObjectNode(ObjectId);
	if (NodePtr)
	{
		TreeView->SetSelection(NodePtr);
		TreeView->RequestScrollIntoView(NodePtr);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
