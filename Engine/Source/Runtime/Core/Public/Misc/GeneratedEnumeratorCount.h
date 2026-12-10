// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/ScopedEnum.h"
#include "CoreTypes.h"

namespace UE::Private::EnumeratorCount
{
	// Implementation constraint to bound the search - increase this if you need more, but see the caveat below.
	//
	// The search costs O(log N) in the number of enumerators rather than O(MaxEnumeratorValue), so raising
	// this is nearly free for typical enums.  It cannot be removed altogether though:
	//
	// - A value cast beyond the range of the enum's underlying type wraps.  For a signed type it wraps to a
	//   negative value, which IsNamedEnumerator correctly reports as unnamed, so the search still terminates
	//   - but only because the walk accepts the minus sign.  For an unsigned type it can wrap back onto a
	//   named enumerator instead, and the search would never terminate.  128 keeps that harmless: it is in
	//   range of a uint8 underlying type, so only an enum with more enumerators than this bound allows can
	//   reach the wrap, and such an enum is rejected anyway.  Going higher means also clamping the probe to
	//   the underlying type's maximum.
	//
	// - A flags enum names the powers of two, which is exactly the sequence the search probes, so it would
	//   run to the top of the underlying type before finding an unnamed value.
	constexpr uint32 MaxEnumeratorValue = 128;

	// True if E is a named enumerator of EnumType, false if it is merely a value cast to that type.
	//
	// Implementation:
	//
	// Construct a function signature with the value as an enumerator of the specified type.
	// Stringify the function signature and then examine how the value was printed.
	//
	// On Clang, the function name is formatted something like:
	//  Valid:    "bool UE::Private::EnumeratorCount::IsNamedEnumerator() [EnumType = EMyEnum, E = EMyEnum::Enumerator]"
	//  Invalid:  "bool UE::Private::EnumeratorCount::IsNamedEnumerator() [EnumType = EMyEnum, E = (EMyEnum)123]"
	//
	// On MSVC, the function name is formatted something like:
	//   Valid:   "bool __cdecl UE::Private::EnumeratorCount::IsNamedEnumerator<enum EMyEnum,EMyEnum::Enumerator>(void)"
	//   Invalid: "bool __cdecl UE::Private::EnumeratorCount::IsNamedEnumerator<enum EMyEnum,(enum EMyEnum)0x123>(void)"
	//
	// A closed parenthesis followed by a number is only possible if the enumerator is invalid.  Rather than
	// scan the whole signature looking for that, note that both compilers print the value immediately before
	// a fixed suffix, and that sizeof gives the signature length without any scanning at all.  So walk
	// backwards from the end over the printed value only, and test the character which precedes it.
	//
	// The walk cannot run off the front of the signature.  A named enumerator always stops it on the colon
	// of the scope resolution operator which qualifies it - even when the whole enumerator name is made of
	// characters which could be part of a number - and an unnamed one always stops it on the parenthesis.
	//
	// Only MSVC proper uses __FUNCSIG__ - Clang defines _MSC_VER when it is emulating MSVC but still emits
	// its own format, so it must be excluded.  Every other compiler uses __PRETTY_FUNCTION__, whose template
	// argument list is the last thing in the signature, as it is on Clang.  A compiler which formats the
	// signature differently will produce wrong counts rather than a compile error, which is what the unit
	// tests in GeneratedEnumeratorCountTest.cpp are there to catch.
	template <typename EnumType, EnumType E>
	constexpr bool IsNamedEnumerator()
	{
#if defined(_MSC_VER) && !defined(__clang__)
		const char* Sig = __FUNCSIG__;
		constexpr uint32 SigLen    = sizeof(__FUNCSIG__) - 1;
		constexpr uint32 SuffixLen = sizeof(">(void)") - 1;
#else
		const char* Sig = __PRETTY_FUNCTION__;
		constexpr uint32 SigLen    = sizeof(__PRETTY_FUNCTION__) - 1;
		constexpr uint32 SuffixLen = sizeof("]") - 1;
#endif

		uint32 Index = SigLen - SuffixLen;
		while (Index > 0)
		{
			char Ch = Sig[Index - 1];

			// Clang prints the value in signed decimal and MSVC in hexadecimal, so accept either.  The minus
			// sign matters: the search probes values which can be out of range of the underlying type, and
			// Clang prints those as negative.  Without it the walk would stop on the sign and report the
			// value as named.  No identifier can contain a minus sign, so accepting it is safe.
			const bool bIsValueChar = (Ch >= '0' && Ch <= '9') || (Ch >= 'a' && Ch <= 'f') || (Ch >= 'A' && Ch <= 'F') || Ch == 'x' || Ch == 'X' || Ch == '-';
			if (!bIsValueChar)
			{
				return Ch != ')'; //-V547 - workaround for PVS false positive: "Expression 'Ch != ')'' is always true."
			}

			--Index;
		}

		return true;
	}

