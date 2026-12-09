// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace UE::VersePerception::Editor
{
	/** Adds the Perception dropdown to the Rewind Debugger toolbar once tool menus are ready. */
	void RegisterPerceptionToolbar();

	/** Removes the Perception dropdown and its pending registration. */
	void UnregisterPerceptionToolbar();
}
