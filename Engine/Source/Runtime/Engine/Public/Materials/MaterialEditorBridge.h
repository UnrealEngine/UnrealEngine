// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"

class UMaterial;
class UMaterialInstance;
struct FMaterialParameterInfo;

/**
 * Bridges editor-only MaterialEditor-module entry points into Engine without an Engine->MaterialEditor link dependency.
 * The MaterialEditor module binds these on startup.
 */
struct FMaterialEditorBridge
{
	/** Initializes default expressions on a freshly-loaded uncooked material missing them (FMaterialEditorUtilities::InitExpressions). */
	static ENGINE_API TFunction<void(UMaterial*)> InitExpressions;

	/** Rebuilds any open material instance editors for the given base material (UMaterialEditingLibrary::RebuildMaterialInstanceEditors). */
	static ENGINE_API TFunction<void(UMaterial*)> RebuildMaterialInstanceEditors;

	/**
	 * Returns the material parameters reachable in the graph under the given instance's static parameter values.
	 * For plain UMaterialInstanceConstants, the parameters sampled by the compiled shaders are
	 * guaranteed to be a subset of these (quality/feature-level switches prune the final set further per platform).
	 */
	static ENGINE_API TFunction<void(const UMaterial*, UMaterialInstance*, TArray<FMaterialParameterInfo>&)> GetReachableMaterialParameters;
};
