// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::Editor
{
	/**
	 * Registers UnrealEd's implementations of the Engine-side editor-provider interfaces (IEditorSelectionProvider,
	 * IEditorTransactionProvider and the rest), through which Engine-module code reaches the editor.
	 *
	 * UEditorEngine::Init and InitEditor already do this, so most code never needs to. Call it from an engine derived
	 * from UEditorEngine that runs neither, before anything can reach the providers. Idempotent.
	 *
	 * Some providers assume a level editor: the interactive-tools access forwards to GLevelEditorModeTools(), which
	 * ensures if the LevelEditor module has not created the mode tools yet.
	 */
	UNREALED_API void RegisterEditorProviders();

	/** Reverses RegisterEditorProviders, as UEditorEngine::PreExit does. Not reference-counted: one call undoes any number of registrations. */
	UNREALED_API void UnregisterEditorProviders();
}
