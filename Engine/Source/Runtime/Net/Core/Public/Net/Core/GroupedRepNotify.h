// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

#include "GroupedRepNotify.generated.h"

class FProperty;
class UFunction;

/**
 * The single parameter of the RepNotify function of a property flagged CPF_GroupedRepNotify.
 */
USTRUCT(MinimalAPI)
struct FGroupedRepNotifyInfo
{
	GENERATED_BODY()

	FGroupedRepNotifyInfo() = default;

	FGroupedRepNotifyInfo(const FProperty* InProperty, const void* InNewValue, int32 InArrayIndex)
		: Property(InProperty)
		, NewValue(InNewValue)
		, ArrayIndex(InArrayIndex)
	{
	}

	/** The replicated property that changed. */
	const FProperty* Property = nullptr;

	/** The object's value of the changed element, after the replicated state is applied. */
	const void* NewValue = nullptr;

	/** The changed element of a C array property, 0 otherwise. A RepNotify is called once per changed element. */
	int32 ArrayIndex = 0;
};

namespace UE::Net
{
	/** Returns true if the function signature is compatible with the GroupedRepNotify interface */
	NETCORE_API bool IsValidGroupedRepNotify(const UFunction* RepNotifyFunction);
}
