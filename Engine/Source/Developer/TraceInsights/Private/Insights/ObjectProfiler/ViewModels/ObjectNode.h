// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceServices
#include "TraceServices/Model/ObjectProvider.h"

// TraceInsightsCore
#include "InsightsCore/Table/ViewModels/TableTreeNode.h"
#include "InsightsCore/Table/ViewModels/TreeNodeGrouping.h"

// TraceInsights

namespace TraceServices
{
	struct FObjectInfo;
}

namespace UE::Insights::ObjectProfiler
{

class FObjectTable;
class SObjectTableTreeView;

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * Class used to store information about a UObject node (used in the SObjectTableTreeView).
 */
class FObjectNode : public FTableTreeNode
{
	friend class SObjectTableTreeView;
	friend class FObjectGroupingByOuter;

	INSIGHTS_DECLARE_RTTI(FObjectNode, FTableTreeNode)

private:
	enum class EInternalFlags
	{
		None = 0,
		IsField = 1 << 0,
		IsStruct = 1 << 1,
		IsClass = 1 << 2,
		IsPackage = 1 << 3,
		IsMissing = 1 << 4, // missing intermediate node in the Outer hierarchy
	};

public:
	/** Initialization constructor for the UObject node. */
	explicit FObjectNode(TWeakPtr<FObjectTable> InParentTable, const TraceServices::FObjectInfo& ObjectInfo);

	explicit FObjectNode(const FObjectNode& Clone);

	/** Initialization constructor for the group node. */
	explicit FObjectNode(TWeakPtr<FObjectTable> InParentTable);

	virtual const FText GetDisplayName() const override;
	virtual const FText GetExtraDisplayName() const override;
	virtual bool HasExtraDisplayName() const override;
	virtual const FText GetTooltipText() const override;

	virtual const FSlateBrush* GetIcon() const override;
	virtual FLinearColor GetIconColor() const override;
	virtual FLinearColor GetColor() const override;

	uint32 GetObjectId() const { return ObjectId; }

	uint32 GetClassId() const { return ClassId; }
	uint32 GetOuterId() const { return OuterId; }

	TSharedPtr<FObjectNode> GetClass() const { return Class.Pin(); }
	TSharedPtr<FObjectNode> GetOuter() const { return Outer.Pin(); }

	TSharedPtr<FObjectNode> GetPackage() const;

	const TCHAR* GetObjectName() const { return ObjectName; }
	const TCHAR* GetObjectPath() const { return *ObjectPath; }
	const TCHAR* GetVersePath() const { return VersePath; }

	uint32 GetObjectFlags() const { return ObjectFlags; }

	int32 GetStructureSize() const { return StructureSize; }

	int64 GetSystemMemorySize() const { return SystemMemorySize; }
	int64 GetVideoMemorySize() const { return VideoMemorySize; }
	int64 GetEstimatedSize() const { return SystemMemorySize + VideoMemorySize; }

	int64 GetInclusiveSystemMemorySize() const { return InclSystemMemorySize; }
	int64 GetInclusiveVideoMemorySize() const { return InclVideoMemorySize; }
	int64 GetInclusiveEstimatedSize() const { return InclSystemMemorySize + InclVideoMemorySize; }

	uint32 GetNumReferences() const { return 0; } // TODO

	bool IsField() const { return (uint32(InternalFlags) & uint32(EInternalFlags::IsField)) != 0; }
	bool IsStruct() const { return (uint32(InternalFlags) & uint32(EInternalFlags::IsStruct)) != 0; }
	bool IsClass() const { return (uint32(InternalFlags) & uint32(EInternalFlags::IsClass)) != 0; }
	bool IsPackage() const { return (uint32(InternalFlags) & uint32(EInternalFlags::IsPackage)) != 0; }
	bool IsMissing() const { return (uint32(InternalFlags) & uint32(EInternalFlags::IsMissing)) != 0; }

private:
	void SetIsField() { InternalFlags = EInternalFlags(uint32(InternalFlags) | uint32(EInternalFlags::IsField)); }
	void SetIsStruct() { InternalFlags = EInternalFlags(uint32(InternalFlags) | uint32(EInternalFlags::IsStruct)); }
	void SetIsClass() { InternalFlags = EInternalFlags(uint32(InternalFlags) | uint32(EInternalFlags::IsClass)); }
	void SetIsPackage() { InternalFlags = EInternalFlags(uint32(InternalFlags) | uint32(EInternalFlags::IsPackage)); }
	void SetIsMissing() { InternalFlags = EInternalFlags(uint32(InternalFlags) | uint32(EInternalFlags::IsMissing)); }
	void ResetIsMissing() { InternalFlags = EInternalFlags(uint32(InternalFlags) & ~uint32(EInternalFlags::IsMissing)); }

	void SetClass(TWeakPtr<FObjectNode> InClass) { Class = InClass; }
	void SetOuter(TWeakPtr<FObjectNode> InOuter) { Outer = InOuter; }

private:
	uint32 ObjectId = uint32(-1);

	uint32 ClassId = uint32(-1);
	uint32 OuterId = uint32(-1);

	TWeakPtr<FObjectNode> Class;
	TWeakPtr<FObjectNode> Outer;

	const TCHAR* ObjectName = nullptr;
	const TCHAR* VersePath = nullptr;
	FString ObjectPath;

	uint32 ObjectFlags = 0;

	int32 StructureSize = 0; // for UStruct and UClass
	int64 SystemMemorySize = 0;
	int64 VideoMemorySize = 0;
	int64 InclSystemMemorySize = 0;
	int64 InclVideoMemorySize = 0;

	EInternalFlags InternalFlags = EInternalFlags::None;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler
