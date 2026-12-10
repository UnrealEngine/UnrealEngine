// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ThreadNode.h"

// TraceServices
#include "TraceServices/Model/Threads.h"

// TraceInsights
#include "Insights/InsightsStyle.h"

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler::FThreadNode"

namespace UE::Insights::TimingProfiler
{

INSIGHTS_IMPLEMENT_RTTI(FThreadNode)

////////////////////////////////////////////////////////////////////////////////////////////////////

FThreadNode::FThreadNode(TWeakPtr<FThreadTable> InParentTable, int32 InRowIndex, const TraceServices::FThreadInfo& InThreadInfo)
	: FTableTreeNode(InParentTable, InRowIndex)
	, ThreadId(InThreadInfo.Id)
	, ThreadSystemId(InThreadInfo.SystemId)
	, ThreadPriority(InThreadInfo.Priority)
	, ThreadName(InThreadInfo.Name)
	, ThreadGroupName(InThreadInfo.GroupName)
{
	if (ThreadName && *ThreadName)
	{
		DisplayName = FText::FromString(ThreadName);
	}
	else
	{
		DisplayName = FText::Format(LOCTEXT("UnnamedThreadFmt", "Thread {0}"), FText::AsNumber(ThreadId, &FNumberFormattingOptions::DefaultNoGrouping()));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* FThreadNode::GetIcon() const
{
	return FInsightsStyle::GetBrush("Icons.CpuThread.TreeItem");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor FThreadNode::GetIconColor() const
{
	if (IsFakeCsvThreadId(ThreadId))
	{
		return FLinearColor(0.7f, 0.5f, 1.0f, 1.0f);
	}
	else
	{
		return FLinearColor(0.5f, 0.7f, 1.0f, 1.0f);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler

#undef LOCTEXT_NAMESPACE
