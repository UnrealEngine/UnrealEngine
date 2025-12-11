// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/AttributeMap.h"

#include "UObject/Class.h"

namespace UE::UAF
{
	FAttributeMap::FAttributeMap() = default;

	FAttributeMap::FAttributeMap(UScriptStruct* InValueType, FReallocFun InReallocFun, int32 InContainerSize)
		: ValueTypeStruct(InValueType)
		, NumValues(0)
		, MaxValues(0)
		, DataPtr(nullptr)
		, ReallocFun(InReallocFun)
		, ContainerSize(InContainerSize)
	{
		check(InReallocFun != nullptr);
	}

	FAttributeMap::~FAttributeMap()
	{
		checkf(DataPtr == nullptr, TEXT("Derived types should handle destruction"));
	}

	bool FAttributeMap::IsEmpty() const
	{
		return NumValues == 0;
	}

	int32 FAttributeMap::Num() const
	{
		return NumValues;
	}

	int32 FAttributeMap::Max() const
	{
		return MaxValues;
	}

	UScriptStruct* FAttributeMap::GetValueType() const
	{
		return ValueTypeStruct;
	}

	int32 FAttributeMap::GetAllocatedSize() const
	{
		const int32 ValueTypeSize = ValueTypeStruct != nullptr ? ValueTypeStruct->GetStructureSize() : 0;
		const int32 ValueTypeAlignment = ValueTypeSize >= 16 ? 16 : 8;
		return ContainerSize + Align(sizeof(FName) * MaxValues, ValueTypeAlignment) + (ValueTypeSize * MaxValues);
	}

	FReallocFun FAttributeMap::GetAllocator() const
	{
		return ReallocFun;
	}

	void FAttributeMap::MoveTo(FAttributeMap& Other)
	{
		if (!ensureMsgf(ValueTypeStruct == Other.GetValueType(), TEXT("Value types must match to allow moving")))
		{
			return;
		}

		Swap(NumValues, Other.NumValues);
		Swap(MaxValues, Other.MaxValues);
		Swap(DataPtr, Other.DataPtr);
		Swap(ReallocFun, Other.ReallocFun);
		Swap(ContainerSize, Other.ContainerSize);
	}
}
