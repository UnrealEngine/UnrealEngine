// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBindCpp.h"
#include "NessBuild.h"
#include "NessLoadMember.h"
#include "NessSave.h"
#include "Concepts/SameAs.h"
#include "Delegates/IntegerSequence.h"

namespace Ness
{

// Saves T as a dynamic struct using one binding per Kind
//
// @param Kind  a contiguous enum, enumerators [0, Num) are used
// @param Base  an ICustomBinding with three static functions:
//              static bool Diff(const T&, const T&, const FBindContext&);
//              static Kind GetKind(const T&);
//              template<Kind> static FDualStructId IndexId(); // Alternate id the dynamic struct is saved as
template<class T, Enumeration Kind, class Base, uint32 Num = static_cast<uint32>(Kind::Count)>
struct TChoiceBinding : Base
{
	static_assert(std::is_base_of_v<ICustomBinding, Base>, "The base of a choice binding must derive from ICustomBinding");
	static_assert(requires (const T& Src) { { Base::GetKind(Src) } -> ::UE::CSameAs<Kind>; }, "The base of a choice binding must have a static GetKind(const T&) that returns the enum");

	using Type = T;
	static constexpr EMemberPresence Occupancy = EMemberPresence::RequireAll;

	const FMemberId		MemberIds[1];
	FBindId				ChoiceIds[Num];	// Id of the struct that each kind is saved as

	template<class Ids>
	explicit TChoiceBinding(TCustomSpecifier<Ids, 1>& Spec)
	: MemberIds{Ids::IndexMember("Value")}
	{
		Spec.Members[0] = SpecDynamicStruct;

		[this]<uint32... Is>(TIntegerSequence<uint32, Is...>)
		{
			((ChoiceIds[Is] = Base::template IndexId<static_cast<Kind>(Is)>()), ...);
		}(TMakeIntegerSequence<uint32, Num>{});
	}

	void Save(FMemberBuilder& Dst, const T& Src, const T* Default, const FSaveContext& Ctx) const
	{
		const uint32 Idx = static_cast<uint32>(Base::GetKind(Src));
		checkf(Idx < Num, TEXT("Enumerator %u isn't among the first %u and can't be saved"), Idx, Num);
		Dst.AddStruct(MemberIds[0], ChoiceIds[Idx], SaveStruct(&Src, ChoiceIds[Idx], Ctx));
	}

	void Load(T& Dst, FStructLoadView Src, ECustomLoadMethod Method) const
	{
		if (Method == ECustomLoadMethod::Construct)
		{
			::new (&Dst) T();
		}
		LoadSoleStruct(&Dst, Src);
	}
};

} // namespace Ness