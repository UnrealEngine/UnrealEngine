// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseInputBoundInputActionData.generated.h"

/**
* Contains the binding handle for each EInputTrigger event of a given UInputAction.
 * 
 * This is a way to reference the handle bound to the UInputComponent so that we can
 * dynamically bind/unbind delegates based on what delegates Verse code has bound to.
 */
USTRUCT(MinimalAPI)
struct FVerseInputBoundInputActionData final
{
	GENERATED_BODY()

	/**
	 * A fixed size TArray of uint32, where the index in the array
	 * corresponds to the ETriggerEvent that is bound.
	 * 
	 * A value of 0 means there is not a binding.
	 *
	 * These are populated by the return value of InputComponent->BindAction
	 *
	 * Index of array -> ETriggerEvent: 
	 * 	0=Triggered
	 * 	1=Started
	 * 	2=Ongoing
	 * 	3=Canceled
	 * 	4=Completed
	 */
	TArray<uint32, TInlineAllocator<5>> BoundHandles = { 0u, 0u, 0u, 0u, 0u };
};