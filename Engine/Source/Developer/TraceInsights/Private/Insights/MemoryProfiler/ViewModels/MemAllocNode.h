// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Templates/SharedPointer.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TableTreeNode.h"

// TraceInsights
#include "Insights/MemoryProfiler/ViewModels/MemAllocTable.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryAlloc.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemAllocNode;

/** Type definition for shared pointers to instances of FMemAllocNode. */
typedef TSharedPtr<class FMemAllocNode> FMemAllocNodePtr;

/** Type definition for shared references to instances of FMemAllocNode. */
typedef TSharedRef<class FMemAllocNode> FMemAllocNodeRef;

/** Type definition for shared references to const instances of FMemAllocNode. */
typedef TSharedRef<const class FMemAllocNode> FMemAllocNodeRefConst;

/** Type definition for weak references to instances of FMemAllocNode. */
typedef TWeakPtr<class FMemAllocNode> FMemAllocNodeWeak;

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * Class used to store information about an allocation node (used in the SMemAllocTreeView).
 */
class FMemAllocNode : public FTableTreeNode
{
	INSIGHTS_DECLARE_RTTI(FMemAllocNode, FTableTreeNode)

public:
	enum ECallstackType : uint8
	{
		AllocCallstack,
		FreeCallstack
	};

	/** Initialization constructor for the MemAlloc node. */
	explicit FMemAllocNode(TWeakPtr<FMemAllocTable> InParentTable, int32 InRowIndex)
		: FTableTreeNode(InParentTable, InRowIndex)
		, MemAllocTable(*InParentTable.Pin().Get()) // assumes valid FMemAllocTable that outlives this alloc
	{
	}

	virtual const FText GetDisplayName() const override;

	virtual uint32 GetDefaultSortOrder() const override;

	const FMemAllocTable& GetMemAllocTable() const { return MemAllocTable; }

	bool IsValidMemAlloc() const { return GetMemAllocTable().IsValidRowIndex(GetRowIndex()); }
	const FMemoryAlloc* GetMemAlloc() const { return GetMemAllocTable().GetMemAlloc(GetRowIndex()); }
	const FMemoryAlloc& GetMemAllocChecked() const { return GetMemAllocTable().GetMemAllocChecked(GetRowIndex()); }
	const FMemoryAlloc& GetMemAllocUnchecked() const { return GetMemAllocTable().GetMemAllocUnchecked(GetRowIndex()); }

	uint32 GetAllocCallstackId() const;
	uint32 GetFreeCallstackId() const;

	FText GetFullCallstack(ECallstackType InCallstackType) const;
	FText GetFullCallstackSourceFiles(ECallstackType InCallstackType) const;
	FText GetTopFunction(ECallstackType InCallstackType) const;
	FText GetTopFunctionEx(ECallstackType InCallstackType) const;
	FText GetTopSourceFile(ECallstackType InCallstackType) const;
	FText GetTopSourceFileEx(ECallstackType InCallstackType) const;

private:
	FText GetFullCallstackOrSourceFiles(ECallstackType InCallstackType, uint8 Flags) const;
	FText GetTopFunctionOrSourceFile(ECallstackType InCallstackType, uint8 Flags) const;

private:
	FMemAllocTable& MemAllocTable; // assumes the parent table outlives this alloc node
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
