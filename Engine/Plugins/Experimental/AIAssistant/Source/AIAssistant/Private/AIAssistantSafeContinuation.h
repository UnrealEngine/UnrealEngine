// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AIAssistant
{
	// Run a continuation only if this object is still valid.
	template <typename FObjectType, typename FPredicate>
	auto SafeContinuation(TWeakPtr<FObjectType> WeakPtr, FPredicate&& Predicate)
	{
		return [WeakPtr, Predicate=Forward<FPredicate>(Predicate)](
			auto&&... Arguments) mutable
		{
			if (auto Pinned = WeakPtr.Pin())
			{
				Predicate(Pinned, Forward<decltype(Arguments)>(Arguments)...);
			}
		};
	}

	// Run a continuation only if this object is still valid, returning a default value from the
	// factory function if not.
	template <typename FObjectType, typename FReturnFactory, typename FPredicate>
	auto SafeContinuationOr(
		TWeakPtr<FObjectType> WeakPtr, FReturnFactory DefaultFactory, FPredicate&& Predicate)
	{
		return [WeakPtr,
			    DefaultFactory=MoveTemp(DefaultFactory),
			    Predicate=Forward<FPredicate>(Predicate)](auto&&... Arguments) mutable
		{
			if (auto Pinned = WeakPtr.Pin())
			{
				return Predicate(Pinned, Forward<decltype(Arguments)>(Arguments)...);
			}
			return DefaultFactory();
		};
	}
}
