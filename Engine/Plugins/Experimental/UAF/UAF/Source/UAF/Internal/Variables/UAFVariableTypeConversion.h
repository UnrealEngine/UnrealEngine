// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/PropertyBag.h"

struct FAnimNextParamType;

namespace UE::UAF::Private
{
	// Converts a variable value between compatible bag types (numerics, bool, byte, enum,
	// name, string and arrays thereof) with property-bag getter semantics; returns
	// TypeMismatch for unsupported combinations. OutResult must point at valid,
	// initialized storage of the destination type.
	EPropertyBagResult GetVariableFromMismatchedType(const FProperty* InProperty, const FAnimNextParamType& InSrcType, const FAnimNextParamType& InDestType, const uint8* InAddress, uint8* OutResult);
}
