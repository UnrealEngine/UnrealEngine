// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PlayerInputDebuggerMessages.h"

class APlayerController;

namespace UE::PlayerInputDebugger
{
	/**
	 * Runs Request against the Enhanced Input subsystem of PC's local player and
	 * fills OutResponse. PC may be null, which is reported as a failure. The
	 * request's assets, tags and classes are resolved here, so a bad name comes
	 * back as an error instead of an Enhanced Input log warning. Game thread.
	 */
	void ExecuteEnhancedInputCommand(const FPlayerInputDebuggerEnhancedInputCommandRequest& Request, APlayerController* PC, FPlayerInputDebuggerEnhancedInputCommandResponse& OutResponse);
}
