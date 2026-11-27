// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Kismet/KismetSystemLibrary.h"

namespace UE::BehaviorTreeScripting::Private
{
	/** Raises a script error, the way every Behavior Tree scripting function reports a failure. */
	inline void Raise(const FString& Message)
	{
		UKismetSystemLibrary::RaiseScriptError(Message);
	}
}
