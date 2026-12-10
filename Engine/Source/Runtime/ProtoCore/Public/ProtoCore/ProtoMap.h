// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// Case-sensitive key functions for protobuf map<string, V> fields.
//
// TMap<FString, V> hashes and compares FString keys case-insensitively, but protobuf map keys are
// byte strings: "A" and "a" are different keys. Generated code declares string-keyed maps as
// TMap<FString, V, FDefaultSetAllocator, TProtoStringMapKeyFuncs<V>> so both keys survive a parse.
template <typename ValueType>
struct TProtoStringMapKeyFuncs : BaseKeyFuncs<TPair<FString, ValueType>, FString, /*bInAllowDuplicateKeys*/ false>
{
	using KeyInitType = typename TTypeTraits<FString>::ConstPointerType;
	using ElementInitType = const TPairInitializer<typename TTypeTraits<FString>::ConstInitType, typename TTypeTraits<ValueType>::ConstInitType>&;

	static FORCEINLINE KeyInitType GetSetKey(ElementInitType Element)
	{
		return Element.Key;
	}

	static FORCEINLINE bool Matches(KeyInitType A, KeyInitType B)
	{
		return A.Equals(B, ESearchCase::CaseSensitive);
	}

	static FORCEINLINE uint32 GetKeyHash(KeyInitType Key)
	{
		return FCrc::StrCrc32(*Key);
	}
};

// Convenience alias for a generated map<string, V> member type.
template <typename ValueType>
using TProtoStringMap = TMap<FString, ValueType, FDefaultSetAllocator, TProtoStringMapKeyFuncs<ValueType>>;
