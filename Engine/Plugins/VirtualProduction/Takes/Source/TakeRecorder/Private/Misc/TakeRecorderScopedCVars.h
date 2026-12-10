// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/ScopedCVar.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

namespace UE::TakeRecorder
{

/** The console variable values in effect for a recording. Each value is restored as its scoped CVar is released. */
class FScopedCVars
{
public:
	/**
	 * Sets InCVarName to InValue at ECVF_SetByTemp, so that releasing it restores both the value and the priority the
	 * console variable was at beforehand.
	 *
	 * @return True if the value was applied. False if InCVarName is already held by this object, does not resolve to a
	 *         console variable that is registered and enabled for this build, is set at a priority above
	 *         ECVF_SetByTemp and so cannot be overridden for a recording, or already holds InValue.
	 */
	bool Apply(FName InCVarName, const FString& InValue);

	/**
	 * Stops this object setting InCVarName, restoring the value and priority it would otherwise be at.
	 * @return True if InCVarName was held.
	 */
	bool Release(FName InCVarName);

private:
	/**
	 * A string is the only value representation that suits a console variable of any type, and IConsoleVariable only
	 * accepts one through its const TCHAR* overload, so there is no FString instantiation of FScopedCVar to use here.
	 */
	using FScopedStringCVar = FScopedCVar<const TCHAR*>;
	using FScopedStringCVarPtr = TUniquePtr<FScopedStringCVar>;
	/** A guard per console variable, keyed by console variable name. */
	TMap<FName, FScopedStringCVarPtr> Guards;
};

} // namespace UE::TakeRecorder
