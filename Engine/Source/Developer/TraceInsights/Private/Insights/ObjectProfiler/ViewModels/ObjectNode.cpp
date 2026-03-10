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
	, ObjectName(ObjectInfo.Name)
	, VersePath(ObjectInfo.VersePath)
	, ObjectFlags(ObjectInfo.Flags)
	, StructureSize(ObjectInfo.StructureSize)
	, SystemMemorySize(int64(ObjectInfo.SystemMemoryBytes))
	, VideoMemorySize(int64(ObjectInfo.VideoMemoryBytes))
	, InclSystemMemorySize(int64(ObjectInfo.TotalSystemMemoryBytes))
	, InclVideoMemorySize(int64(ObjectInfo.TotalVideoMemoryBytes))
{
	if (EnumHasAnyFlags(ObjectInfo.FlagsEx, TraceServices::EObjectInfoFlags::IsField))
	{
		SetIsField();
	}
	if (EnumHasAnyFlags(ObjectInfo.FlagsEx, TraceServices::EObjectInfoFlags::IsStruct))
	{
		SetIsStruct();
	}
	if (EnumHasAnyFlags(ObjectInfo.FlagsEx, TraceServices::EObjectInfoFlags::IsClass))
	{
		SetIsClass();
	}
	if (EnumHasAnyFlags(ObjectInfo.FlagsEx, TraceServices::EObjectInfoFlags::IsPackage))
	{
		SetIsPackage();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FObjectNode::FObjectNode(const FObjectNode& Clone)
	: FTableTreeNode(Clone.GetParentTable(), int32(Clone.ObjectId))
	, ObjectId(Clone.ObjectId)
	, ClassId(Clone.ClassId)
	, OuterId(Clone.OuterId)
	, Class(Clone.Class)
	, Outer(Clone.Outer)
	, ObjectName(Clone.ObjectName)
	, VersePath(Clone.VersePath)
	, ObjectPath(Clone.ObjectPath)
	, ObjectFlags(Clone.ObjectFlags)
	, StructureSize(Clone.StructureSize)
	, SystemMemorySize(Clone.SystemMemorySize)
	, VideoMemorySize(Clone.VideoMemorySize)
	, InclSystemMemorySize(Clone.InclSystemMemorySize)
	, InclVideoMemorySize(Clone.InclVideoMemorySize)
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
	if (InternalFlags != EInternalFlags::None)
	{
		if (IsClass())
		{
			return FInsightsStyle::GetBrush("Icons.UClass.TreeItem");
		}
		else if (IsStruct())
		{
			return FInsightsStyle::GetBrush("Icons.UStruct.TreeItem");
		}
		else if (IsField())
		{
			return FInsightsStyle::GetBrush("Icons.UField.TreeItem");
		}
		else if (IsPackage())
		{
			return FInsightsStyle::GetBrush("Icons.UPackage.TreeItem");
		}
	}
	return FInsightsStyle::GetBrush("Icons.UObject.TreeItem");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor FObjectNode::GetIconColor() const
{
	if (InternalFlags != EInternalFlags::None)
	{
		if (IsClass())
		{
			return FLinearColor(0.5f, 1.0f, 1.0f, 1.0f);
		}
		else if (IsStruct())
		{
			return FLinearColor(0.6f, 1.0f, 1.0f, 1.0f);
		}
		else if (IsField())
		{
			return FLinearColor(0.7f, 1.0f, 1.0f, 1.0f);
		}
		else if (IsPackage())
		{
			return FLinearColor(1.0f, 1.0f, 0.5f, 1.0f);
		}
	}
	return GetDefaultColor(IsGroup());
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

TSharedPtr<FObjectNode> FObjectNode::GetPackage() const
{
	TSharedPtr<FObjectNode> Package = GetOuter();
	if (Package.IsValid())
	{
		return Package->IsPackage() ? Package : Package->GetPackage();
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
