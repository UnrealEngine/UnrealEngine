// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/SlateStyle.h"

/**
 * Style set owning the brushes this UI cannot take from FAppStyle: in the
 * standalone PlayerInputDebugger program FAppStyle resolves to the core style,
 * which lacks the editor's device and debug icons. The icon assets live in the
 * plugin's Resources folder, so the editor tab and the program render
 * identically and the program stays independent of editor content.
 */
class FPlayerInputDebuggerUIStyle final : public FSlateStyleSet
{
public:
	/** Creates and registers the style set on first use. */
	static FPlayerInputDebuggerUIStyle& Get();

	/** Unregisters and destroys the style set; safe to call if Get was never reached. */
	static void Shutdown();

private:
	FPlayerInputDebuggerUIStyle();

	static TUniquePtr<FPlayerInputDebuggerUIStyle> Singleton;
};
