// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "HAL/Platform.h"
#include "Templates/Function.h"

namespace UE::Assert { struct FAssertHandlerArgs; }

/// @brief Scope that captures failed `check` calls on the current thread
/// @note Captures failed check/verify macros and FDebug::DebuggableAssertFailed[V] but not FDebug::AssertFailed[V]
struct FCheckScope
{
	CORE_API FCheckScope();

	/// @brief Only counts failed `check` calls that contain Msg in their expression or message
	/// @param Msg string to look for in the `check` expression or message
	CORE_API explicit FCheckScope(const ANSICHAR* Msg);
	CORE_API ~FCheckScope();

	CORE_API int32 GetCount();

	FCheckScope(const FCheckScope&) = delete;
	FCheckScope(FCheckScope&&) = delete;
	FCheckScope& operator=(const FCheckScope&) = delete;
	FCheckScope& operator=(FCheckScope&&) = delete;

private:
	TUniqueFunction<bool(const UE::Assert::FAssertHandlerArgs&)> OldHandler;
	int32 Count = 0;
};
