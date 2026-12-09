// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UProceduralVegetationGrowerPreset;
class UPVSkeletonVisualizerComponent;

/**
 * Grows presets into skeleton collections and drives a UPVSkeletonVisualizerComponent from the result.
 * Grown collections are cached per preset for the lifetime of the editor session (or until ClearCache),
 * so revisiting a preset while browsing never re-runs the growth simulation.
 */
struct FPVGrowthPresetPreview
{
	/**
	 * Pushes Preset's grown skeleton (from the cache, growing on first visit) into VisualizerComponent.
	 * The visualizer only keeps a pointer to the collection; the cache owns the data and outlives it.
	 */
	static void Regenerate(const UProceduralVegetationGrowerPreset* Preset, UPVSkeletonVisualizerComponent* VisualizerComponent, bool bUseMeshPreview);

	/**
	 * Drops every cached grown collection so the next Regenerate re-grows from current preset values.
	 * Callers must re-Regenerate any visualizer that is still displaying a cached collection - the
	 * component keeps a raw pointer into the cache and must not RebuildSkeleton before that happens.
	 */
	static void ClearCache();
};
