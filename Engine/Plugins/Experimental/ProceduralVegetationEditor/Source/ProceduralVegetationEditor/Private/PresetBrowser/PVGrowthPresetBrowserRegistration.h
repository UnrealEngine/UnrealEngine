// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UProceduralVegetationGrowerPreset;

namespace PV::PresetBrowser
{
	/**
	 * Hooks up the CVar-gated Growth Preset Browser. Called once from the module's StartupModule().
	 * Registration of the actual features (nomad tab spawner, preset thumbnail renderer) only happens
	 * while `pv.EnableGrowthPresetBrowser` is set, and reacts live to the CVar changing.
	 */
	void Register();

	/** Tears everything down. Called once from the module's ShutdownModule(). */
	void Unregister();

	/** True while `pv.EnableGrowthPresetBrowser` is set. */
	bool IsEnabled();

	/** Opens (or focuses) the browser tab and selects the given preset in its grid. */
	void OpenAndSelect(const UProceduralVegetationGrowerPreset* Preset);
}
