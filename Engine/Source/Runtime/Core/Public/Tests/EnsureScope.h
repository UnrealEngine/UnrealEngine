// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Misc/AssertionMacros.h"
#include "Templates/Function.h"

struct FEnsureHandlerArgs;

///@brief Scope that captures failed `ensure` calls
///FEnsureScope does not affect breaking: instead use FEnsureScopeNoBreak when an expected ensure must not break.
struct FEnsureScope
{
	CORE_API FEnsureScope();

	///@brief Only captures failed `ensure` calls with the exact message 
	///@param Msg string to compare against failed `ensure` message
	CORE_API explicit FEnsureScope(const ANSICHAR* Msg);

	///@brief Captures failed `ensure` calls that return true from callback
	///@param EnsureFunc lambda called for each failed `ensure` return true to handle the error
	CORE_API explicit FEnsureScope(TFunction<bool(const FEnsureHandlerArgs&)> EnsureFunc);
	CORE_API ~FEnsureScope();

	int GetCount()
	{
		return Count;
	}

private:
	TFunction<bool(const FEnsureHandlerArgs&)> OldHandler;
	int Count;
};

///@brief FEnsureScope that also keeps failed `ensure` calls on this thread from breaking into an attached debugger
struct FEnsureScopeNoBreak : FEnsureScope
{
	using FEnsureScope::FEnsureScope;

private:
	UE::Assert::FDisableEnsureBreakScope DisableEnsureBreak;
};