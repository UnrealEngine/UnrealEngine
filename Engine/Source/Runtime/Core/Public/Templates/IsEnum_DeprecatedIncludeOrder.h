// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/IsEnum.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

template <typename T>
struct UE_DEPRECATED(6.0, "TIsEnum has been deprecated, please use std::is_enum or the UE::CEnum concept instead.") TIsEnum
{
	enum { Value = __is_enum(T) };
};
