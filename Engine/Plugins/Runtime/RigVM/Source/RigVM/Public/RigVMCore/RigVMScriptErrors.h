// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"

namespace UE::RigVM
{
	/** Raises a script error while a script frame is active on this thread, and fires an ensure otherwise. */
	RIGVM_API void RaiseScriptErrorOrEnsure(const FString& InMessage);
}
