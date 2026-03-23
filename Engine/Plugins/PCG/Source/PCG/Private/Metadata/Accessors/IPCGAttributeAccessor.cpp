// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/Accessors/IPCGAttributeAccessor.h"

namespace PCGAttributeAccessorPrivate
{
	constexpr int32 MaxAlignment = alignof(FTransform);
	constexpr int32 AlignedBlockSize = MaxAlignment;
	constexpr int32 MaxInlineMem = 1024 / AlignedBlockSize; // 1KB
	
	// Making sure we can accommodate our big types that have different alignment like FTransform or FVector4
	using FRawBuffer = TArray<TAlignedBytes<AlignedBlockSize, MaxAlignment>, TInlineAllocator<MaxInlineMem>>;
	
	int32 GetAllocationSize(const int32 ElementSize, const int32 Count)
	{
		return FMath::DivideAndRoundUp(ElementSize * Count, AlignedBlockSize);
	}
}

bool IPCGAttributeAccessor::GetRange_Internal(PCG::Private::FOutValues OutValues, int16 ExpectedType, int32 Count, int32 Index, const IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags, PCG::Private::EPCGAttributeAccessorOperation OpType) const
{
	using namespace PCG::Private;
	
	switch (OpType)
	{
	case EPCGAttributeAccessorOperation::SameType:
	{
		return GetRangeVirtual(MoveTemp(OutValues), Count, Index, Keys, Flags);
	}
	case EPCGAttributeAccessorOperation::Construct: // Fall-through
	case EPCGAttributeAccessorOperation::Broadcast:
	{
		check(OutValues.IsType<FOutValuesByValue>() && IsPCGType(ExpectedType));
			
		PCGAttributeAccessorPrivate::FRawBuffer Buffer{}; // 1KB
		const uint16 UnderlyingValueType = static_cast<uint16>(UnderlyingDesc.ValueType);
			
		const int32 ElementSize = GetElementSize(UnderlyingValueType);
		if (!ensure(ElementSize > 0))
		{
			return false;
		}
			
		Buffer.SetNumUninitialized(PCGAttributeAccessorPrivate::GetAllocationSize(ElementSize, Count));
		if (FConstructMemoryFunc ConstructFunc = GetConstructMemoryFunc(UnderlyingValueType))
		{
			(*ConstructFunc)(Buffer.GetData(), Count);
		}

		const bool bSuccess = GetRangeVirtual(FOutValues{TInPlaceType<FOutValuesByValue>{}, Buffer.GetData()}, Count, Index, Keys, Flags);
			
		if (bSuccess)
		{
			FTransformFunc TransformFunc = OpType == EPCGAttributeAccessorOperation::Broadcast 
				? GetBroadcastTransformFunc(UnderlyingValueType, ExpectedType) 
				: GetConstructibleTransformFunc(ExpectedType, UnderlyingValueType);
			
			check(TransformFunc);
			(*TransformFunc)(OutValues.Get<FOutValuesByValue>().OutValues, Buffer.GetData(), Count);
		}
			
		if (FDestroyMemoryFunc DestroyFunc = GetDestroyMemoryFunc(UnderlyingValueType))
		{
			(*DestroyFunc)(Buffer.GetData(), Count);
		}
			
		return bSuccess;
	}
	default:
		checkNoEntry();
		return false;
	}
}

bool IPCGAttributeAccessor::SetRange_Internal(PCG::Private::FInValues InValues, int16 ExpectedType, int32 Count, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags, PCG::Private::EPCGAttributeAccessorOperation OpType)
{
	using namespace PCG::Private;
	
	switch (OpType)
	{
	case EPCGAttributeAccessorOperation::SameType:
	{
		return SetRangeVirtual(MoveTemp(InValues), Count, Index, Keys, Flags);
	}
	case EPCGAttributeAccessorOperation::Construct: // Fall-through
	case EPCGAttributeAccessorOperation::Broadcast:
	{
		check(InValues.IsType<FInValuesByValue>() && IsPCGType(ExpectedType))
		
		PCGAttributeAccessorPrivate::FRawBuffer Buffer{}; // 1KB
		const uint16 UnderlyingValueType = static_cast<uint16>(UnderlyingDesc.ValueType);
			
		const int32 ElementSize = GetElementSize(UnderlyingValueType);
		if (!ensure(ElementSize > 0))
		{
			return false;
		}

		Buffer.SetNumUninitialized(PCGAttributeAccessorPrivate::GetAllocationSize(ElementSize, Count));
		if (FConstructMemoryFunc ConstructFunc = GetConstructMemoryFunc(UnderlyingValueType))
		{
			(*ConstructFunc)(Buffer.GetData(), Count);
		}

		FTransformFunc TransformFunc = OpType == EPCGAttributeAccessorOperation::Broadcast
			? GetBroadcastTransformFunc(ExpectedType, UnderlyingValueType)
			: GetConstructibleTransformFunc(UnderlyingValueType, ExpectedType);
		
		check(TransformFunc);
		(*TransformFunc)(Buffer.GetData(), InValues.Get<FInValuesByValue>().InValues, Count);
	
		const bool bSuccess = SetRangeVirtual(FInValues{TInPlaceType<FInValuesByValue>{}, Buffer.GetData(), Count}, Count, Index, Keys, Flags);
		
		if (FDestroyMemoryFunc DestroyFunc = GetDestroyMemoryFunc(UnderlyingValueType))
		{
			(*DestroyFunc)(Buffer.GetData(), Count);
		}
		
		return bSuccess;
	}
	default:
		checkNoEntry();
		return false;
	}
}
