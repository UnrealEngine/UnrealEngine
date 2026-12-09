// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationOverrides.h"

#include "AutoRTFM.h"

namespace LocalizationOverrides
{
	using FOverrideMap = TMap<FName, FOverrideFunction>;

	static FOverrideMap& GetActiveOverrides()
	{
		static thread_local FOverrideMap ActiveOverrides;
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
