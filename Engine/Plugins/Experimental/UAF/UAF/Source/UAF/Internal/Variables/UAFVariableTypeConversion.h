// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/PropertyBag.h"

struct FAnimNextParamType;

// Note: Currently these are implemented in UAFInstanceVariableContainer.cpp to reuse locals.
namespace UE::UAF::Private
{
	// Converts a variable value between compatible bag types (numerics, bool, byte, enum,
	// name, string and arrays thereof) with property-bag getter semantics; returns
	// TypeMismatch for unsupported combinations. OutResult must point at valid,
	// initialized storage of the destination type.
	EPropertyBagResult GetVariableFromMismatchedType(const FProperty* InProperty, const FAnimNextParamType& InSrcType, const FAnimNextParamType& InDestType, const uint8* InAddress, uint8* OutResult, const FProperty* InDestProperty = nullptr);

	// Copies a value from one property into another, converting it if possible & needed. Numbers and bools that a variable can't
	// hold (e.g. int8, bitfield bools) convert by value with the same rules. Returns false if the pair can't be converted.
	// Used by all binding systems: sub-property / function bindings / variable writes
	bool CopyPropertyValueCoerced(const FProperty* InSrcProperty, const void* InSrcAddress, const FProperty* InDestProperty, void* OutDestAddress);
}
