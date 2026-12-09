// Copyright Epic Games, Inc. All Rights Reserved.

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
