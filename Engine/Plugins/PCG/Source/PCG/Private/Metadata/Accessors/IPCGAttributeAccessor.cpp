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

bool IPCGAttributeAccessor::CopyTo(const IPCGAttributeAccessorKeys& SrcKeys, IPCGAttributeAccessor& DestAccessor, IPCGAttributeAccessorKeys& DestKeys, int32 InputIndex, int32 OutputIndex, int32 Count, EPCGAttributeAccessorFlags Flags) const
{
	// Can't copy to read only accessors
	if (DestAccessor.IsReadOnly())
	{
		PCGLog::LogErrorOnGraph(LOCTEXT("ReadOnlyDest", "[PCGAttributeAccessor::CopyTo] Destination accessor is read only."));
		return false;
	}
	
	// Or outside range
	if (OutputIndex >= DestKeys.GetNum())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("OutsideRange", "[PCGAttributeAccessor::CopyTo] Try to write outside of destination accessor range. (Index = {0}, MaxIndex = {1})."), OutputIndex, DestKeys.GetNum() - 1));
		return false;
	}
	
	// Can only copy matching containers
	const FPCGMetadataAttributeDesc& OriginalReadDesc = GetUnderlyingDesc();
	FPCGMetadataAttributeDesc ReadDesc = OriginalReadDesc;
	const FPCGMetadataAttributeDesc& WriteDesc = DestAccessor.GetUnderlyingDesc();
	PCG::Private::EPCGAttributeAccessorOperation OpType = PCG::Private::GetOpType(ReadDesc, WriteDesc, Flags);
	bool bSingleValueToArray = false;
	
	// Check the special case where we can convert multi values into a single container
	// @todo_pcg Support sets
	if (OpType == PCG::Private::EPCGAttributeAccessorOperation::Invalid && !!(Flags & EPCGAttributeAccessorFlags::AllowRangeOfValuesIntoSingleContainer) && OutputIndex == 0 && DestKeys.GetNum() == 1 && ReadDesc.IsSingleValue() && (WriteDesc.IsArray()))
	{
		ReadDesc.ContainerTypes = {EPCGMetadataAttributeContainerTypes::Array};
		OpType = PCG::Private::GetOpType(ReadDesc, WriteDesc, Flags);
		bSingleValueToArray = true;
	}

	if (ReadDesc.ContainerTypes != WriteDesc.ContainerTypes)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MismatchContainer", "[PCGAttributeAccessor::CopyTo] Mismatch between containers {0} vs {1}"), FText::FromString(OriginalReadDesc.GetTypeString()), FText::FromString(WriteDesc.GetTypeString())));
		return false;
	}

	const bool bIsSingleValue = ReadDesc.IsSingleValue();
	const bool bIsArray = ReadDesc.IsArray();
	if (OpType == PCG::Private::EPCGAttributeAccessorOperation::Invalid || (!bIsSingleValue && !bIsArray && OpType != PCG::Private::EPCGAttributeAccessorOperation::SameType))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ImpossibleConversion", "[PCGAttributeAccessor::CopyTo] Can't convert {0} to {1}"), FText::FromString(OriginalReadDesc.GetTypeString()), FText::FromString(WriteDesc.GetTypeString())));
		return false;
	}

	if (bIsSingleValue)
	{
		auto ReadCallback = [this, Count, InputIndex, OutputIndex, &SrcKeys, &DestAccessor, &DestKeys, Flags, &ReadDesc, &WriteDesc, OpType](PCGAttributeAccessorPrivate::FRawBuffer& ReadBuffer, PCG::Private::FTransformFunc TransformFunc)
		{
			if (GetRangeVirtual(PCG::Private::FOutValues{TInPlaceType<PCG::Private::FOutValuesByValue>{}, ReadBuffer.GetData(), Count}, Count, InputIndex, SrcKeys))
			{
				// If we have a transform func, we need 2 buffers
				if (TransformFunc)
				{
					auto WriteCallback = [this, Count, OutputIndex, &DestAccessor, &DestKeys, Flags, &ReadBuffer](PCGAttributeAccessorPrivate::FRawBuffer& WriteBuffer, PCG::Private::FTransformFunc TransformFunc)
					{
						check(TransformFunc);
						(*TransformFunc)(WriteBuffer.GetData(), ReadBuffer.GetData(), Count);
						return DestAccessor.SetRangeVirtual(PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesByValue>{}, WriteBuffer.GetData(), Count}, Count, OutputIndex, DestKeys, Flags);
					};

					return PCGAttributeAccessorPrivate::CallbackWithTempBuffer(WriteDesc, ReadDesc, WriteDesc, OpType, Count, WriteCallback);
				}
				else
				{
					return DestAccessor.SetRangeVirtual(PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesByValue>{}, ReadBuffer.GetData(), Count}, Count, InputIndex, DestKeys, Flags);
				}
			}
			else
			{
				return false;
			}
		};

		return PCGAttributeAccessorPrivate::CallbackWithTempBuffer(ReadDesc, ReadDesc, WriteDesc, OpType, Count, ReadCallback);
	}
	else if (bIsArray)
	{
		check(WriteDesc.IsArray());

		TArray<TTuple<const void*, int32>, TInlineAllocator<256>> Temp;
		Temp.SetNumUninitialized(bSingleValueToArray ? 1 : Count);
		
		PCG::FPCGAccessorBuffer SingleValuesBuffer{};
		
		bool bSuccess = false;
		if (bSingleValueToArray)
		{
			ReadDesc.ContainerTypes.Empty();
			SingleValuesBuffer.SetupAndAllocate(Count, ReadDesc);
			bSuccess = GetRangeVirtual(PCG::Private::FOutValues{TInPlaceType<PCG::Private::FOutValuesByValue>{}, SingleValuesBuffer.GetOwnedMemoryPtr(), Count}, Count, InputIndex, SrcKeys);
			Temp[0] = MakeTuple(SingleValuesBuffer.GetOwnedMemoryPtr(), Count);
		}
		else
		{
			bSuccess = GetRangeVirtual(PCG::Private::FOutValues{TInPlaceType<PCG::Private::FOutValuesAsArray>{}, Temp}, Count, InputIndex, SrcKeys);
		}
		
		if (!bSuccess)
		{
			return false;
		}

		if (OpType == PCG::Private::EPCGAttributeAccessorOperation::SameType)
		{
			return DestAccessor.SetRangeVirtual(PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesAsArray>{}, Temp}, Temp.Num(), OutputIndex, DestKeys, Flags);
		}
		else
		{
			const int32 WriteCount = Temp.Num();

			// We need buffers for conversion here
			TArray<PCG::FPCGAccessorBuffer> Buffers;
			Buffers.SetNum(WriteCount);

			const uint16 ReadValueType = static_cast<uint16>(ReadDesc.ValueType);
			const uint16 WriteValueType = static_cast<uint16>(WriteDesc.ValueType);
			
			FPCGMetadataAttributeDesc SingleWriteDesc{};
			SingleWriteDesc.ValueType = WriteDesc.ValueType;
			SingleWriteDesc.ValueTypeObject = WriteDesc.ValueTypeObject;

			for (auto [Buffer, TempValue] : UE::Zip(Buffers, Temp))
			{
				auto& [DataPtr, ArrayNum] = TempValue;
				
				Buffer.SetupAndAllocate(ArrayNum, SingleWriteDesc);
				PCG::Private::FTransformFunc TransformFunc = OpType == PCG::Private::EPCGAttributeAccessorOperation::Broadcast
					? PCG::Private::GetBroadcastTransformFunc(ReadValueType, WriteValueType)
					: PCG::Private::GetConstructibleTransformFunc(WriteValueType, ReadValueType);
				
				check(TransformFunc);

				TransformFunc(Buffer.GetOwnedMemoryPtr(), DataPtr, ArrayNum);
				DataPtr = Buffer.GetOwnedMemoryPtr();
			}

			return DestAccessor.SetRangeVirtual(PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesAsArray>{}, Temp}, WriteCount, OutputIndex, DestKeys, Flags);
		}
	}

	// @todo_pcg: Set and maps

	return false;
}

