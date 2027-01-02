// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"

#if WITH_EDITOR

class UMaterial;
class UMaterialInstance;
struct FStaticSwitchParameter;

/**
 * Keeps the parameter overrides of a material instance matched to the parameter expressions of its base material: an override
 * whose parameter was renamed takes the new name, and one without the guid of its expression gets it.
 */
class FMaterialInstanceParameterUpdate
{
public:
	/**
	 * Updates the overrides of Instance, which must have editor-only data, from the parameters of BaseMaterial.
	 * StaticSwitches are its static switch overrides, which only the instance and its partials can reach.
	 * Returns whether any override changed.
	 */
	static bool UpdateParameterSets(UMaterialInstance& Instance, TArray<FStaticSwitchParameter>& StaticSwitches, UMaterial* BaseMaterial);
};

#endif // WITH_EDITOR
