// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::MarkingMenus::LevelEditor
{
	/**
	 * Registers the Translate, Rotate and Scale marking menus. Translate and Rotate hold the Local and World
	 * coordinate-space commands, Parent and Explicit when the editor gizmos allow them, and the mode's grid snap in
	 * Overflow; Scale holds only its grid snap.
	 * Call from a UToolMenus startup callback, inside an FToolMenuOwnerScoped for OwnerName.
	 */
	void RegisterTransformMarkingMenus();
}
