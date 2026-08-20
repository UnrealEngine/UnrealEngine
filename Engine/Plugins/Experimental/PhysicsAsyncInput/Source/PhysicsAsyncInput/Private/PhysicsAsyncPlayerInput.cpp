// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsAsyncPlayerInput.h"

TMap<TObjectPtr<const UInputAction>, FInjectedInput>& UPhysicsAsyncPlayerInput::GetContinuousInjectionStorage()
{
	return ContinuousInjections;
}
