// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

namespace UE
{
	/**
	 * Unary function object which dereferences its argument, i.e. returns *Val.
	 *
	 * Useful as a projection for algorithms over ranges of pointers, so that they operate on the pointed-to
	 * objects instead of the pointers themselves, e.g. Algo::SortBy(ArrayOfPointers, UE::Dereference);
	 *
	 * TDereference<void> deduces the argument type and perfect-forwards it to operator*, preserving its value category.
	 * The result is whatever operator* returns, so dereferencing a temporary may yield a reference into that temporary,
	 * which is only valid until the end of the full-expression.
	 */
	template <typename T = void>
	struct TDereference
	{
		[[nodiscard]] UE_REWRITE constexpr decltype(auto) operator()(const T& Val) const
		{
			return *Val;
		}
	};

	template <>
	struct TDereference<void>
	{
		template <typename T>
		[[nodiscard]] UE_REWRITE constexpr decltype(auto) operator()(T&& Val) const
		{
			return *(T&&)Val;
		}
	};

	/**
	 * An instance of TDereference<void>.  To dereference via a specific argument type, use TDereference<T>{} directly.
	 */
	inline constexpr TDereference<> Dereference;
}
