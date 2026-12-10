// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/IsPointer.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
 * Traits class which tests if a type is a pointer.
 */
template <typename T>
struct UE_DEPRECATED(6.0, "TIsPointer has been deprecated, please use std::is_pointer or the UE::CPointer concept instead.") TIsPointer
{
	enum { Value = false };
};

template <typename T> struct UE_DEPRECATED(6.0, "TIsPointer has been deprecated, please use std::is_pointer or the UE::CPointer concept instead.") TIsPointer<T*> { enum { Value = true }; };

PRAGMA_DISABLE_DEPRECATION_WARNINGS
template <typename T> struct UE_DEPRECATED(6.0, "TIsPointer has been deprecated, please use std::is_pointer or the UE::CPointer concept instead.") TIsPointer<const          T> { enum { Value = TIsPointer<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsPointer has been deprecated, please use std::is_pointer or the UE::CPointer concept instead.") TIsPointer<      volatile T> { enum { Value = TIsPointer<T>::Value }; };
template <typename T> struct UE_DEPRECATED(6.0, "TIsPointer has been deprecated, please use std::is_pointer or the UE::CPointer concept instead.") TIsPointer<const volatile T> { enum { Value = TIsPointer<T>::Value }; };
PRAGMA_ENABLE_DEPRECATION_WARNINGS
