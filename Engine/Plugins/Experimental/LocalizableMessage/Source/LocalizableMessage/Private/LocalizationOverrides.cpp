// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalizationOverrides.h"

#include "AutoRTFM.h"

namespace LocalizationOverrides
{
	using FOverrideMap = TMap<FName, FOverrideFunction>;

	static FOverrideMap& GetActiveOverrides()
	{
		UE_AUTORTFM_DECLARE_THREAD_LOCAL_VAR(FOverrideMap, ActiveOverrides);
		return ActiveOverrides;
	}

	const FOverrideFunction* FindOverride(FName SubstitutionType)
	{
		return GetActiveOverrides().Find(SubstitutionType);
	}

	FScopedOverride::FScopedOverride(FName SubstitutionType, FOverrideFunction OverrideFunction)
		: Key(SubstitutionType)
	{
		FOverrideMap& ActiveOverrides = GetActiveOverrides();
		if (const FOverrideFunction* ExistingOverride = ActiveOverrides.Find(Key))
		{
			PreviousOverride = *ExistingOverride;
		}
		ActiveOverrides.Add(Key, MoveTemp(OverrideFunction));
	}

	FScopedOverride::~FScopedOverride()
	{
		FOverrideMap& ActiveOverrides = GetActiveOverrides();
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
