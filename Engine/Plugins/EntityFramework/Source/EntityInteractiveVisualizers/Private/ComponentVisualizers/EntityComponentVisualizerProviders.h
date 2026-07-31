// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::InteractiveVisualizers::Entity
{
	/** Registers all entity component visualizer providers with FComponentVisualizerProviderRegistry. */
	void RegisterEntityComponentVisualizerProviders();

	/** Unregisters all entity component visualizer providers. */
	void UnregisterEntityComponentVisualizerProviders();
} // namespace UE::InteractiveVisualizers::Entity
