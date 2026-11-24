// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Containers/SortedMap.h"

class IConsoleVariable;

/** Console variable override manager. */
class FCompositeCVarOverrideManager
{
public:
	/** Singleton getter. */
	static FCompositeCVarOverrideManager& Get();

	FCompositeCVarOverrideManager(const FCompositeCVarOverrideManager&) = delete;
	FCompositeCVarOverrideManager& operator=(const FCompositeCVarOverrideManager&) = delete;

	/** Overrides a console variable with a new value. */
	template <typename T>
	void Override(const TCHAR* CVarName, T NewValue);

	/** Remove the Composite override from a console variable. */
	void Restore(const TCHAR* CVarName);

	/** Remove all Composite overrides. */
	void RestoreAll();

	/** Debug function to print all active overrides. */
	void PrintActiveOverrides();

private:
	FCompositeCVarOverrideManager() = default;
	~FCompositeCVarOverrideManager() = default;

	struct FCachedCVarData
	{
		IConsoleVariable* CVarPtr = nullptr;
		/** Value before the override, used for diagnostic logging. */
		FString OriginalValue;
	};

	/** Console variables with active Composite overrides. */
	TSortedMap<FString, FCachedCVarData> OverrideCache;
};
