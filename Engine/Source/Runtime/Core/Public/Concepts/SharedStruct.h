// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

struct FSharedStruct;
struct FConstSharedStruct;
template <typename T> struct TSharedStruct;
template <typename T> struct TConstSharedStruct;

namespace UE::Private::SharedStruct
{
	template <typename T>
	inline constexpr bool TIsSharedStruct_V = false;

	template <>
	inline constexpr bool TIsSharedStruct_V<const volatile FSharedStruct> = true;

	template <>
	inline constexpr bool TIsSharedStruct_V<const volatile FConstSharedStruct> = true;

	template <typename T>
	inline constexpr bool TIsSharedStruct_V<const volatile TSharedStruct<T>> = true;

	template <typename T>
	inline constexpr bool TIsSharedStruct_V<const volatile TConstSharedStruct<T>> = true;

	template <typename T>
	concept CSharedStructImpl = TIsSharedStruct_V<T>;
}

namespace UE
{
	/**
	 * Concept which describes a F[Const]SharedStruct or T[Const]SharedStruct.
	 */
	template <typename T>
	concept CSharedStruct = UE::Private::SharedStruct::CSharedStructImpl<const volatile T>;
}
