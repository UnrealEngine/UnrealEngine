// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include <type_traits>

UE_DEPRECATED_HEADER(5.8, "Templates/IsMemberPointer.h has been deprecated, please use <type_traits> and std::is_member_pointer instead.")

/**
 * Traits class which tests if a type is a pointer to member (data member or member function).
 */
template <typename T>
struct UE_DEPRECATED(5.8, "TIsMemberPointer has been deprecated, please use std::is_member_pointer instead.") TIsMemberPointer
{
	enum { Value = false };
};

template <typename T, typename U> struct UE_DEPRECATED(5.8, "TIsMemberPointer has been deprecated, please use std::is_member_pointer instead.") TIsMemberPointer<T U::*> { enum { Value = true }; };

template <typename T> struct UE_DEPRECATED(5.8, "TIsMemberPointer has been deprecated, please use std::is_member_pointer instead.") TIsMemberPointer<const          T> { enum { Value = std::is_pointer_v<T> }; };
template <typename T> struct UE_DEPRECATED(5.8, "TIsMemberPointer has been deprecated, please use std::is_member_pointer instead.") TIsMemberPointer<      volatile T> { enum { Value = std::is_pointer_v<T> }; };
template <typename T> struct UE_DEPRECATED(5.8, "TIsMemberPointer has been deprecated, please use std::is_member_pointer instead.") TIsMemberPointer<const volatile T> { enum { Value = std::is_pointer_v<T> }; };

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Templates/IsPointer_DeprecatedIncludeOrder.h"
#endif
