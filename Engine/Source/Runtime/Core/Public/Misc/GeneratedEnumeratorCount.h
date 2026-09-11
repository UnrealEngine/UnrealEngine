// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/ScopedEnum.h"
#include "CoreTypes.h"

namespace UE::Private::EnumeratorCount
{
	// Implementation constraint to prevent excessive compiler recursion - increase this if you need more.
	constexpr uint32 MaxEnumeratorValue = 64;

	template <typename EnumType, EnumType E = (EnumType)0>
	constexpr uint32 CalculateEnumeratorCount()
	{
		// Implementation:
		//
		// Starting with a value of zero, construct a function signature with that value
		// as an enumerator of the specified type.  Stringify the function signature and
		// then look for a valid identifier.  If it is valid, increment the value and try
		// again.  If it's not valid, we've passed the last named enumerator, and the
		// current value is the enumerator count.

		constexpr auto EnumeratorValue = (__underlying_type(EnumType))E;

		// Return the MaxEnumeratorValue - the caller can static_assert, but we can't here because
		// it always will.
		if constexpr (EnumeratorValue > MaxEnumeratorValue)
		{
			return MaxEnumeratorValue;
		}
		else
		{
#ifdef _MSC_VER
			const char* FuncName = __FUNCSIG__;
#else
			const char* FuncName = __PRETTY_FUNCTION__;
#endif

			// On Clang, the function name is formatted something like:
			//  Valid:    "const char *UE::Private::EnumeratorCount::CalculateEnumeratorCount() [EnumType = EMyEnum, e = EMyEnum::Enumerator]"
			//  Invalid:  "const char *UE::Private::EnumeratorCount::CalculateEnumeratorCount() [EnumType = EMyEnum, e = (EMyEnum)0x123]"
			//
			// On MSVC, the function name is formatted something like:
			//   Valid:   "const char *__cdecl UE::Private::EnumeratorCount::CalculateEnumeratorCount<enum EMyEnum,EMyEnum::Enumerator>(void)"
			//   Invalid: "const char *__cdecl UE::Private::EnumeratorCount::CalculateEnumeratorCount<enum EMyEnum,(enum EMyEnum)0x123>(void)"
			//
			// A closed parenthesis followed by a digit is only possible if the enumerator is invalid, so we can search for that in both cases.

			char LastCh = 0;
			for (;;)
			{
				char Ch = *FuncName++;
				if (!Ch)
				{
					return UE::Private::EnumeratorCount::CalculateEnumeratorCount<EnumType, (EnumType)(EnumeratorValue + 1)>();
				}

				if (Ch >= '0' && Ch <= '9' && LastCh == ')')
				{
					return EnumeratorValue;
				}
				LastCh = Ch;
			}
		}
	}

	template <typename EnumType>
	constexpr uint32 GetGeneratedEnumeratorCount()
	{
		constexpr uint32 Result = CalculateEnumeratorCount<EnumType, (EnumType)0>();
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
	// - Only implemented for scoped enums (enum classes) because of Clang's implementation (would work on MSVC).
	// - Clang doesn't properly resolve enums inside a template, e.g. TOuter<T>::EInner, so such enums will
	//   always return 0.
	//
	template <UE::CScopedEnum T>
	inline constexpr uint32 GeneratedEnumeratorCount = UE::Private::EnumeratorCount::GetGeneratedEnumeratorCount<T>();
}