	// The first value which is not a named enumerator lies in (LoNamed, HiUnnamed], where LoNamed is known
	// to be named and HiUnnamed is known not to be.  Halve the range until it is a single value.
	//
	// Every branch here must be guarded by if constexpr.  A recursive call which is merely unreachable
	// during constant evaluation is still odr-used, and so is still instantiated, which would defeat the
	// whole point of narrowing the search.
	template <typename EnumType, uint32 LoNamed, uint32 HiUnnamed>
	constexpr uint32 BisectEnumeratorCount()
	{
		if constexpr (HiUnnamed - LoNamed <= 1)
		{
			return HiUnnamed;
		}
		else
		{
			constexpr uint32 Mid = LoNamed + (HiUnnamed - LoNamed) / 2;
			if constexpr (IsNamedEnumerator<EnumType, (EnumType)Mid>())
			{
				return UE::Private::EnumeratorCount::BisectEnumeratorCount<EnumType, Mid, HiUnnamed>();
			}
			else
			{
				return UE::Private::EnumeratorCount::BisectEnumeratorCount<EnumType, LoNamed, Mid>();
			}
		}
	}

	// Double the probe value until an unnamed one is found, then bisect between the last named value and it.
	// This costs O(log N) name lookups rather than O(N), which matters because each one is a separate
	// template instantiation.
	template <typename EnumType, uint32 Probe>
	constexpr uint32 GallopEnumeratorCount()
	{
		// Give up and return a value greater than MaxEnumeratorValue - the caller can static_assert, but we
		// can't here because it always will.
		if constexpr (Probe > MaxEnumeratorValue)
		{
			return MaxEnumeratorValue + 1;
		}
		else if constexpr (IsNamedEnumerator<EnumType, (EnumType)Probe>())
		{
			return UE::Private::EnumeratorCount::GallopEnumeratorCount<EnumType, Probe * 2>();
		}
		else
		{
			return UE::Private::EnumeratorCount::BisectEnumeratorCount<EnumType, Probe / 2, Probe>();
		}
	}

	template <typename EnumType>
	constexpr uint32 CalculateEnumeratorCount()
	{
		if constexpr (!IsNamedEnumerator<EnumType, (EnumType)0>())
		{
			return 0;
		}
		else
		{
			return GallopEnumeratorCount<EnumType, 1>();
		}
	}

	template <typename EnumType>
	constexpr uint32 GetGeneratedEnumeratorCount()
	{
		constexpr uint32 Result = CalculateEnumeratorCount<EnumType>();
		// If this fails, it could be that your enum's maximum enumerator exceeds MaxEnumeratorValue and so this needs bumping.
		static_assert(Result < MaxEnumeratorValue, "Failed to find final enumerator");
		return Result;
	}
}

namespace UE
{
	// The number of enumerators in an enum, e.g.:
	//
	// enum class EMyEnum
	// {
	//     MyVal0,
	//     MyVal1,
	//     MyVal2,
	//     MyVal3,
	//     MyVal4
	// };
	//
	// static_assert(UE::GeneratedEnumeratorCount<EMyEnum> == 5);
	//
	// Limitations:
	// - Assumes that enumerators start at zero and increment without skipping or duplicating values.
	//   The search halves the range rather than walking it, so an enum which skips values may produce a
	//   count above the gap rather than below it.  The result is arbitrary either way.
	// - Only implemented for scoped enums (enum classes) because of Clang's implementation (would work on MSVC).
	// - Clang doesn't properly resolve enums inside a template, e.g. TOuter<T>::EInner, so such enums will
	//   always return 0.
	//
	template <UE::CScopedEnum T>
	inline constexpr uint32 GeneratedEnumeratorCount = UE::Private::EnumeratorCount::GetGeneratedEnumeratorCount<T>();
}
