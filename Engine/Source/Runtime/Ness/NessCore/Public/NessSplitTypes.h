// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessTypes.h"
#include <tuple>

namespace Ness
{

// Both the declared name and bind name of a struct
// 
// A single struct declaration can bind to several different in-memory representations / data-structures
//
// The decl name is abstract and type-erases (lowers) runtime concerns. It's used for persistent serialization.
// The bind name is concrete and uniquely identifies a data structure. It's used for in-memory serialization.
//
// E.g. Weak and strong references can be saved identically if the strong / weak semantics is considered a runtime detail
//      Typed references can be type-erased into untyped references
//		Template parameters like thread-safety mode or inline buffer size that should not persisted
//
// Note that ranges (containers) are type-erased entirely, e.g. UE FString, TArray<char8_t>, TArray<char, TInlineAllocator<64>>
// all map to a UTF8 range and the runtime can change container without impacting saved format.
//
// When there is only one runtime representation the Bind name and Decl name are usually the same
struct FSplitType
{
	FType		BindType;
	FType		DeclType;

	bool IsLowered() const { return BindType != DeclType; }
};

// FStructId statically known to share FBindId and FDeclId, i.e. not lowered
struct FDualStructId : FStructId
{
	explicit FDualStructId(FStructId In) : FStructId(In) {}

	operator FBindId() const { return {Idx}; }
	operator FDeclId() const { return {Idx}; }
};

// Indexed FSplitType
struct FSplitStructId
{
	FSplitStructId() = default;
	FSplitStructId(FDualStructId Dual) : BindId(Dual), DeclId(Dual) {}
	FSplitStructId(FBindId B, FDeclId D) : BindId(B), DeclId(D) {}

	FBindId					BindId;
	FDeclId					DeclId;

	bool					IsLowered() const { return BindId != DeclId; }
};

// Helps raise lowered FDeclId by seeing which FBindId a particular named member has
struct FInnerStruct
{
	FMemberId				Name; // Of outer Range or Struct
	FBindId					Id;
};

// FType with template parameters
template<typename... Ts>
struct TType : FType
{
	using Parameters = std::tuple<Ts...>;
};

// FSplitType with template parameters
template<typename... Ts>
struct TSplitType : FSplitType
{
	using Parameters = std::tuple<Ts...>;
};

} // namespace Ness