bool IPCGAttributeAccessor::GetRange(PCG::Private::FOutValues OutValues, const FPCGMetadataAttributeDesc& WriteDesc, int32 Count, int32 Index, const IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags) const
{
	using namespace PCG::Private;
	
	EPCGAttributeAccessorOperation OpType = PCG::Private::GetOpType(UnderlyingDesc, WriteDesc, Flags);
		
	if (OpType == EPCGAttributeAccessorOperation::Invalid)
	{
		return false;
	}
	
	if (OpType == EPCGAttributeAccessorOperation::SameType)
	{
		return GetRangeVirtual(MoveTemp(OutValues), Count, Index, Keys);
	}

	// Handle the conversion for each type of input.
	return Visit([this, Count, Index, &Keys, &WriteDesc, OpType](auto&& OutValue) -> bool
	{
		using T = std::decay_t<decltype(OutValue)>;
		if constexpr (std::is_same_v<T, FOutValuesByValue>)
		{
			if (!WriteDesc.IsSingleValue())
			{
				return false;
			}

			check(IsPCGType(static_cast<uint16>(UnderlyingDesc.ValueType)));

			auto Callback = [this, &OutValue, Count, Index, &Keys](PCGAttributeAccessorPrivate::FRawBuffer& Buffer, FTransformFunc TransformFunc)
			{
				if (GetRangeVirtual(FOutValues{TInPlaceType<FOutValuesByValue>{}, Buffer.GetData(), Count}, Count, Index, Keys))
				{
					check(TransformFunc);
					(*TransformFunc)(OutValue.OutValues, Buffer.GetData(), Count);
					return true;
				}
				else
				{
					return false;
				}
			};

			return PCGAttributeAccessorPrivate::CallbackWithTempBuffer(UnderlyingDesc, UnderlyingDesc, WriteDesc, OpType, Count, Callback);
		}
		else if constexpr (std::is_same_v<T, FOutValuesAsArray>)
		{
			// Buffers MUST be present.
			if (!WriteDesc.IsArray() || OutValue.Buffers.Num() != OutValue.OutValues.Num())
			{
				return false;
			}
			
			if (!GetRangeVirtual(FOutValues{TInPlaceType<FOutValuesAsArray>{}, OutValue.OutValues}, Count, Index, Keys))
			{
				return false;
			}
			
			const FPCGMetadataAttributeDesc SingleWriteDesc = WriteDesc.ConvertToSingleValue();
			
			const int16 ReadType = static_cast<int16>(UnderlyingDesc.ValueType);
			const int16 WriteType = static_cast<int16>(WriteDesc.ValueType);
			
			FTransformFunc TransformFunc = OpType == EPCGAttributeAccessorOperation::Broadcast
				? PCG::Private::GetBroadcastTransformFunc(ReadType, WriteType)
				: PCG::Private::GetConstructibleTransformFunc(WriteType, ReadType);
			
			check(TransformFunc);
			
			for (auto [PullValues, Buffer] : UE::Zip(OutValue.OutValues, OutValue.Buffers))
			{
				auto& [DataPtr, ArrayNum] = PullValues;
				Buffer.SetupAndAllocate(ArrayNum, SingleWriteDesc);
				check(Buffer.IsOwningMemory() && Buffer.Num() == ArrayNum);
				
				(*TransformFunc)(Buffer.GetOwnedMemoryPtr(), DataPtr, ArrayNum);
				DataPtr = Buffer.GetOwnedMemoryPtr();
			}
			
			return true;
		}
		else if constexpr (std::is_same_v<T, FOutValuesAsSet> || std::is_same_v<T, FOutValuesAsMap> || std::is_same_v<T, FOutValuesByPtr>)
		{
			// Not supported
			return false;
		}
		else
		{
			static_assert(!std::is_same_v<T, T>, "Missing case in Visit");
			return false;
		}
	}, MoveTemp(OutValues));
}

