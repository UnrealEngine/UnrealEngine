// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TableTreeNode.h"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * Class used to store information about an allocation node (used in the SMemAllocTreeView).
 */
class FMemAllocValueNode : public FTableTreeNode
{
	INSIGHTS_DECLARE_RTTI(FMemAllocValueNode, FTableTreeNode)

public:
	explicit FMemAllocValueNode(TWeakPtr<FTable> InParentTable)
		: FTableTreeNode(InParentTable)
	{
	}

	virtual ~FMemAllocValueNode() = default;

	virtual int64 GetValueI64() const = 0;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
