// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectGroupingByClassCategory.h"

#include "Containers/BitArray.h"
#include "Containers/Ticker.h"
#include "Internationalization/Internationalization.h"
#include "Misc/ScopeLock.h"
#include "Styling/StyleColors.h"

// TraceInsightsCore
#include "InsightsCore/Common/AsyncOperationProgress.h"

// TraceInsights
#include "Insights/ObjectProfiler/ObjectProfilerManager.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectNode.h"
#include "Insights/ObjectProfiler/Widgets/SObjectTableTreeView.h"
#include "Insights/ObjectProfiler/Widgets/SObjectProfilerWindow.h"

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler::FObjectNode"

namespace UE::Insights::ObjectProfiler
{

namespace
{

// Categories below this share of the estimated memory fold into "Other".
constexpr double MinCategoryImpact = 0.03;

// Byte counts read as IEC sizes with one fractional digit.
FText AsMemorySize(uint64 NumBytes)
{
	FNumberFormattingOptions Options;
	Options.MaximumFractionalDigits = 1;
	return FText::AsMemory(NumBytes, &Options);
}

} // namespace

////////////////////////////////////////////////////////////////////////////////////////////////////
// FClassObjectGroupNode
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FClassObjectGroupNode)

////////////////////////////////////////////////////////////////////////////////////////////////////