bool IPCGAttributeAccessor::SetRange(PCG::Private::FInValues InValues, const FPCGMetadataAttributeDesc& ReadDesc, int32 Count, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags)
{
	using namespace PCG::Private;

	const bool bSupportsConversion = InValues.IsType<FInValuesByValue>() || InValues.IsType<FInValuesAsArray>();
	EPCGAttributeAccessorOperation OpType = GetOpType(ReadDesc, UnderlyingDesc, Flags);

	if (OpType == PCG::Private::EPCGAttributeAccessorOperation::Invalid)
	{
		// Check the special case where we can convert multi values into a single container
		if (!!(Flags & EPCGAttributeAccessorFlags::AllowRangeOfValuesIntoSingleContainer) && Index == 0 && Keys.GetNum() == 1 && ReadDesc.IsSingleValue() && (UnderlyingDesc.IsArray() || UnderlyingDesc.IsSet()) && InValues.IsType<FInValuesByValue>())
		{
			const FInValuesByValue& InValuesByValue = InValues.Get<FInValuesByValue>();
			FPCGMetadataAttributeDesc ReadDescAsContainer = ReadDesc;
			ReadDescAsContainer.ContainerTypes = UnderlyingDesc.ContainerTypes;
			OpType = PCG::Private::GetOpType(ReadDescAsContainer, UnderlyingDesc, Flags);

			// Supports conversion for arrays
			if (OpType != PCG::Private::EPCGAttributeAccessorOperation::Invalid && UnderlyingDesc.IsArray())
			{
				TTuple<const void*, int32> InValuesAsArray = {InValuesByValue.InValues, InValuesByValue.Count};
				return SetRange_Internal(
					PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesAsArray>{}, MakeArrayView(&InValuesAsArray, 1), &ReadDescAsContainer},
					ReadDescAsContainer,
					1,
					Index,
					Keys,
					Flags,
					OpType
				);
			}
			// @todo_pcg: Add support for conversion for sets
			else if (OpType == PCG::Private::EPCGAttributeAccessorOperation::SameType && UnderlyingDesc.IsSet())
			{
				TArray<const void*> SetValues;
				SetValues.Reserve(InValuesByValue.Count);
				
				// Use the known element size if we know it, otherwise get it as a property
				int32 ElementSize = GetElementSize(static_cast<uint16>(ReadDesc.ValueType));
				if (ElementSize <= 0)
				{
					FPCGAttributeProperty AttributeProperty(ReadDesc);
					ElementSize = AttributeProperty.IsValid() ? AttributeProperty.GetProperty()->Inner->GetElementSize() : -1;
				}
				
				if (ElementSize <= 0)
				{
					return false;
				}

				for (int32 i = 0; i < InValuesByValue.Count; i++)
				{
					SetValues.Add(static_cast<const uint8*>(InValuesByValue.InValues) + i * ElementSize);
				}

				return SetRange_Internal(
					PCG::Private::FInValues{TInPlaceType<PCG::Private::FInValuesAsSet>{}, MakeArrayView(&SetValues, 1), &ReadDescAsContainer},
					ReadDescAsContainer,
					1,
					Index,
					Keys,
					Flags,
					OpType
				);
			}

			return false;
		}
	}

	if (OpType == EPCGAttributeAccessorOperation::Invalid || (!bSupportsConversion && OpType != EPCGAttributeAccessorOperation::SameType))
	{
		return false;
	}

	return SetRange_Internal(MoveTemp(InValues), ReadDesc, Count, Index, Keys, Flags, OpType);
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
			if (GetRangeVirtual(FOutValues{TInPlaceType<FOutValuesByValue>{}, Buffer.GetData(), Count}, Count, Index, Keys))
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
			
			FPCGMetadataAttributeDesc SingleWriteDesc{};
			SingleWriteDesc.ValueType = UnderlyingDesc.ValueType;
			SingleWriteDesc.ValueTypeObject = UnderlyingDesc.ValueTypeObject;

			FTransformFunc TransformFunc = OpType == EPCGAttributeAccessorOperation::Broadcast
				? GetBroadcastTransformFunc(ReadType, WriteType)
				: GetConstructibleTransformFunc(WriteType, ReadType);

			check(TransformFunc);

			FInValuesAsArray& InValuesAsArray = InValues.Get<FInValuesAsArray>();
			check(InValuesAsArray.InValues.Num() == Count);
			TArray<PCG::FPCGAccessorBuffer> Buffers;
			Buffers.Reserve(Count);

			for (auto& [DataPtr, ArrayNum] : InValuesAsArray.InValues)
			{
				if (ArrayNum == 0)
				{
					continue;
				}

				PCG::FPCGAccessorBuffer& Buffer = Buffers.Emplace_GetRef();
				Buffer.SetupAndAllocate(ArrayNum, SingleWriteDesc);
				check(Buffer.GetOwnedMemoryPtr() != nullptr);
				TransformFunc(Buffer.GetOwnedMemoryPtr(), DataPtr, ArrayNum);
				// The DataPtr in the values now point to the own memory
				DataPtr = Buffer.GetOwnedMemoryPtr();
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