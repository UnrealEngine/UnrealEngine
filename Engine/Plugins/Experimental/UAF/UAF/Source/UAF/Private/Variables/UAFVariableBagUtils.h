// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Function.h"

struct FAnimNextParamType;

namespace UE::UAF::Private
{

// Shared read mechanics for Input and Output bags; storage selection stays with each context.
EPropertyBagResult CopyValueFromBagSlot(
	const FInstancedPropertyBag& InBag,
	int32 InVariableIndex,
	const FAnimNextParamType& InType,
	TArrayView<uint8> OutValue,
	const FProperty* InDestProperty = nullptr);
EPropertyBagResult GetBagSlotView(
	const FInstancedPropertyBag& InBag,
	int32 InVariableIndex,
	const FAnimNextParamType& InType,
	TArrayView<uint8>& OutView);
EPropertyBagResult ReadValueFromBagSlot(
	const FInstancedPropertyBag& InBag,
	int32 InVariableIndex,
	const FAnimNextParamType& InType,
	TFunctionRef<void(TConstArrayView<uint8>)> InFunction);
int32 FindVariableIndex(const FInstancedPropertyBag& InBag, FName InName);

} // namespace UE::UAF::Private
