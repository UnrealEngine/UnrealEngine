// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::SceneCaptureToolset
{
	/**
	 * Raises a script error on the calling tool's frame, which the tool dispatcher reports as the call's error
	 * in cooked builds too. Without a script frame, as from direct C++ calls, only logs it.
	 */
	void RaiseCaptureError(const FString& Message);
}
