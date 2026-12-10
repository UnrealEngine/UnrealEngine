// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::PlayCheckSceneToolset
{
	/**
	 * Fails the tool call with Message. Raised as a script exception on the calling script frame, so the registry
	 * reports it as the call's error in every build: UE::ToolsetRegistry::RaiseScriptError only logs outside the
	 * editor, which on a server would leave the agent with a default return value and no reason. Every registry call
	 * has that frame; a plain C++ call has none, and then this can only log a warning. Shared by all PlayCheck toolsets.
	 */
	PLAYCHECKSCENETOOLSET_API void RaiseToolError(const FString& Message);
}
