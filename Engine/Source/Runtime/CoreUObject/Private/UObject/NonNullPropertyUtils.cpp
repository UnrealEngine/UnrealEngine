// Copyright Epic Games, Inc. All Rights Reserved.

#include "NonNullPropertyUtils.h"

#include "HAL/IConsoleManager.h"

namespace UE::CoreUObject::Private
{
#if WITH_EDITORONLY_DATA
	TAutoConsoleVariable<bool> CVarEnableNullDeserializeToNonNullableOverride(
		TEXT("CoreUObject.EnableAllowSetNullToNonNullableOverride"),
		true,
		TEXT("Allows scoped overrides to enable null to be set on a NonNullable property")
	);
		
	thread_local FScopedSetNullOnNonNullable* TLSScopedSetNullOnNonNullableBehaviorStackHead = nullptr;
	
	FScopedSetNullOnNonNullable::FScopedSetNullOnNonNullable(TOptional<EAllowSetNullOnNonNullableBehavior> InBehavior)
		: Previous(nullptr)
	{
		if (InBehavior.IsSet() && Private::CVarEnableNullDeserializeToNonNullableOverride.GetValueOnAnyThread())
		{
			bIsBehaviorSet = true;
			Behavior =  *InBehavior;

			// Push the stack object to the list
			Previous = Private::TLSScopedSetNullOnNonNullableBehaviorStackHead;
			Private::TLSScopedSetNullOnNonNullableBehaviorStackHead = this;
		}
		else
		{
			bIsBehaviorSet = false;
			Behavior = EAllowSetNullOnNonNullableBehavior::Disabled; // Set it to something
		}
	}

	FScopedSetNullOnNonNullable::~FScopedSetNullOnNonNullable()
	{
		if (bIsBehaviorSet)
		{	
			// Pop us from the stack and set the previous to head
			check(Private::TLSScopedSetNullOnNonNullableBehaviorStackHead == this);
			Private::TLSScopedSetNullOnNonNullableBehaviorStackHead = Previous;
		}
	}

	EAllowSetNullOnNonNullableBehavior FScopedSetNullOnNonNullable::GetBehavior() const
	{
		check(bIsBehaviorSet);
		return Behavior;
	}
	
	EAllowSetNullOnNonNullableBehavior AllowSetNullOnNonNullableBehavior()
	{
		if (TLSScopedSetNullOnNonNullableBehaviorStackHead)
		{
			return TLSScopedSetNullOnNonNullableBehaviorStackHead->GetBehavior();
		}
		return  EAllowSetNullOnNonNullableBehavior::Disabled;
	}
#endif
}
