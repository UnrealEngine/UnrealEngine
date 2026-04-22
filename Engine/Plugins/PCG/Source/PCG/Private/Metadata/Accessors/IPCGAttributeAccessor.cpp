// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/Accessors/IPCGAttributeAccessor.h"

#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGAttributeAccessor"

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

	bool CallbackWithTempBuffer(
		const FPCGMetadataAttributeDesc& BufferDesc,
		const FPCGMetadataAttributeDesc& ReadDesc,
		const FPCGMetadataAttributeDesc& WriteDesc,
		PCG::Private::EPCGAttributeAccessorOperation OpType,
		int32 Count,
		TFunctionRef<bool(FRawBuffer&, PCG::Private::FTransformFunc)> Callback)
	{
		check(&BufferDesc == &ReadDesc || &BufferDesc == &WriteDesc);
		using namespace PCG::Private;

		FRawBuffer Buffer{}; // 1KB
		const uint16 BufferValueType = static_cast<uint16>(BufferDesc.ValueType);
		const uint16 ReadValueType = static_cast<uint16>(ReadDesc.ValueType);
		const uint16 WriteValueType = static_cast<uint16>(WriteDesc.ValueType);

		const int32 ElementSize = GetElementSize(BufferValueType);
		if (!ensure(ElementSize > 0))
		{
			return false;
		}

		Buffer.SetNumUninitialized(PCGAttributeAccessorPrivate::GetAllocationSize(ElementSize, Count));
		if (FConstructMemoryFunc ConstructFunc = GetConstructMemoryFunc(BufferValueType))
		{
			(*ConstructFunc)(Buffer.GetData(), Count);
		}

		FTransformFunc TransformFunc = OpType == EPCGAttributeAccessorOperation::Broadcast
			? GetBroadcastTransformFunc(ReadValueType, WriteValueType)
			: GetConstructibleTransformFunc(WriteValueType, ReadValueType);

		const bool bSuccess = Callback(Buffer, TransformFunc);

		if (FDestroyMemoryFunc DestroyFunc = GetDestroyMemoryFunc(BufferValueType))
		{
			(*DestroyFunc)(Buffer.GetData(), Count);
		}

		return bSuccess;
	}
}

bool IPCGAttributeAccessor::CopyTo(const IPCGAttributeAccessorKeys& SrcKeys, IPCGAttributeAccessor& DestAccessor, IPCGAttributeAccessorKeys& DestKeys, int32 Index, int32 Count, EPCGAttributeAccessorFlags Flags) const
{
	// Can't copy to read only accessors
	if (DestAccessor.IsReadOnly())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("ReadOnlyDest", "[PCGAttributeAccessor::CopyTo] Destination accessor is read only."));
		return false;
	}
	
	// Or outside range
	if (Index >= DestKeys.GetNum())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("OutsideRange", "[PCGAttributeAccessor::CopyTo] Try to write outside of destination accessor range. (Index = {0}, MaxIndex = {1})."), Index, DestKeys.GetNum() - 1));
		return false;
	}
	
	// Can only copy matching containers
	const FPCGMetadataAttributeDesc& ReadDesc = GetUnderlyingDesc();
	const FPCGMetadataAttributeDesc& WriteDesc = DestAccessor.GetUnderlyingDesc();
	if (ReadDesc.ContainerTypes != WriteDesc.ContainerTypes)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MismatchContainer", "[PCGAttributeAccessor::CopyTo] Mismatch between containers {0} vs {1}"), FText::FromString(ReadDesc.GetTypeString()), FText::FromString(WriteDesc.GetTypeString())));
		return false;
	}

	const PCG::Private::EPCGAttributeAccessorOperation OpType = PCG::Private::GetOpType(ReadDesc, WriteDesc, Flags);

	const bool bIsSingleValue = ReadDesc.IsSingleValue();
	if (OpType == PCG::Private::EPCGAttributeAccessorOperation::Invalid || (!bIsSingleValue && OpType != PCG::Private::EPCGAttributeAccessorOperation::SameType))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ImpossibleConversion", "[PCGAttributeAccessor::CopyTo] Can't convert {0} to {1}"), FText::FromString(ReadDesc.GetTypeString()), FText::FromString(WriteDesc.GetTypeString())));
		return false;
	}

	if (bIsSingleValue)
	{
		auto ReadCallback = [this, Count, Index, &SrcKeys, &DestAccessor, &DestKeys, Flags, &ReadDesc, &WriteDesc, OpType](PCGAttributeAccessorPrivate::FRawBuffer& ReadBuffer, PCG::Private::FTransformFunc TransformFunc)
		{
			if (GetRangeVirtual(PCG::Private::FOutValues{TInPlaceType<PCG::Private::FOutValuesByValue>{}, ReadBuffer.GetData()}, Count, Index, SrcKeys))
			{
				// If we have a transform func, we need 2 buffers
				if (TransformFunc)
				{
					auto WriteCallback = [this, Count, Index, &DestAccessor, &DestKeys, Flags, &ReadBuffer](PCGAttributeAccessorPrivate::FRawBuffer& WriteBuffer, PCG::Private::FTransformFunc TransformFunc)
					{
						check(TransformFunc);
						(*TransformFunc)(WriteBuffer.GetData(), ReadBuffer.GetData(), Count);
						return DestAccessor.SetRangeVirtual(PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesByValue>{}, WriteBuffer.GetData()}, Count, Index, DestKeys, Flags);
					};

					return PCGAttributeAccessorPrivate::CallbackWithTempBuffer(WriteDesc, ReadDesc, WriteDesc, OpType, Count, WriteCallback);
				}
				else
				{
					return DestAccessor.SetRangeVirtual(PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesByValue>{}, ReadBuffer.GetData()}, Count, Index, DestKeys, Flags);
				}
			}
			else
			{
				return false;
			}
		};

		return PCGAttributeAccessorPrivate::CallbackWithTempBuffer(ReadDesc, ReadDesc, WriteDesc, OpType, Count, ReadCallback);
	}
	else if (ReadDesc.IsArray())
	{
		check(OpType == PCG::Private::EPCGAttributeAccessorOperation::SameType);
		TArray<TTuple<const void*, int32>, TInlineAllocator<256>> Temp;
		Temp.SetNumUninitialized(Count);

		return GetRangeVirtual(PCG::Private::FOutValues{TInPlaceType<PCG::Private::FOutValuesAsArray>{}, Temp}, Count, Index, SrcKeys)
			&& DestAccessor.SetRangeVirtual(PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesAsArray>{}, Temp}, Count, Index, DestKeys, Flags);
	}
	// @todo_pcg: Set and maps

	return false;
}

