// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/AttributeSetMap.h"

namespace UE::UAF
{
	FAttributeSetMap::FAttributeSetMap() = default;

	FAttributeSetMap::FAttributeSetMap(const FConstructArgs& Args, int32 InAllocatedSize)
		: TypedSet(Args.TypedSet)
		, ValueTypeStruct(Args.ValueType)
		, AllocatedSize(InAllocatedSize)
		, NumValues(0)
		, ValuesPtr(nullptr)
		, ReallocFun(Args.ReallocFun)
	{
		check(Args.TypedSet.IsValid());
		check(Args.ReallocFun != nullptr);
	}

	FAttributeSetMap::~FAttributeSetMap()
	{
		checkf(ValuesPtr == nullptr, TEXT("Derived types should handle destruction"));
	}

	bool FAttributeSetMap::IsEmpty() const
	{
		return ValuesPtr == nullptr;
	}

	int32 FAttributeSetMap::Num() const
	{
		return NumValues;
	}

	const FAttributeTypedSetPtr& FAttributeSetMap::GetTypedSet() const
	{
		return TypedSet;
	}

	UScriptStruct* FAttributeSetMap::GetAttributeType() const
	{
		return TypedSet ? TypedSet->GetType() : nullptr;
	}

	UScriptStruct* FAttributeSetMap::GetValueType() const
	{
		return ValueTypeStruct;
	}

	FAttributeMappingKey FAttributeSetMap::GetMappingKey() const
	{
		return TypedSet ? FAttributeMappingKey(TypedSet->GetType(), ValueTypeStruct) : FAttributeMappingKey();
	}

	int32 FAttributeSetMap::GetAllocatedSize() const
	{
		return AllocatedSize;
	}

	FReallocFun FAttributeSetMap::GetAllocator() const
	{
		return ReallocFun;
	}
}
