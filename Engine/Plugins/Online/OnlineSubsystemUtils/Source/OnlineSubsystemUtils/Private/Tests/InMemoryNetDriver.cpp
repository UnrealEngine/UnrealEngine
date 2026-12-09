// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/InMemoryNetDriver.h"

#include "Tests/InMemorySocketSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InMemoryNetDriver)

UInMemoryNetDriver::UInMemoryNetDriver(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Socket recreation is a live-connection recovery feature with no meaning in-process
	SetSupportsRecreateSocket(false);
}

ISocketSubsystem* UInMemoryNetDriver::GetSocketSubsystem()
{
#if WITH_EDITOR
	return FInMemorySocketSubsystem::Get();
#else
	return Super::GetSocketSubsystem();
#endif
}

bool UInMemoryNetDriver::IsAvailable() const
{
	// Editor-only so a config swap in a cooked build falls back to the real driver
#if WITH_EDITOR
	return true;
#else
	return false;
#endif
}
