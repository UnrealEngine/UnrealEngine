// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/IsPolymorphic.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
* Traits class which tests if a type is polymorphic (virtual).
*/
template <typename T>
struct UE_DEPRECATED(6.0, "TIsPolymorphic has been deprecated, please use std::is_polymorphic instead.") TIsPolymorphic
{
	enum { Value = __is_polymorphic(T) };
};
