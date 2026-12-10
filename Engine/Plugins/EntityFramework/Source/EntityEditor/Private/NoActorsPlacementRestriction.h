// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace UE::EntityEditor
{
	/**
	 * Registers a UPlacementSubsystem placement restriction: while actor authoring is off
	 * (UE::Editor::Features::IsActorAuthoringEnabled), placements that would make an actor are rejected.
	 * Call once the editor subsystems exist.
	 */
	void RegisterNoActorsPlacementRestriction();

	void UnregisterNoActorsPlacementRestriction();
}
