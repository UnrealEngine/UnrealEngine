// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

struct FInstancedStruct;
template <typename T> struct TInstancedStruct;

namespace UE::Private::InstancedStruct
{
	template <typename T>
	inline constexpr bool TIsInstancedStruct_V = false;

	template <>
	inline constexpr bool TIsInstancedStruct_V<const volatile FInstancedStruct> = true;

	template <typename T>
	inline constexpr bool TIsInstancedStruct_V<const volatile TInstancedStruct<T>> = true;

	template <typename T>
	concept CInstancedStructImpl = TIsInstancedStruct_V<T>;
}

namespace UE
{
	/**
	 * Concept which describes a FInstancedStruct or TInstancedStruct.
	 */
	template <typename T>
	concept CInstancedStruct = UE::Private::InstancedStruct::CInstancedStructImpl<const volatile T>;
}
