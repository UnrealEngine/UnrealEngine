// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class UObject;
struct FAnimNextVariableReference;

namespace UE::UAF
{
	// What went wrong with a variable, so that a failed read and a failed write of the same variable each warn
	enum class EVariableWarning : uint8
	{
		UnresolvedBinding,
		FailedWrite,
	};

	// Problems that are hit on every update, such as a binding to a variable that can't be found, warn once per asset, provider and
	// variable rather than on every update. The record is cleared when a world is initialized and when a UAF asset is compiled, so a
	// new play session, or a fix that is undone, warns again.
	// Returns true the first time it is called for this warning, asset and variable since the record was last cleared. Thread safe.
	UAF_API bool ShouldWarnOnce(EVariableWarning InWarning, const UObject* InAsset, const FAnimNextVariableReference& InVariable);

	// Clears the record, so each warning is logged again the next time it is hit
	UAF_API void ResetVariableWarnings();

	// Registers and unregisters the world initialization reset, called by the module
	void InitVariableWarnings();
	void DestroyVariableWarnings();
}
