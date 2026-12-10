// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "QueryEngine/NessBlob.h"
#include "QueryEngine/QueryHandle.h"

#include "Containers/Array.h"
#include "Delegates/IntegerSequence.h"
#include "HAL/Platform.h"
#include "NessLoadMember.h"
#include "NessSaveMember.h"
#include "NessSpecify.h"
#include "Templates/Tuple.h"

#include <string_view>
#include <tuple>

// The input arguments of a query, as one struct that Ness can save. Made from the query's signature.
template <typename... Ts>
struct TQueryArguments
{
	TTuple<Ts...> Values;
};

// One member per argument, named by its position.
template <typename... Ts>
struct TQueryArgumentsNessBinding : Ness::ICustomBinding
{
	using Type = TQueryArguments<Ts...>;
	static constexpr uint32 N = sizeof...(Ts);

	const Ness::FMemberId MemberIds[N];
	const TTuple<Ness::TMemberSerializer<Ts>...> Serializers;

	template <class Ids>
	TQueryArgumentsNessBinding(Ness::TCustomSpecifier<Ids, N>& Spec)
		: TQueryArgumentsNessBinding(Spec, TMakeIntegerSequence<uint32, sizeof...(Ts)>())
	{
	}

	template <class Ids, uint32... Indices>
	TQueryArgumentsNessBinding(Ness::TCustomSpecifier<Ids, N>& Spec, TIntegerSequence<uint32, Indices...>)
		: MemberIds{Ids::IndexNumeral(static_cast<uint16>(Indices))...}
		, Serializers(Ness::TMemberSerializer<Ts>(Spec, MakeArrayView({MemberIds[Indices]}))...)
	{
		Spec.SetMembers(Serializers.template Get<Indices>().SpecMember()...);
	}

	void Save(Ness::FMemberBuilder& Dst, const Type& Src, const Type* Default, const Ness::FSaveContext& Context) const
	{
		SaveMembers(Dst, Src, Context, TMakeIntegerSequence<uint32, sizeof...(Ts)>());
	}

	void Load(Type& Dst, Ness::FStructLoadView Src, Ness::ECustomLoadMethod Method) const
	{
		Ness::FMemberLoader Members(Src);
		LoadMembers(Dst, Members, Method, TMakeIntegerSequence<uint32, sizeof...(Ts)>());
	}

	template <typename TContext>
	bool Diff(const Type& A, const Type& B, TContext& Context) const
	{
		return DiffMembers(A, B, Context, TMakeIntegerSequence<uint32, sizeof...(Ts)>());
	}

private:
	template <uint32... Indices>
	void SaveMembers(Ness::FMemberBuilder& Dst, const Type& Src, const Ness::FSaveContext& Context, TIntegerSequence<uint32, Indices...>) const
	{
		(Dst.Add(MemberIds[Indices], Serializers.template Get<Indices>().SaveMember(Src.Values.template Get<Indices>(), Context)), ...);
	}

	template <uint32... Indices>
	void LoadMembers(Type& Dst, Ness::FMemberLoader& Members, Ness::ECustomLoadMethod Method, TIntegerSequence<uint32, Indices...>) const
	{
		if (Method == Ness::ECustomLoadMethod::Construct)
		{
			(Serializers.template Get<Indices>().ConstructAndLoadMember(&Dst.Values.template Get<Indices>(), Members), ...);
		}
		else
		{
			(Serializers.template Get<Indices>().LoadMember(Dst.Values.template Get<Indices>(), Members), ...);
		}
	}

	template <typename TContext, uint32... Indices>
	bool DiffMembers(const Type& A, const Type& B, TContext& Context, TIntegerSequence<uint32, Indices...>) const
	{
		return (Serializers.template Get<Indices>().DiffMember(A.Values.template Get<Indices>(), B.Values.template Get<Indices>(), MemberIds[Indices], Context) || ...);
	}
};

namespace Ness
{
template <typename... Ts>
struct TTypename<TQueryArguments<Ts...>>
{
	inline static constexpr std::string_view DeclName = "QueryArguments";
	using Parameters = std::tuple<Ts...>;
};
template <typename... Ts> struct TOccupancyOf<TQueryArguments<Ts...>> : FRequireAll {};
template <typename... Ts> struct TCustomBind<TQueryArguments<Ts...>> { using Type = TQueryArgumentsNessBinding<Ts...>; };
} // namespace Ness

// The arguments' own types are bound before the struct that holds them.
template <typename... Ts>
struct TBindNessMember<TQueryArguments<Ts...>>
{
	static void Bind()
	{
		(TBindNessMember<Ts>::Bind(), ...);
		Ness::BindCustomStructOnce<TQueryArguments<Ts...>, TQueryArgumentsNessBinding<Ts...>, FNessRuntime>();
	}
};
