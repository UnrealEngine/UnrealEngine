// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/RemoveReference.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
 * TRemoveReference<type> will remove any references from a type.
 */
template <typename T> struct UE_DEPRECATED(6.0, "TRemoveReference has been deprecated, please use std::remove_reference instead.") TRemoveReference      { typedef T Type; };
template <typename T> struct UE_DEPRECATED(6.0, "TRemoveReference has been deprecated, please use std::remove_reference instead.") TRemoveReference<T& > { typedef T Type; };
template <typename T> struct UE_DEPRECATED(6.0, "TRemoveReference has been deprecated, please use std::remove_reference instead.") TRemoveReference<T&&> { typedef T Type; };
