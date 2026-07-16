// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::Interchange::Exporter
{
	/**
	 * Rebind the LevelEditor's "File > Export Selection..." and "File > Export All..." commands so that
	 * FBX export routes through the entity-aware decomposition:
	 *  - Export Selection: when scene-graph entities are selected (read from the TEDS selection), export
	 *    those entities; otherwise the stock behavior runs.
	 *  - Export All: when the level contains scene-graph entities, export every entity in the level;
	 *    otherwise the stock whole-level export runs.
	 *
	 * Safe to call from StartupModule -- the actual rebind is deferred until LevelEditor is loaded.
	 */
	void RegisterExportHooks();

	/** Restore the stock bindings. Safe to call multiple times. */
	void UnregisterExportHooks();
}
