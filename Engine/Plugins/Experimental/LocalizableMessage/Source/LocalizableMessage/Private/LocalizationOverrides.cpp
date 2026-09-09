// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalizationOverrides.h"

namespace LocalizationOverrides
{
	static thread_local TMap<FName, FOverrideFunction> ActiveOverrides;

	const FOverrideFunction* FindOverride(FName SubstitutionType)
	{
		return ActiveOverrides.Find(SubstitutionType);
	}

	FScopedOverride::FScopedOverride(FName SubstitutionType, FOverrideFunction OverrideFunction)
		: Key(SubstitutionType)
	{
		if (const FOverrideFunction* ExistingOverride = ActiveOverrides.Find(Key))
		{
			PreviousOverride = *ExistingOverride;
		}
		ActiveOverrides.Add(Key, MoveTemp(OverrideFunction));
	}

	FScopedOverride::~FScopedOverride()
	{
		if (PreviousOverride.IsSet())
		{
			ActiveOverrides.Add(Key, MoveTemp(PreviousOverride.GetValue()));
		}
		else
		{
			ActiveOverrides.Remove(Key);
		}
	}
}
