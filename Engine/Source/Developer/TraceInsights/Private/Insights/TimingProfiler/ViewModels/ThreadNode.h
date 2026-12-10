// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	const FSlateBrush* GetIcon() const override;
	FLinearColor GetIconColor() const override;

	uint32 GetThreadId() const { return ThreadId; }

	static bool IsFakeCsvThreadId(uint32 ThreadId) { return (ThreadId & 0xF0000000) == 0xF0000000; }
	static uint32 GetActualThreadId(uint32 ThreadId) { return ThreadId & 0x0FFFFFFF; }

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
