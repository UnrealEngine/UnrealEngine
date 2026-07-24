// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "HAL/PlatformAffinity.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TableTreeNode.h"

// TraceInsights
#include "Insights/TimingProfiler/ViewModels/ThreadTable.h"

namespace TraceServices
{
	struct FThreadInfo;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * Class used to store information about a thread node (used in the SThreadTableTreeView).
 */
class FThreadNode : public FTableTreeNode
{
	INSIGHTS_DECLARE_RTTI(FThreadNode, FTableTreeNode)

public:
	/** Initialization constructor for the thread node. */
	explicit FThreadNode(TWeakPtr<FThreadTable> InParentTable, int32 InRowIndex, const TraceServices::FThreadInfo& ThreadInfo);

	FThreadTable& GetThreadTableChecked() const
	{
		const TSharedPtr<FTable>& TablePin = GetParentTable().Pin();
		check(TablePin.IsValid());
		return *StaticCastSharedPtr<FThreadTable>(TablePin);
	}

	virtual const FText GetDisplayName() const override
	{
		return DisplayName;
	}

	uint32 GetThreadId() const { return ThreadId; }
	uint32 GetThreadSystemId() const { return ThreadSystemId; }
	EThreadPriority GetThreadPriority() const { return ThreadPriority; }

	// The Name and GroupName strings are owned by the analysis session's string store
	// and remain valid for the entire session lifetime.
	const TCHAR* GetThreadName() const { return ThreadName; }
	const TCHAR* GetThreadGroupName() const { return ThreadGroupName; }

private:
	uint32 ThreadId;
	uint32 ThreadSystemId;
	EThreadPriority ThreadPriority;
	const TCHAR* ThreadName;
	const TCHAR* ThreadGroupName;
	FText DisplayName;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
