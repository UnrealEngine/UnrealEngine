// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectGroupingByClassCategory.h"

#include "Containers/BitArray.h"
#include "Containers/Ticker.h"
#include "Internationalization/Internationalization.h"

// TraceInsightsCore
#include "InsightsCore/Common/AsyncOperationProgress.h"
#include "InsightsCore/Widgets/SSegmentedBarGraph.h"

// TraceInsights
#include "Insights/ObjectProfiler/ObjectProfilerManager.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectNode.h"
#include "Insights/ObjectProfiler/Widgets/SObjectTableTreeView.h"
#include "Insights/ObjectProfiler/Widgets/SObjectProfilerWindow.h"

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler::FObjectNode"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class FObjClassBarGraphSegment : public UE::Insights::IBarGraphSegment
{
	friend class FObjectGroupingByClassCategory;

public:
	FObjClassBarGraphSegment() {}
	virtual ~FObjClassBarGraphSegment() {}

	virtual double GetSize() const { return Size; }
	virtual FText GetText() const { return Text; }
	virtual FText GetToolTipText() const { return ToolTipText; }
	virtual FLinearColor GetColor() const { return Color; }
	virtual FLinearColor GetTextColor() const { return TextColor; }

private:
	double Size;
	FText Text;
	FText ToolTipText;
	FLinearColor Color;
	FLinearColor TextColor;
};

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

