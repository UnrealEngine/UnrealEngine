// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UnrealCanvasSpatialAnnotation
{
	/**
	 * Adds Create Viewport Snapshot Card and Create Modify Viewport (Spatial) Card to Doodle's Share menu in the 3D Annotation
	 * mode. They place the card on the canvas open in the Unreal Canvas panel, and show while UnrealCanvasBridge has
	 * registered the Unreal Canvas tools.
	 */
	void RegisterDoodleShareTargets();

	/** Removes the share targets that RegisterDoodleShareTargets added. */
	void UnregisterDoodleShareTargets();
}
