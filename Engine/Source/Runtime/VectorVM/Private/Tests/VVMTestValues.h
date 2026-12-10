// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VVMTestConfig.h"

#if WITH_VECTORVM_TESTS

#include "CoreMinimal.h"

namespace VVMTest
{

/** Value domains for op inputs. Each keeps the op inside the range where its semantics are well defined. */
enum class EValueKind : uint8
{
	Float,
	Positive,
	Unit,
	NonZero,
	Exponent,
	Angle,
	Tangent,
	Int,
	Shift,
	Bool,
};

/** Deterministic value of input Operand for Instance; different operands walk the set with different strides. */
uint32 MakeValue(EValueKind Kind, int32 Operand, int32 Instance);

TArray<uint32> MakeColumn(EValueKind Kind, int32 Operand, int32 NumInstances);

bool IsIntKind(EValueKind Kind);

} // namespace VVMTest

#endif // WITH_VECTORVM_TESTS
