// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"

#define UE_API RENDERASSETS_API

class UMaterialExpression;
struct FMaterialCachedExpressionData;

/**
 * Modular-feature provider that lets the Landscape module populate the landscape grass-type data
 * cached on FMaterialCachedExpressionData without the Engine module depending on Landscape (which
 * would form a circular module reference, since Landscape depends on Engine). Landscape registers
 * the implementation at module startup; see MaterialGrassDataProvider.cpp in both Engine and Landscape.
 *
 * The Engine accessor (GetMaterialGrassDataProvider) intentionally does NOT load the Landscape module:
 * a landscape grass-output material expression cannot exist unless Landscape is already loaded, so if
 * the provider is absent there is simply no grass data to gather.
 */
class IMaterialGrassDataProvider : public IModularFeature
{
public:
	/** Modular-feature name used to register/look up the provider. */
	static UE_API const FName FeatureName;

	virtual ~IMaterialGrassDataProvider() = default;

#if WITH_EDITOR
	/**
	 * If the expression is a landscape grass-output expression, harvest its grass types into
	 * OutData.NamedGrassTypes. No-op for any other expression type. Editor only: called only from editor material analysis.
	 */
	virtual void GatherGrassTypes(const UMaterialExpression* Expression, FMaterialCachedExpressionData& OutData) const = 0;
#endif

	/**
	 * Editor-only legacy migration: convert OutData.GrassTypes_DEPRECATED (serialized as an array on
	 * older assets) into the named-grass-type map, resolving fallback names. No-op when empty.
	 */
	virtual void MigrateDeprecatedGrassTypes(FMaterialCachedExpressionData& OutData) const = 0;
};

/**
 * Returns the registered material grass-data provider, or nullptr if the Landscape module that
 * registers it is not loaded. Does NOT load Landscape on demand.
 */
UE_API IMaterialGrassDataProvider* GetMaterialGrassDataProvider();

#undef UE_API
