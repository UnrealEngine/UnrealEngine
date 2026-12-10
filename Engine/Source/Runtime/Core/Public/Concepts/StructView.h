// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

struct FStructView;
struct FConstStructView;
template <typename T> struct TStructView;
template <typename T> struct TConstStructView;

namespace UE::Private::StructView
{
	template <typename T>
	inline constexpr bool TIsStructView_V = false;

	template <>
	inline constexpr bool TIsStructView_V<const volatile FStructView> = true;

	template <>
	inline constexpr bool TIsStructView_V<const volatile FConstStructView> = true;

	template <typename T>
	inline constexpr bool TIsStructView_V<const volatile TStructView<T>> = true;

	template <typename T>
	inline constexpr bool TIsStructView_V<const volatile TConstStructView<T>> = true;

	template <typename T>
	concept CStructViewImpl = TIsStructView_V<T>;
}

namespace UE
{
	/**
	 * Concept which describes a F[Const]StructView or T[Const]StructView.
	 */
	template <typename T>
	concept CStructView = UE::Private::StructView::CStructViewImpl<const volatile T>;
}
