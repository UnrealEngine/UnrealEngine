// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

/**
 * UE::Begin, UE::End, UE::RBegin and UE::REnd are lightweight equivalents of std::begin, std::end, std::rbegin
 * and std::rend which avoid the need to include <iterator>.
 *
 * They deliberately do not support unqualified begin() and end() functions found via argument-dependent lookup,
 * as used by the 'using std::begin; begin(Range)' idiom, because that pattern depends on <iterator>.  Ranges are
 * expected to provide begin() and end() member functions instead.
 */

namespace UE
{
	/**
	 * Pointer-like reverse iterator type.
	 */
	template <typename T>
	struct TReversePointerIterator
	{
		// This iterator type only supports the minimal functionality needed to support
		// C++ ranged-for syntax.  For example, it does not provide post-increment ++ nor ==.

		/**
		 * Constructor for TReversePointerIterator.
		 *
		 * @param  InPtr  A pointer to the location after the element being referenced.
		 *
		 * @note  Like std::reverse_iterator, this points to one past the element being referenced.
		 *        Therefore, for an array of size N starting at P, the begin iterator should be
		 *        constructed at (P+N) and the end iterator should be constructed at P.
		 */
		constexpr explicit TReversePointerIterator(T* InPtr UE_LIFETIMEBOUND)
			: Ptr(InPtr)
		{
		}

		constexpr inline T& operator*() const
		{
			return *(Ptr - 1);
		}

		constexpr inline TReversePointerIterator& operator++()
		{
			--Ptr;
			return *this;
		}

		constexpr inline bool operator!=(const TReversePointerIterator& Rhs) const
		{
			return Ptr != Rhs.Ptr;
		}

	private:
		T* Ptr;
	};

	/**
	 * These call the range's begin(), end(), rbegin() and rend() member functions, or return pointers or
	 * TReversePointerIterators for arrays.  Unlike their std equivalents, ranges which specialize the std
	 * functions are not supported.
	 */

	template <typename RangeType>
	[[nodiscard]] UE_REWRITE constexpr auto Begin(RangeType& Range) -> decltype(Range.begin())
	{
		return Range.begin();
	}

	template <typename RangeType>
	[[nodiscard]] UE_REWRITE constexpr auto Begin(const RangeType& Range) -> decltype(Range.begin())
	{
		return Range.begin();
	}

	template <typename ElementType, SIZE_T N>
	[[nodiscard]] UE_REWRITE constexpr ElementType* Begin(ElementType (&Array UE_LIFETIMEBOUND)[N])
	{
		return Array;
	}

	template <typename RangeType>
	[[nodiscard]] UE_REWRITE constexpr auto End(RangeType& Range) -> decltype(Range.end())
	{
		return Range.end();
	}

	template <typename RangeType>
	[[nodiscard]] UE_REWRITE constexpr auto End(const RangeType& Range) -> decltype(Range.end())
	{
		return Range.end();
	}

	template <typename ElementType, SIZE_T N>
	[[nodiscard]] UE_REWRITE constexpr ElementType* End(ElementType (&Array UE_LIFETIMEBOUND)[N])
	{
		return Array + N;
	}

	template <typename RangeType>
	[[nodiscard]] UE_REWRITE constexpr auto RBegin(RangeType& Range) -> decltype(Range.rbegin())
	{
		return Range.rbegin();
	}

	template <typename RangeType>
	[[nodiscard]] UE_REWRITE constexpr auto RBegin(const RangeType& Range) -> decltype(Range.rbegin())
	{
		return Range.rbegin();
	}

	template <typename ElementType, SIZE_T N>
	[[nodiscard]] UE_REWRITE constexpr TReversePointerIterator<ElementType> RBegin(ElementType (&Array UE_LIFETIMEBOUND)[N])
	{
		return TReversePointerIterator<ElementType>(Array + N);
	}

	template <typename RangeType>
	[[nodiscard]] UE_REWRITE constexpr auto REnd(RangeType& Range) -> decltype(Range.rend())
	{
		return Range.rend();
	}

	template <typename RangeType>
	[[nodiscard]] UE_REWRITE constexpr auto REnd(const RangeType& Range) -> decltype(Range.rend())
	{
		return Range.rend();
	}

	template <typename ElementType, SIZE_T N>
	[[nodiscard]] UE_REWRITE constexpr TReversePointerIterator<ElementType> REnd(ElementType (&Array UE_LIFETIMEBOUND)[N])
	{
		return TReversePointerIterator<ElementType>(Array);
	}
}
