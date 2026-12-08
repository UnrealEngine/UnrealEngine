// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::VersePerception::Editor
{
	/** Adds the Perception dropdown to the Rewind Debugger toolbar once tool menus are ready. */
	void RegisterPerceptionToolbar();

	/** Removes the Perception dropdown and its pending registration. */
	void UnregisterPerceptionToolbar();
}
