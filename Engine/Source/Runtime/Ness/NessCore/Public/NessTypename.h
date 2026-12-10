// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessReflectLeaf.h"
#include "NessTypes.h"
#include <string_view>

namespace Ness 
{

// Trait that defines DeclName, BindName and template Parameters that's part of the typename
//
// Also defines RangeBindName, used when otherwise nameless ranges are captured in Parameters, 
// e.g. UE TPair<int, FString> need a different bind name than TPair<int, TArray<char8_t>>
//
// At least one of DeclName, BindName or RangeBindName should exist and be a constexpr std::string_view
// Template parameters are captured as using Parameters = std::tuple<T>;
template<typename T>
struct TTypename;

template<class Typename>
concept ParametricName = requires { typename Typename::Parameters; };

template<class Typename>
concept ExplicitBindName = requires { Typename::BindName; };

////////////////////////////////////////////////////////////////////////////////////////////////

template<ELeafType Type, ELeafWidth Width>
constexpr std::string_view IllegalArithmetic()
{
	static_assert((int)Type + (int)Width == -1, "Illegal ELeafType/ELeafWidth combination");
	return "ERR";
}

template<ELeafType Type, ELeafWidth Width>
constexpr std::string_view ArithmeticName = IllegalArithmetic<Type, Width>();

template<> inline constexpr std::string_view ArithmeticName<ELeafType::Bool, ELeafWidth::B8>		= "bool";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::IntS, ELeafWidth::B8>		= "i8";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::IntS, ELeafWidth::B16>		= "i16";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::IntS, ELeafWidth::B32>		= "i32";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::IntS, ELeafWidth::B64>		= "i64";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::IntU, ELeafWidth::B8>		= "u8";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::IntU, ELeafWidth::B16>		= "u16";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::IntU, ELeafWidth::B32>		= "u32";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::IntU, ELeafWidth::B64>		= "u64";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Float, ELeafWidth::B32>		= "f32";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Float, ELeafWidth::B64>		= "f64";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Hex, ELeafWidth::B8>			= "hex8";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Hex, ELeafWidth::B16>		= "hex16";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Hex, ELeafWidth::B32>		= "hex32";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Hex, ELeafWidth::B64>		= "hex64";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Unicode, ELeafWidth::B8>		= "utf8";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Unicode, ELeafWidth::B16>	= "utf16";
template<> inline constexpr std::string_view ArithmeticName<ELeafType::Unicode, ELeafWidth::B32>	= "utf32";

template<Arithmetic T>
struct TTypename<T>
{
	inline static constexpr FUnpackedLeafType Leaf = ReflectArithmetic<T>;
	inline static constexpr std::string_view DeclName = ArithmeticName<Leaf.Type, Leaf.Width>;
	inline static constexpr std::string_view Namespace;
};

////////////////////////////////////////////////////////////////////////////////////////////////

// Register bind typename suffix for template parameters type-erased in the declared name
//
// TTypename<T>::BindName and DeclName share template parameters. Parameters controlling
// pure runtime concerns are omitted, like allocator or thread-safety. Instead they append
// a suffix to the base bind name to form a unique typename for in-memory serialization. 
template<typename T>
struct TBindParameterSuffix;

template<typename T>
constexpr std::string_view BindParameterSuffix = TBindParameterSuffix<T>::Value;

// Allows omitting suffix for default types of template parameters
struct FOmitParameterSuffix { inline static constexpr std::string_view Value{}; };

//////////////////////////////////////////////////////////////////////////

struct FDecimalTypename{};

// Template integral constant for parametric types printed with decimals, similar to std::integral_constant<uint64, N>
template<uint64 N>
struct TDecimalTypename : FDecimalTypename { static constexpr uint64 Value = N; };

template<typename T>
concept DecimalTypename = std::is_base_of_v<FDecimalTypename, T>;

} // namespace Ness