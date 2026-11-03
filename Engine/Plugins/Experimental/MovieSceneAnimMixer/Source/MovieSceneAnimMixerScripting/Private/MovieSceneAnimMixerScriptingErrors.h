// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::MovieSceneAnimMixerScripting::Private
{
	/**
	 * Reports a scripting failure on the executing script frame, or logs it as a script error when no
	 * script is running. Does not unwind: callers must return immediately afterwards.
	 */
	void RaiseScriptError(const FString& Message);
}
