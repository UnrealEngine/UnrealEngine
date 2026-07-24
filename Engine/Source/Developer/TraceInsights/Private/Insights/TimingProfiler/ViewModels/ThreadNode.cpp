// Copyright Epic Games, Inc. All Rights Reserved.

#include "ThreadNode.h"

// TraceServices
#include "TraceServices/Model/Threads.h"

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

} // namespace UE::Insights::TimingProfiler

#undef LOCTEXT_NAMESPACE
