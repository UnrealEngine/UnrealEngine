// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessTypes.h"
#include <type_traits>

namespace Ness
{

// Save T as an Enum with sizeof(T) width, T must convert to/from Enum and be bitwise compatible with its value
template<class T>
struct TEnumProxy {};

template<class T>
concept EnumProxy = std::is_class_v<T> && requires { typename TEnumProxy<T>::Enum; };

// Enum or enum proxy, whose leaves are saved with an enum id
template<class T>
concept EnumLeaf = Enumeration<T> || EnumProxy<T>;

template<class T>
concept LeafType = Arithmetic<T> || EnumLeaf<T>;

//////////////////////////////////////////////////////////////////////////

// Can be specialized to reject enums that must not be saved as leaves of their own size
template<EnumLeaf T>
inline constexpr FUnpackedLeafType ReflectEnum = { ELeafType::Enum, LeafWidth<sizeof(T)> };

template<typename T>
constexpr FUnpackedLeafType IllegalLeaf()
{
	static_assert(!sizeof(T), "Unsupported leaf type");
	return { ELeafType::Bool,	ELeafWidth::B8 };
}

template<Arithmetic T>
inline constexpr FUnpackedLeafType ReflectArithmetic = IllegalLeaf<T>;

template<> inline constexpr FUnpackedLeafType ReflectArithmetic<bool>		= { ELeafType::Bool,	ELeafWidth::B8 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<int8>		= { ELeafType::IntS,	ELeafWidth::B8 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<int16>		= { ELeafType::IntS,	ELeafWidth::B16 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<int32>		= { ELeafType::IntS,	ELeafWidth::B32 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<int64>		= { ELeafType::IntS,	ELeafWidth::B64 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<uint8>		= { ELeafType::IntU,	ELeafWidth::B8 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<uint16>		= { ELeafType::IntU,	ELeafWidth::B16 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<uint32>		= { ELeafType::IntU,	ELeafWidth::B32 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<uint64>		= { ELeafType::IntU,	ELeafWidth::B64 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<float>		= { ELeafType::Float,	ELeafWidth::B32 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<double>		= { ELeafType::Float,	ELeafWidth::B64 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<char>		= { ELeafType::Unicode,	ELeafWidth::B8 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<char8_t>	= { ELeafType::Unicode,	ELeafWidth::B8 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<char16_t>	= { ELeafType::Unicode,	ELeafWidth::B16 };
template<> inline constexpr FUnpackedLeafType ReflectArithmetic<char32_t>	= { ELeafType::Unicode,	ELeafWidth::B32 };

template<Arithmetic T>
inline constexpr FUnpackedLeafType MakeLeafType() { return ReflectArithmetic<T>; }

template<EnumLeaf T>
inline constexpr FUnpackedLeafType MakeLeafType()
{
	static_assert(std::is_trivially_copyable_v<T>, "Enum proxies are saved and loaded bitwise");
	return ReflectEnum<T>;
}

template<typename T>
inline constexpr FUnpackedLeafType ReflectLeaf = MakeLeafType<T>();

template<typename T>
inline constexpr FMemberType ReflectInnermostType() requires (!LeafType<T> && (std::is_class_v<T> || std::is_array_v<T>))
{
	return DefaultStructType;
}

template<LeafType T>
inline constexpr FMemberType ReflectInnermostType()
{
	return ReflectLeaf<T>.Pack();
}

} // namespace Ness