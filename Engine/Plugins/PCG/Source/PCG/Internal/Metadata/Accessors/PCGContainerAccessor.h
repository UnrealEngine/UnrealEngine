// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "PCGModule.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "Metadata/Accessors/PCGPropertyAccessor.h"

#include "UObject/UnrealType.h"

/**
 * DISCLAIMER:
 * Container accessors are a first try and temporary to support containers for accessors.
 * Because of how the Accessor API is working, it will only works to set values in single containers, with no support for multi-containers.
 * It is meant to set the full container in one go, no in-place editing or appending, meaning that Index > 0 will be rejected.
 */
template <typename T>
class IPCGArrayWrapperAccessor : public IPCGAttributeAccessorT<IPCGArrayWrapperAccessor<T>>, IPCGPropertyChain
{
public:
	using Type = T;
	using Super = IPCGAttributeAccessorT<IPCGArrayWrapperAccessor<T>>;

	// ExtraProperties are properties to arrive to the ArrayProperty. UnderlyingAccessor is for writing into an element of the array.
	IPCGArrayWrapperAccessor(const FArrayProperty* InProperty, TUniquePtr<IPCGAttributeAccessor>&& InUnderlyingAccessor, TArray<const FProperty*>&& ExtraProperties = {})
		: Super(/*bInReadOnly=*/ false)
		, IPCGPropertyChain(InProperty, MoveTemp(ExtraProperties))
		, Property(InProperty)
		, UnderlyingAccessor(MoveTemp(InUnderlyingAccessor))
	{
		check(Property && UnderlyingAccessor.IsValid());
	}

	bool GetRangeImpl(TArrayView<T> OutValues, int32 Index, const IPCGAttributeAccessorKeys& Keys) const
	{
		// Unsupported
		return false;
	}

	bool SetRangeImpl(TArrayView<const T> InValues, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags)
	{
		if (Index > 0)
		{
			UE_LOG(LogPCG, Error, TEXT("Trying to use the Array Wrapper Accessor with an index greater than 0, unsupported."));
			return false;
		}
		
		const int32 NumValues = InValues.Num();

		// Since we "copy" InValues into a single array, we can only work on a single key.
		TArray<void*, TInlineAllocator<256>> ContainerKeys;
		PCGPropertyAccessor::GetContainerKeys(0, 1, Keys, ContainerKeys);
		if (ContainerKeys.IsEmpty())
		{
			return false;
		}

		// Update the addresses
		PCGPropertyAccessor::AddressOffset<void*>(GetPropertyChain(), ContainerKeys);
		
		FScriptArrayHelper ArrayHelper(Property, ContainerKeys[0]);
		ArrayHelper.Resize(NumValues);

		// Create subkeys for the forwarding call
		TArray<void*> Addresses;
		Addresses.Reserve(InValues.Num());
		for (int32 i = 0; i < InValues.Num(); ++i)
		{
			Addresses.Emplace(ArrayHelper.GetRawPtr(i));
		}

		FPCGAttributeAccessorKeysGenericPtrs ArrayKeys{Addresses};

		return UnderlyingAccessor->SetRange<T>(InValues, /*Index=*/0, ArrayKeys, Flags);
	}

private:
	const FArrayProperty* Property = nullptr;
	TUniquePtr<IPCGAttributeAccessor> UnderlyingAccessor;
};

namespace PCGContainerAccessorHelpers
{
	TUniquePtr<IPCGAttributeAccessor> MakeContainerAccessor(TConstArrayView<const FProperty*> PropertyChain);
}