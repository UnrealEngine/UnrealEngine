// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Included by MassElementExpressionTestCommon.h - do not include directly.

namespace MassElementExpressionTestCommon
{
	template<typename... TStructTypes>
	TArray<TWeakObjectPtr<const UScriptStruct>> MakeAvailable()
	{
		TArray<TWeakObjectPtr<const UScriptStruct>> Result;
		(Result.Add(TStructTypes::StaticStruct()), ...);
		return Result;
	}

	template<typename AllocatorType>
	bool IsBitSet(const TBitArray<AllocatorType>& Mask, int32 Index)
	{
		return static_cast<bool>(Mask[Index]);
	}
}