bool IPCGAttributeAccessor::GetRange_Internal(PCG::Private::FOutValues OutValues, const FPCGMetadataAttributeDesc& WriteDesc, int32 Count, int32 Index, const IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags, PCG::Private::EPCGAttributeAccessorOperation OpType) const
{
	using namespace PCG::Private;

	switch (OpType)
	{
	case EPCGAttributeAccessorOperation::SameType:
	{
		return GetRangeVirtual(MoveTemp(OutValues), Count, Index, Keys);
	}
	case EPCGAttributeAccessorOperation::Construct: // Fall-through
	case EPCGAttributeAccessorOperation::Broadcast:
	{
		check(OutValues.IsType<FOutValuesByValue>() && IsPCGType(static_cast<uint16>(UnderlyingDesc.ValueType)));

		auto Callback = [this, &OutValues, Count, Index, &Keys](PCGAttributeAccessorPrivate::FRawBuffer& Buffer, FTransformFunc TransformFunc)
		{
			if (GetRangeVirtual(FOutValues{TInPlaceType<FOutValuesByValue>{}, Buffer.GetData()}, Count, Index, Keys))
			{
				check(TransformFunc);
				(*TransformFunc)(OutValues.Get<FOutValuesByValue>().OutValues, Buffer.GetData(), Count);
				return true;
			}
			else
			{
				return false;
			}
		};

		return PCGAttributeAccessorPrivate::CallbackWithTempBuffer(UnderlyingDesc, UnderlyingDesc, WriteDesc, OpType, Count, Callback);
	}
	default:
		checkNoEntry();
		return false;
	}
}

bool IPCGAttributeAccessor::SetRange_Internal(PCG::Private::FInValues InValues, const FPCGMetadataAttributeDesc& ReadDesc, int32 Count, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags, PCG::Private::EPCGAttributeAccessorOperation OpType)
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
		check((InValues.IsType<FInValuesByValue>() || InValues.IsType<FInValuesAsArray>()) && IsPCGType(static_cast<uint16>(UnderlyingDesc.ValueType)));

		if (InValues.IsType<FInValuesByValue>())
		{
			auto Callback = [this, &InValues, Count, Index, &Keys, Flags](PCGAttributeAccessorPrivate::FRawBuffer& Buffer, FTransformFunc TransformFunc)
			{
				check(TransformFunc);
				(*TransformFunc)(Buffer.GetData(), InValues.Get<FInValuesByValue>().InValues, Count);

				return SetRangeVirtual(FInValues{TInPlaceType<FInValuesByValue>{}, Buffer.GetData(), Count}, Count, Index, Keys, Flags);
			};

			return PCGAttributeAccessorPrivate::CallbackWithTempBuffer(UnderlyingDesc, ReadDesc, UnderlyingDesc, OpType, Count, Callback);
		}
		else // if (InValues.IsType<FInValuesAsArray>())
		{
			const int16 ReadType = static_cast<int16>(ReadDesc.ValueType);
			const int16 WriteType = static_cast<int16>(UnderlyingDesc.ValueType);

			FTransformFunc TransformFunc = OpType == EPCGAttributeAccessorOperation::Broadcast
				? GetBroadcastTransformFunc(ReadType, WriteType)
				: GetConstructibleTransformFunc(WriteType, ReadType);

			check(TransformFunc);

			FInValuesAsArray& InValuesAsArray = InValues.Get<FInValuesAsArray>();
			check(InValuesAsArray.InValues.Num() == Count);
			InValuesAsArray.OwnMemory.Reserve(Count);

			for (auto& [DataPtr, ArrayNum] : InValuesAsArray.InValues)
			{
				if (ArrayNum == 0)
				{
					continue;
				}

				PCG::FPCGArrayAccessorSetter& AccessorSetterMemory = InValuesAsArray.OwnMemory.Emplace_GetRef();
				AccessorSetterMemory.SetupAndAllocate(ArrayNum, WriteType);
				check(AccessorSetterMemory.GetOwnedMemoryPtr() != nullptr);
				TransformFunc(AccessorSetterMemory.GetOwnedMemoryPtr(), DataPtr, ArrayNum);
				// The DataPtr in the values now point to the own memory
				DataPtr = AccessorSetterMemory.GetOwnedMemoryPtr();
			}

			return SetRangeVirtual(MoveTemp(InValues), Count, Index, Keys, Flags);
		}
	}
	default:
		checkNoEntry();
		return false;
	}
}

#undef LOCTEXT_NAMESPACE