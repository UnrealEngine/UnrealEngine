// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// This is separate from Templates/RemoveExtent.h so that it can be included from
// UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0 blocks without triggering the header deprecation warning.
// Do not include this header directly.

/**
 * Removes one dimension of extents from an array type.
 */
template <typename T>           struct UE_DEPRECATED(6.0, "TRemoveExtent has been deprecated, please use std::remove_extent instead.") TRemoveExtent       { typedef T Type; };
template <typename T>           struct UE_DEPRECATED(6.0, "TRemoveExtent has been deprecated, please use std::remove_extent instead.") TRemoveExtent<T[]>  { typedef T Type; };
template <typename T, uint32 N> struct UE_DEPRECATED(6.0, "TRemoveExtent has been deprecated, please use std::remove_extent instead.") TRemoveExtent<T[N]> { typedef T Type; };