FClassObjectGroupNode::FClassObjectGroupNode(TWeakPtr<FTable> InParentTable, const FText& InDisplayName, uint32 InClassId)
	: FCustomTableTreeNode(InParentTable, InDisplayName)
	, ClassId(InClassId)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FClassObjectGroupNode::~FClassObjectGroupNode()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FClassObjectGroupNode::UpdateEstimatedMemory(int64 TotalMemorySize, bool bUseTotalEstimatedMemory)
{
	if (bIsUpdated)
	{
		return;
	}
	bIsUpdated = true;

	SystemMemorySize = 0;
	VideoMemorySize = 0;
	Impact = 0.0;

	for (const auto& Child : GetChildren())
	{
		if (Child->Is<FObjectNode>())
		{
			FObjectNode& ObjNode = Child->As<FObjectNode>();
			if (bUseTotalEstimatedMemory)
			{
				SystemMemorySize += ObjNode.GetTotalSystemMemorySize();
				VideoMemorySize += ObjNode.GetTotalVideoMemorySize();
			}
			else
			{
				SystemMemorySize += ObjNode.GetSystemMemorySize();
				VideoMemorySize += ObjNode.GetVideoMemorySize();
			}
		}
		else if (Child->Is<FClassObjectGroupNode>())
		{
			FClassObjectGroupNode& ObjClassGroupNode = Child->As<FClassObjectGroupNode>();
			ObjClassGroupNode.UpdateEstimatedMemory(TotalMemorySize, bUseTotalEstimatedMemory);
			SystemMemorySize += ObjClassGroupNode.GetSystemMemorySize();
			VideoMemorySize += ObjClassGroupNode.GetVideoMemorySize();
		}
	}

	if (TotalMemorySize > 0)
	{
		Impact = double(SystemMemorySize + VideoMemorySize) / double(TotalMemorySize);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectGroupingByClassImpl
////////////////////////////////////////////////////////////////////////////////////////////////////

class FObjectGroupingByClassImpl final
{
	friend class FObjectGroupingByClass;

public:
	FObjectGroupingByClassImpl(FTableTreeNode& InParentGroup, TWeakPtr<FTable> InParentTable, TSharedPtr<SObjectTableTreeView> InObjectTableTreeView)
		: ParentGroup(InParentGroup)
		, ParentTable(InParentTable)
		, ObjectTableTreeView(InObjectTableTreeView)
	{
		if (ObjectTableTreeView)
		{
			AssetInfoProvider = ObjectTableTreeView->GetAssetInfoProvider();
			bUseTotalEstimatedMemory = ObjectTableTreeView->HasTotalEstimatedMemory();
		}
	}
	~FObjectGroupingByClassImpl() {}

	void AddObject(FObjectNode& ObjNode);
	FTableTreeNode& GetParentGroupNode(uint32 ClassId, TSharedPtr<FObjectNode> ClassNode);
	void UpdateEstimatedMemory();

private:
	const IAssetInfoCategory& GetCategoryFromClassNode(const FObjectNode& ClassNode);

private:
	FTableTreeNode& ParentGroup;
	TWeakPtr<FTable> ParentTable;
	TSharedPtr<SObjectTableTreeView> ObjectTableTreeView;
	TSharedPtr<IAssetInfoProvider> AssetInfoProvider;
	TMap<uint32, TSharedPtr<FClassObjectGroupNode>> AddedClasses;
	TMap<uint32, TSharedPtr<FClassObjectGroupNode>> AddedCategories;
	TSharedPtr<FClassObjectGroupNode> InvalidClassGroupNode;
	TSharedPtr<FClassObjectGroupNode> UncategorizedGroupNode;
	int64 TotalSystemMemorySize = 0;
	int64 TotalVideoMemorySize = 0;
	bool bShouldCreateCategoryGroups = false;
	bool bShouldHideObjectBaseClass = true;
	bool bUseTotalEstimatedMemory = false;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClassImpl::AddObject(FObjectNode& ObjNode)
{
	if (bUseTotalEstimatedMemory)
	{
		TotalSystemMemorySize += ObjNode.GetTotalSystemMemorySize();
		TotalVideoMemorySize += ObjNode.GetTotalVideoMemorySize();
	}
	else
	{
		TotalSystemMemorySize += ObjNode.GetSystemMemorySize();
		TotalVideoMemorySize += ObjNode.GetVideoMemorySize();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const IAssetInfoCategory& FObjectGroupingByClassImpl::GetCategoryFromClassNode(const FObjectNode& ClassNode)
{
	check(AssetInfoProvider);

	const FName ClassName(ClassNode.GetDisplayName().ToString());
	const IAssetInfoCategory* Category = &AssetInfoProvider->GetClassCategory(ClassName);

	if (Category->GetDisplayName().IsEmpty() &&
		ClassNode.Is<FClassObjectNode>() &&
		ensure(ObjectTableTreeView))
	{
		const FClassObjectNode& Class = ClassNode.As<FClassObjectNode>();
		if (Class.GetSuperId() != FObjectNode::InvalidObjectId)
		{
			TSharedPtr<FObjectNode> SuperClassNode = ObjectTableTreeView->GetObjectNode(Class.GetSuperId());
			if (SuperClassNode.IsValid())
			{
				return GetCategoryFromClassNode(*SuperClassNode);
			}
		}
	}

	return *Category;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FTableTreeNode& FObjectGroupingByClassImpl::GetParentGroupNode(uint32 ClassId, TSharedPtr<FObjectNode> ClassNode)
{
	if (TSharedPtr<FClassObjectGroupNode>* FoundClassGroupNode = AddedClasses.Find(ClassId))
	{
		return **FoundClassGroupNode;
	}

	if (!ClassNode)
	{
		if (!InvalidClassGroupNode)
		{
			const FText InvalidClassDisplayName = LOCTEXT("InvalidClassDisplayName", "<Invalid>");
			InvalidClassGroupNode = MakeShared<FClassObjectGroupNode>(ParentTable, InvalidClassDisplayName, FObjectNode::InvalidObjectId);
			InvalidClassGroupNode->SetColor(FLinearColor(0.7f, 0.7f, 0.7f, 1.0f));
			ParentGroup.AddChildAndSetParent(InvalidClassGroupNode);
			AddedClasses.Add(FObjectNode::InvalidObjectId, InvalidClassGroupNode);
		}
		if (ClassId != FObjectNode::InvalidObjectId)
		{
			AddedClasses.Add(ClassId, InvalidClassGroupNode);
		}
		return *InvalidClassGroupNode;
	}

	if (bShouldCreateCategoryGroups)
	{
		// Group by Class Category

		if (AssetInfoProvider)
		{
			auto& Category = GetCategoryFromClassNode(*ClassNode);
			if (TSharedPtr<FClassObjectGroupNode>* FoundCategoryGroupNode = AddedCategories.Find(Category.GetId()))
			{
				return **FoundCategoryGroupNode;
			}

			if (Category.GetDisplayName().IsEmpty())
			{
				if (!UncategorizedGroupNode)
				{
					const FText UncategorizedDisplayName = LOCTEXT("UncategorizedDisplayName", "<Uncategorized>");
					UncategorizedGroupNode = MakeShared<FClassObjectGroupNode>(ParentTable, UncategorizedDisplayName, FObjectNode::InvalidObjectId);
					UncategorizedGroupNode->SetColor(FLinearColor(0.7f, 0.7f, 0.7f, 1.0f));
					ParentGroup.AddChildAndSetParent(UncategorizedGroupNode);
				}
				AddedCategories.Add(Category.GetId(), UncategorizedGroupNode);
				AddedClasses.Add(ClassId, UncategorizedGroupNode);
				return *UncategorizedGroupNode;
			}

			TSharedRef<FClassObjectGroupNode> ClassGroupNode = MakeShared<FClassObjectGroupNode>(ParentTable, Category.GetDisplayName(), ClassId);
			ClassGroupNode->SetColor(FLinearColor(1.0f, 1.0f, 1.0f, 1.0f));
			ClassGroupNode->SetIconColor(Category.GetColor());
			if (Category.GetIcon())
			{
				ClassGroupNode->SetIcon(Category.GetIcon());
			}

			ParentGroup.AddChildAndSetParent(ClassGroupNode);
			AddedCategories.Add(Category.GetId(), ClassGroupNode);
			AddedClasses.Add(ClassId, ClassGroupNode);
			return *ClassGroupNode;
		}
		else
		{
			// Just create a group for each class.
			TSharedPtr<FClassObjectGroupNode> ClassGroupNode = MakeShared<FClassObjectGroupNode>(ParentTable, ClassNode->GetDisplayName(), ClassId);
			ClassGroupNode->SetColor(FLinearColor(1.0f, 1.0f, 1.0f, 1.0f));
			ParentGroup.AddChildAndSetParent(ClassGroupNode);
			AddedClasses.Add(ClassId, ClassGroupNode);
			return *ClassGroupNode;
		}
	}
	else
	{
		// Group by Class Hierarchy

		if (bShouldHideObjectBaseClass)
		{
			// Hides the root "Object" class.
			if (FCString::Strcmp(ClassNode->GetObjectName(), TEXT("Object")) == 0)
			{
				return ParentGroup;
			}
		}

		FTableTreeNode* ParentGroupPtr = &ParentGroup;

		if (ensure(ClassNode->Is<FClassObjectNode>()))
		{
			// Create class hierarchy.
			FClassObjectNode& ClassObjectNode = ClassNode->As<FClassObjectNode>();
			if (ClassObjectNode.GetSuperId() != FObjectNode::InvalidObjectId)
			{
				if (ensure(ObjectTableTreeView))
				{
					TSharedPtr<FObjectNode> SuperClassNode = ObjectTableTreeView->GetObjectNode(ClassObjectNode.GetSuperId());
					ParentGroupPtr = &GetParentGroupNode(ClassObjectNode.GetSuperId(), SuperClassNode);
				}
			}
		}

		TSharedRef<FClassObjectGroupNode> ClassGroupNode = MakeShared<FClassObjectGroupNode>(ParentTable, ClassNode->GetDisplayName(), ClassId);
		ClassGroupNode->SetColor(FLinearColor(1.0f, 1.0f, 0.3f, 1.0f));

		if (AssetInfoProvider)
		{
			auto& Category = GetCategoryFromClassNode(*ClassNode);
			ClassGroupNode->SetIconColor(Category.GetColor());
			if (Category.GetIcon())
			{
				ClassGroupNode->SetIcon(Category.GetIcon());
			}
		}

		ParentGroupPtr->AddChildAndSetParent(ClassGroupNode);
		AddedClasses.Add(ClassId, ClassGroupNode);
		return *ClassGroupNode;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClassImpl::UpdateEstimatedMemory()
{
	// Update Estimated Memory (System + Video Memory) and Impact for each ClassGroupNode.
	const int64 TotalMemorySize = TotalSystemMemorySize + TotalVideoMemorySize;
	for (auto& KV : AddedClasses)
	{
		FClassObjectGroupNode& ClassGroupNode = *KV.Value;
		ClassGroupNode.UpdateEstimatedMemory(TotalMemorySize, bUseTotalEstimatedMemory);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectGroupingByClass
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FObjectGroupingByClass)

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingByClass::FObjectGroupingByClass(TWeakPtr<SObjectTableTreeView> InTreeView)
	: FTreeNodeGrouping(FText::GetEmpty(), FText::GetEmpty(), FText::GetEmpty(), nullptr)
	, WeakObjectTableTreeView(InTreeView)
	, FilteredSegmentColor(FStyleColors::AccentBlue.GetSpecifiedColor())
{
	SetColor(FLinearColor(1.0f, 1.0f, 0.3f, 1.0f));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingByClass::~FObjectGroupingByClass()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClass::GroupNodes(
	const TArray<FTableTreeNodePtr>& Nodes,
	FTableTreeNode& ParentGroup,
	TWeakPtr<FTable> InParentTable,
	IAsyncOperationProgress& InAsyncOperationProgress) const
{
	ParentGroup.ClearChildren();

	FObjectGroupingByClassImpl Impl(ParentGroup, InParentTable, WeakObjectTableTreeView.Pin());
	Impl.bShouldCreateCategoryGroups = IsCategoryGrouping();
	Impl.bShouldHideObjectBaseClass = bShouldHideObjectBaseClass;

	for (FTableTreeNodePtr NodePtr : Nodes)
	{
		if (InAsyncOperationProgress.ShouldCancelAsyncOp())
		{
			return;
		}

		if (!NodePtr->Is<FObjectNode>())
		{
			ParentGroup.AddChildAndSetParent(NodePtr);
			continue;
		}

		FObjectNode& ObjNode = NodePtr->As<FObjectNode>();
		if (ObjNode.GetObjectId() == FObjectNode::InvalidObjectId)
		{
			ParentGroup.AddChildAndSetParent(NodePtr);
			continue;
		}

		Impl.AddObject(ObjNode);

		FTableTreeNode& ParentGroupNode = Impl.GetParentGroupNode(ObjNode.GetClassId(), ObjNode.GetClass());
		ParentGroupNode.AddChildAndSetParent(NodePtr);
	}

	Impl.UpdateEstimatedMemory();

	// One copy for this call: the game thread may change the filter while this runs on a task thread.
	const TArray<FString> CategoryFilterCopy = GetCategoryFilter();

	// The bar follows the top-level breakdown only: the parent is the Root, or the single group under it (the flat
	// grouping's "All"). Deeper in a custom hierarchy this runs once per parent group, so only the filter applies there.
	const FBaseTreeNodePtr GrandParentGroup = ParentGroup.GetParent();
	const bool bIsTopLevelGroup = !GrandParentGroup.IsValid() || (!GrandParentGroup->GetParent().IsValid() && GrandParentGroup->GetChildrenCount() == 1);
	if (bTryUpdateSegmentedBarGraph && bIsTopLevelGroup)
	{
		const uint32 SnapshotId = Impl.ObjectTableTreeView ? Impl.ObjectTableTreeView->GetCurrentSnapshotId() : uint32(-1);
		UpdateSegmentedBarGraph(ParentGroup, CategoryFilterCopy, SnapshotId, InAsyncOperationProgress);
	}
	// After the bar is built, so it still shows the categories the filter folds away.
	FilterCategoryGroups(ParentGroup, InParentTable, CategoryFilterCopy);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClass::SetCategoryFilter(TArray<FString> InCategoryFilter)
{
	FScopeLock Lock(&CategoryFilterLock);
	CategoryFilter = MoveTemp(InCategoryFilter);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TArray<FString> FObjectGroupingByClass::GetCategoryFilter() const
{
	FScopeLock Lock(&CategoryFilterLock);
	return CategoryFilter;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClass::UpdateSegmentedBarGraph(const FTableTreeNode& ParentGroup, const TArray<FString>& InCategoryFilter, uint32 InSnapshotId, IAsyncOperationProgress& InAsyncOperationProgress) const
{
	TSharedPtr<FObjectProfilerManager> ObjectProfilerManager = FObjectProfilerManager::Get();
	if (!ObjectProfilerManager)
	{
		return;
	}

	TSharedPtr<SObjectProfilerWindow> Window = ObjectProfilerManager->GetProfilerWindow();
	if (!Window)
	{
		return;
	}

	bool bAnySegmentSelected = false;
	const auto HighlightSelection = [&InCategoryFilter, &bAnySegmentSelected](FObjClassBarGraphSegment& Segment)
	{
		const bool bSelected = Segment.Categories.ContainsByPredicate([&InCategoryFilter](const FString& Category)
		{
			return InCategoryFilter.Contains(Category);
		});
		if (!InCategoryFilter.IsEmpty() && !bSelected)
		{
			Segment.Color.A = 0.35f;
			Segment.TextColor.A = 0.35f;
		}
		Segment.BorderColor = bSelected ? FLinearColor::White : FLinearColor::Transparent;
		bAnySegmentSelected |= bSelected;
	};

	const auto MakeSegment = [](const FText& InText, const FText& InToolTipText, double InImpact, const FLinearColor& InColor, TArray<FString>&& InCategories)
	{
		TSharedRef<FObjClassBarGraphSegment> Segment = MakeShared<FObjClassBarGraphSegment>();
		Segment->Size = InImpact;
		Segment->Text = InText;
		Segment->ToolTipText = InToolTipText;
		Segment->Color = InColor;
		Segment->TextColor = (InColor.GetLuminance() < 0.4f) ? FLinearColor::White : FLinearColor::Black;
		Segment->Categories = MoveTemp(InCategories);
		return Segment;
	};

	const auto CategoryToolTip = [](const FText& Name, int64 MemorySize, double Impact)
	{
		return FText::Format(LOCTEXT("SegmentToolTipFmt", "{0}: {1} ({2} of estimated memory)"),
			Name,
			AsMemorySize(static_cast<uint64>(MemorySize)),
			FText::AsPercent(Impact));
	};

	// Filtered categories too small for their own segment would only highlight "Other". When they are a strict subset
	// of it, they get a segment of their own instead, so the bar shows what the table shows.
	int32 NumSmallCategories = 0;
	int32 NumFilteredSmallCategories = 0;
	for (const auto& Child : ParentGroup.GetChildren())
	{
		if (Child->Is<FClassObjectGroupNode>())
		{
			const FClassObjectGroupNode& ObjClassGroupNode = Child->As<FClassObjectGroupNode>();
			if (ObjClassGroupNode.GetEstimatedMemorySize() > 0 && ObjClassGroupNode.GetEstimatedMemoryImpact() < MinCategoryImpact)
			{
				++NumSmallCategories;
				NumFilteredSmallCategories += InCategoryFilter.Contains(ObjClassGroupNode.GetDisplayName().ToString()) ? 1 : 0;
			}
		}
	}
	const bool bSplitFilter = NumFilteredSmallCategories > 0 && NumFilteredSmallCategories < NumSmallCategories;

	// Built here and published on the game thread, which reads the segments to paint and to handle clicks.
	TArray<TSharedPtr<IBarGraphSegment>> Segments;

	TArray<FString> OtherCategories;
	int64 OtherMemorySize = 0;
	double OtherImpact = 0.0;
	TArray<FString> SplitCategories;
	int64 SplitMemorySize = 0;
	double SplitImpact = 0.0;
	FText SplitText;
	FLinearColor SplitColor = FLinearColor::Transparent;
	for (const auto& Child : ParentGroup.GetChildren())
	{
		if (Child->Is<FClassObjectGroupNode>())
		{
			const FClassObjectGroupNode& ObjClassGroupNode = Child->As<FClassObjectGroupNode>();
			const int64 MemorySize = ObjClassGroupNode.GetEstimatedMemorySize();
			const double Impact = ObjClassGroupNode.GetEstimatedMemoryImpact();
			const FString Category = ObjClassGroupNode.GetDisplayName().ToString();
			if (Impact >= MinCategoryImpact)
			{
				TSharedRef<FObjClassBarGraphSegment> Segment = MakeSegment(ObjClassGroupNode.GetDisplayName(),
					CategoryToolTip(ObjClassGroupNode.GetDisplayName(), MemorySize, Impact), Impact, ObjClassGroupNode.GetIconColor(), { Category });
				HighlightSelection(*Segment);
				Segments.Add(Segment);
			}
			else if (MemorySize > 0)
			{
				if (bSplitFilter && InCategoryFilter.Contains(Category))
				{
					SplitCategories.Add(Category);
					SplitMemorySize += MemorySize;
					SplitImpact += Impact;
					SplitText = ObjClassGroupNode.GetDisplayName();
					SplitColor = ObjClassGroupNode.GetIconColor();
				}
				else
				{
					OtherCategories.Add(Category);
					OtherMemorySize += MemorySize;
					OtherImpact += Impact;
				}
			}
		}
	}

	Segments.Sort([](const TSharedPtr<IBarGraphSegment>& A, const TSharedPtr<IBarGraphSegment>& B) { return A->GetSize() > B->GetSize(); });

	if (!SplitCategories.IsEmpty())
	{
		if (SplitCategories.Num() > 1)
		{
			SplitText = LOCTEXT("FilteredSegment", "Filtered");
			SplitColor = FilteredSegmentColor;
		}
		TSharedRef<FObjClassBarGraphSegment> Segment = MakeSegment(SplitText, CategoryToolTip(SplitText, SplitMemorySize, SplitImpact), SplitImpact, SplitColor, MoveTemp(SplitCategories));
		HighlightSelection(*Segment);
		Segments.Add(Segment);
	}

	if (OtherMemorySize > 0)
	{
		const FText ToolTipText = FText::Format(LOCTEXT("OtherSegmentToolTipFmt", "Other: {0} (categories below {1} of estimated memory)"),
			AsMemorySize(static_cast<uint64>(OtherMemorySize)),
			FText::AsPercent(MinCategoryImpact));
		TSharedRef<FObjClassBarGraphSegment> Segment = MakeSegment(LOCTEXT("Other", "Other"), ToolTipText, OtherImpact, FLinearColor(0.3f, 0.3f, 0.3f, 1.0f), MoveTemp(OtherCategories));
		HighlightSelection(*Segment);
		Segments.Add(Segment);
	}

	// The filter names only categories with no memory in this grouping (after another filter changed, for example),
	// so nothing on the bar is selected. Drop it, unless the user has changed it since, so the table does not stay empty.
	const bool bFilterIsStale = !InCategoryFilter.IsEmpty() && !bAnySegmentSelected;

	// A cancelled run does not publish: the grouping or the snapshot changed while it was building.
	if (InAsyncOperationProgress.ShouldCancelAsyncOp())
	{
		return;
	}

	ExecuteOnGameThread(TEXT("RefreshSegmentedBarGraph"), [WeakWindow = TWeakPtr<SObjectProfilerWindow>(Window), Segments = MoveTemp(Segments), InCategoryFilter, bFilterIsStale, InSnapshotId]() mutable
	{
		TSharedPtr<SObjectProfilerWindow> PinnedWindow = WeakWindow.Pin();
		if (!PinnedWindow)
		{
			return;
		}

		// Built for a snapshot the table no longer shows: the run for the new snapshot publishes its own bar.
		TSharedPtr<SObjectTableTreeView> ObjectTableTreeView = PinnedWindow->GetObjectTableTreeView();
		if (!ObjectTableTreeView || ObjectTableTreeView->GetCurrentSnapshotId() != InSnapshotId)
		{
			return;
		}

		PinnedWindow->SetSegments(MoveTemp(Segments));

		if (bFilterIsStale && ObjectTableTreeView->GetCategoryFilter() == InCategoryFilter)
		{
			ObjectTableTreeView->SetCategoryFilter(TArray<FString>());
		}
	});
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClass::FilterCategoryGroups(FTableTreeNode& ParentGroup, TWeakPtr<FTable> InParentTable, const TArray<FString>& InCategoryFilter) const
{
	if (InCategoryFilter.IsEmpty())
	{
		return;
	}

	// The filtered-out categories fold into one group instead of being dropped, so the parent's totals, and the Impact
	// column computed against them, stay those of the whole table. Rows placed directly under the parent group
	// (objects without a valid id) belong to no category and go there too.
	TSharedPtr<FClassObjectGroupNode> OtherGroupNode;
	TArray<FBaseTreeNodePtr> Children;
	for (const FBaseTreeNodePtr& Child : ParentGroup.GetChildren())
	{
		if (Child->Is<FClassObjectGroupNode>() && InCategoryFilter.Contains(Child->GetDisplayName().ToString()))
		{
			Children.Add(Child);
			continue;
		}

		if (!OtherGroupNode)
		{
			OtherGroupNode = MakeShared<FClassObjectGroupNode>(InParentTable, LOCTEXT("OtherCategoriesGroupName", "Other Categories"), FObjectNode::InvalidObjectId);
			OtherGroupNode->SetColor(FLinearColor(0.7f, 0.7f, 0.7f, 1.0f));
			OtherGroupNode->SetIconColor(FLinearColor(0.3f, 0.3f, 0.3f, 1.0f));
		}
		if (Child->IsGroup())
		{
			for (const FBaseTreeNodePtr& GrandChild : Child->GetChildren())
			{
				OtherGroupNode->AddChildAndSetParent(GrandChild);
			}
		}
		else
		{
			OtherGroupNode->AddChildAndSetParent(Child);
		}
	}

	if (OtherGroupNode)
	{
		Children.Add(OtherGroupNode);
	}
	ParentGroup.SwapChildren(Children);
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectGroupingByClassCategory
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FObjectGroupingByClassCategory)

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingByClassCategory::FObjectGroupingByClassCategory(TWeakPtr<SObjectTableTreeView> InTreeView)
	: FObjectGroupingByClass(InTreeView)
{
	ShortName = LOCTEXT("Grouping_ByClassCategory_ShortName", "Class Category");
	TitleName = LOCTEXT("Grouping_ByClassCategory_TitleName", "By Class Category");
	Description = LOCTEXT("Grouping_ByClassCategory_Desc", "Creates a tree based on registered class categories.");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingByClassCategory::~FObjectGroupingByClassCategory()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectGroupingByClassHierarchy
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FObjectGroupingByClassHierarchy)

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingByClassHierarchy::FObjectGroupingByClassHierarchy(TWeakPtr<SObjectTableTreeView> InTreeView)
	: FObjectGroupingByClass(InTreeView)
{
	ShortName = LOCTEXT("Grouping_ByClassHierarchy_ShortName", "Class Hierarchy");
	TitleName = LOCTEXT("Grouping_ByClassHierarchy_TitleName", "By Class Hierarchy");
	Description = LOCTEXT("Grouping_ByClassHierarchy_Desc", "Creates a tree based on object's class hierarchy.");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingByClassHierarchy::~FObjectGroupingByClassHierarchy()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
