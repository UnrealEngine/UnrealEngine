// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::Editor
{
	/**
	 * If a play session is running and UInterchangeEditorSettings::bPromptForImportDuringPlayInEditor is on, ask the user to proceed anyway, stop PIE and proceed, or cancel the import.
	 * Call this at the start of any user-driven import or re-import, before showing any other import dialog, so the user is not asked to pick a file for nothing.
	 * The answer is kept for the current frame, so a single import that goes through several entry points asks once.
	 * The dialog is never shown for imports started from the play world, unattended runs, automation, commandlets, or unattended scripts.
	 * Stopping PIE runs a garbage collection: keep alive any UObject you use after this call.
	 * @param bIsAutomated	True when the caller must not show any modal window.
	 * @return true when the import can proceed (PIE is already stopped if the user asked for it), false when it must be cancelled.
	 */
	UNREALED_API bool PromptForImportDuringPlayInEditor(bool bIsAutomated = false);
}
