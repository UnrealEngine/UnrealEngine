// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectNode.h"

// TraceInsights
#include "Insights/InsightsStyle.h"
#include "Insights/ObjectProfiler/ObjectProfilerManager.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectTable.h"

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler::FObjectNode"

namespace UE::Insights::ObjectProfiler
{

INSIGHTS_IMPLEMENT_RTTI(FObjectNode)

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectNode::FObjectNode(TWeakPtr<FObjectTable> InParentTable, const TraceServices::FObjectInfo& ObjectInfo)
	: FTableTreeNode(InParentTable, int32(ObjectInfo.Id))
	, ObjectId(ObjectInfo.Id)
	, ClassId(ObjectInfo.ClassId)
	, OuterId(ObjectInfo.OuterId)
	, PackageId(ObjectInfo.PackageId)
	, ObjectName(ObjectInfo.Name)
	, VersePath(ObjectInfo.VersePath)
	, ObjectFlags(ObjectInfo.Flags)
	, StructureSize(ObjectInfo.StructureSize)
	, SystemMemorySize(int64(ObjectInfo.SystemMemoryBytes))
	, VideoMemorySize(int64(ObjectInfo.VideoMemoryBytes))
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectNode::FObjectNode(const FObjectNode& Clone)
	: FTableTreeNode(Clone.GetParentTable(), int32(Clone.ObjectId))
	, ObjectId(Clone.ObjectId)
	, ClassId(Clone.ClassId)
	, OuterId(Clone.OuterId)
	, PackageId(Clone.PackageId)
	, Class(Clone.Class)
	, Outer(Clone.Outer)
	, Package(Clone.Package)
	, ObjectName(Clone.ObjectName)
	, VersePath(Clone.VersePath)
	, ObjectPath(Clone.ObjectPath)
	, ObjectFlags(Clone.ObjectFlags)
	, StructureSize(Clone.StructureSize)
	, SystemMemorySize(Clone.SystemMemorySize)
	, VideoMemorySize(Clone.VideoMemorySize)
	, InternalFlags(Clone.InternalFlags)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectNode::FObjectNode(TWeakPtr<FObjectTable> InParentTable)
	: FTableTreeNode(InParentTable)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FText FObjectNode::GetDisplayName() const
{
	return FText::FromString(ObjectName);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FText FObjectNode::GetExtraDisplayName() const
{
	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FObjectNode::HasExtraDisplayName() const
{
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FText FObjectNode::GetTooltipText() const
{
	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* FObjectNode::GetIcon() const
{
	if (IsClass())
	{
		return FInsightsStyle::GetBrush("Icons.UClass.TreeItem");
	}
	else if (IsPackage())
	{
		return FInsightsStyle::GetBrush("Icons.UPackage.TreeItem");
	}
	else
	{
		return FInsightsStyle::GetBrush("Icons.UObject.TreeItem");
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor FObjectNode::GetIconColor() const
{
	if (IsClass())
	{
		return FLinearColor(0.5f, 1.0f, 1.0f, 1.0f);
	}
	else if (IsPackage())
	{
		return FLinearColor(1.0f, 1.0f, 0.5f, 1.0f);
	}
	else
	{
		return GetDefaultColor(IsGroup());
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor FObjectNode::GetColor() const
{
	if (ObjectId == uint32(-1))
	{
		return GetDefaultIconColor(true);
	}
	else if (IsMissing())
	{
		return FLinearColor(1.0f, 0.7f, 0.7f, 1.0f);
	}
	else
	{
		return GetDefaultIconColor(false);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
