// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessDeclare.h"
#include <type_traits>

namespace Ness
{

// Binds T as a range via an IItemRangeBinding or ILeafRangeBinding
template<typename T>
struct TRangeBind { using Type = void; };

// Binds T as a struct via an ICustomBinding
template<typename T>
struct TCustomBind { using Type = void; };

// Declare a native custom-bound type is already bound
template<typename T, class Runtime>
struct TExternallyBound : std::false_type {};

// Specialize to disable sparse serialization for T and save all members
template<typename T>
struct TOccupancyOf
{
	static constexpr EMemberPresence Value = EMemberPresence::AllowSparse;
};

// Occupancy util, e.g. template<> struct TOccupancyOf<FMyStruct> : FRequireAll {};
struct FRequireAll
{
	static constexpr EMemberPresence Value = EMemberPresence::RequireAll;
};

// Binds T as a static array
template <typename T>
struct TStaticArrayBind{};

// C array binding
template <typename T, std::size_t N>
struct TStaticArrayBind<T[N]>
{
    using ElementType = T;
    static constexpr std::size_t Extent = N;
};

} // namespace Ness