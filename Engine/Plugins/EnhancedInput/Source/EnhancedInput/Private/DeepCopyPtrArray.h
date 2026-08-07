// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::EnhancedInput::Private
{
	/** Replaces To's contents with unowned duplicates of every non-null object in From. */
	template<typename T>
	void DeepCopyPtrArray(const TArray<T*>& From, TArray<T*>& To)
	{
		To.Empty(From.Num());
		for (T* ToDuplicate : From)
		{
			if (ToDuplicate)
			{
				To.Add(DuplicateObject<T>(ToDuplicate, nullptr));
			}
		}
	}

	template<typename T>
	void DeepCopyPtrArray(const TArray<T*>& From, TArray<TObjectPtr<T>>& To)
	{
		To.Empty(From.Num());
		for (T* ToDuplicate : From)
		{
			if (ToDuplicate)
			{
				To.Add(DuplicateObject<T>(ToDuplicate, nullptr));
			}
		}
	}
}