void FClassObjectGroupNode::UpdateEstimatedMemory(int64 TotalMemorySize)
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
			SystemMemorySize += ObjNode.GetSystemMemorySize();
			VideoMemorySize += ObjNode.GetVideoMemorySize();
		}
		else if (Child->Is<FClassObjectGroupNode>())
		{
			FClassObjectGroupNode& ObjClassGroupNode = Child->As<FClassObjectGroupNode>();
			ObjClassGroupNode.UpdateEstimatedMemory(TotalMemorySize);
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
// FObjectGroupingByClassCategoryImpl
////////////////////////////////////////////////////////////////////////////////////////////////////

class FObjectGroupingByClassCategoryImpl final
{
	friend class FObjectGroupingByClassCategory;

public:
	FObjectGroupingByClassCategoryImpl(FTableTreeNode& InParentGroup, TWeakPtr<FTable> InParentTable, TSharedPtr<SObjectTableTreeView> InObjectTableTreeView)
		: ParentGroup(InParentGroup)
		, ParentTable(InParentTable)
		, ObjectTableTreeView(InObjectTableTreeView)
	{}
	~FObjectGroupingByClassCategoryImpl() {}

	FTableTreeNode& GetParentGroupNode(uint32 ClassId, TSharedPtr<FObjectNode> ClassNode);
	void UpdateEstimatedMemory();

private:
	FTableTreeNode& ParentGroup;
	TWeakPtr<FTable> ParentTable;
	TSharedPtr<SObjectTableTreeView> ObjectTableTreeView;
	TSharedPtr<FClassObjectGroupNode> InvalidClassGroupNode;
	TMap<uint32, TSharedPtr<FClassObjectGroupNode>> AddedClasses;
	int64 TotalSystemMemorySize = 0;
	int64 TotalVideoMemorySize = 0;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

FTableTreeNode& FObjectGroupingByClassCategoryImpl::GetParentGroupNode(uint32 ClassId, TSharedPtr<FObjectNode> ClassNode)
{
	TSharedPtr<FClassObjectGroupNode>* FoundClassGroupNode = AddedClasses.Find(ClassId);
	if (FoundClassGroupNode)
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

	// Hides the root "Object" class.
	if (FCString::Strcmp(ClassNode->GetObjectName(), TEXT("Object")) == 0)
	{
		return ParentGroup;
	}

	FTableTreeNode* ParentGroupPtr = &ParentGroup;

	if (ensure(ClassNode->Is<FClassObjectNode>()))
	{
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
	ParentGroupPtr->AddChildAndSetParent(ClassGroupNode);
	AddedClasses.Add(ClassId, ClassGroupNode);
	return *ClassGroupNode;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClassCategoryImpl::UpdateEstimatedMemory()
{
	// Update Estimated Memory (System + Video Memory) and Impact for each ClassGroupNode.
	const int64 TotalMemorySize = TotalSystemMemorySize + TotalVideoMemorySize;
	for (auto& KV : AddedClasses)
	{
		FClassObjectGroupNode& ClassGroupNode = *KV.Value;
		ClassGroupNode.UpdateEstimatedMemory(TotalMemorySize);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FObjectGroupingByClassCategory
////////////////////////////////////////////////////////////////////////////////////////////////////

INSIGHTS_IMPLEMENT_RTTI(FObjectGroupingByClassCategory)

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingByClassCategory::FObjectGroupingByClassCategory(TWeakPtr<SObjectTableTreeView> InTreeView)
	: FTreeNodeGrouping(
		LOCTEXT("Grouping_ByClassCategory_ShortName", "Class"),
		LOCTEXT("Grouping_ByClassCategory_TitleName", "By Class Hierarchy"),
		LOCTEXT("Grouping_ByClassCategory_Desc", "Creates a tree based on object's class hierarchy."),
		nullptr)
	, WeakObjectTableTreeView(InTreeView)
{
	SetColor(FLinearColor(1.0f, 1.0f, 0.3f, 1.0f));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectGroupingByClassCategory::~FObjectGroupingByClassCategory()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClassCategory::GroupNodes(
	const TArray<FTableTreeNodePtr>& Nodes,
	FTableTreeNode& ParentGroup,
	TWeakPtr<FTable> InParentTable,
	IAsyncOperationProgress& InAsyncOperationProgress) const
{
	ParentGroup.ClearChildren();

	FObjectGroupingByClassCategoryImpl Impl(ParentGroup, InParentTable, WeakObjectTableTreeView.Pin());

	for (FTableTreeNodePtr NodePtr : Nodes)
	{
		if (InAsyncOperationProgress.ShouldCancelAsyncOp())
		{
			break;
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

		Impl.TotalSystemMemorySize += ObjNode.GetSystemMemorySize();
		Impl.TotalVideoMemorySize += ObjNode.GetVideoMemorySize();

		FTableTreeNode& ParentGroupNode = Impl.GetParentGroupNode(ObjNode.GetClassId(), ObjNode.GetClass());
		ParentGroupNode.AddChildAndSetParent(NodePtr);
	}

	Impl.UpdateEstimatedMemory();

	UpdateSegmentedBarGraph(ParentGroup);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FObjectGroupingByClassCategory::UpdateSegmentedBarGraph(FTableTreeNode& ParentGroup) const
{
	if (ParentGroup.GetDisplayName().CompareTo(LOCTEXT("GroupName_All", "All")) != 0)
	{
		return;
	}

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

	TArray<TSharedPtr<IBarGraphSegment>>& Segments = Window->GetSegments();
	Segments.Reset();

	uint32 NumOtherGroups = 0;
	double TotalImpact = 0.0;
	for (const auto& Child : ParentGroup.GetChildren())
	{
		if (Child->Is<FClassObjectGroupNode>())
		{
			FClassObjectGroupNode& ObjClassGroupNode = Child->As<FClassObjectGroupNode>();
			double Impact = ObjClassGroupNode.GetEstimatedMemoryImpact();
			if (Impact >= 0.01) // >= 1%
			{
				TotalImpact += Impact;

				auto Segment = MakeShared<FObjClassBarGraphSegment>();
				Segment->Size = Impact * 100.0;
				Segment->Text = ObjClassGroupNode.GetDisplayName();
				Segment->ToolTipText = FText::Format(LOCTEXT("BarGraphSegmentToolTipFmt", "{0} ({1}) -- {2}"),
					ObjClassGroupNode.GetDisplayName(),
					FText::AsMemory(ObjClassGroupNode.GetEstimatedMemorySize()),
					FText::AsPercent(Impact));
				Segment->Color = ObjClassGroupNode.GetColor();
				const bool bIsDarkColor = (Segment->Color.GetLuminance() < 0.4f);
				Segment->TextColor = bIsDarkColor ? FLinearColor(1.0f, 1.0f, 1.0f, 1.0f) : FLinearColor(0.0f, 0.0f, 0.0f, 1.0f);

				Segments.Add(Segment);
			}
			else
			{
				++NumOtherGroups;
			}
		}
	}

	Segments.Sort([](const TSharedPtr<IBarGraphSegment>& A, const TSharedPtr<IBarGraphSegment>& B) { return A->GetSize() > B->GetSize(); });

	if (TotalImpact < 1.0)
	{
		auto Segment = MakeShared<FObjClassBarGraphSegment>();
		Segment->Size = (1.0 - TotalImpact) * 100.0;
		Segment->Text = LOCTEXT("Other", "Other");
		Segment->ToolTipText = FText::Format(LOCTEXT("OtherTootTipFmt", "Other Object Categories ({0} categories) -- {1}"),
			FText::AsNumber(NumOtherGroups),
			FText::AsPercent(1.0 - TotalImpact));
		Segment->Color = FLinearColor(0.3f, 0.3f, 0.3f, 1.0f);
		Segment->TextColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);

		Segments.Add(Segment);
	}

	TSharedPtr<SSegmentedBarGraph> SegmentedBarGraph = Window->GetSegmentedBarGraph();
	if (SegmentedBarGraph)
	{
		ExecuteOnGameThread(TEXT("RefreshSegmentedBarGraph"), [SegmentedBarGraph]() { SegmentedBarGraph->RequestGraphRefresh(); });
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
