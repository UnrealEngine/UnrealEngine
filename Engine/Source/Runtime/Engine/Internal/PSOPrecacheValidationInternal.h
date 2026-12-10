// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	PSOPrecacheValidationInternal.h: PSO precache validation helpers shared between
	the Engine and the Renderer, but not part of the public API.
=============================================================================*/

#pragma once

#include "Hash/ShaderHash.h"
#include "Misc/StringBuilder.h"
#include "PSOPrecacheValidation.h"

#if UE_WITH_PSO_PRECACHING

#if PSO_PRECACHING_VALIDATE

/**
 * String builder used to accumulate PSO miss information before logging.
 */
using PSOMissStringBuilder = TStringBuilder<2048>;

/**
 * Append the common (type-agnostic) PSO precache miss header to StringBuilder, up to and including the
 * "Shader Hashes:" label. Callers append their own shader-hash lines afterwards (the only part that
 * depends on whether the initializer is full or minimal). Exposed so the Renderer-side shaders-only
 * logger can reuse the same formatting without pulling Renderer types into Engine.
 */
extern ENGINE_API void LogGeneralPSOMissInfo(
	const FMaterial* Material,
	const FVertexFactoryType* VFType,
	const FPrimitiveSceneProxy* PrimitiveSceneProxy,
	EPSOPrecacheType PSOPrecacheType,
	int32 PSOCollectorIndex,
	EPSOPrecacheMissType MissType,
	EPSOPrecacheResult PrecacheResult,
	PSOMissStringBuilder& StringBuilder);

#if PSO_PRECACHING_TRACKING
/**
 * Append the list of PSOs already precached for a material. Exposed for the Renderer-side shaders-only miss logger.
 */
extern ENGINE_API void LogMaterialPSOPrecacheRequestData(const FMaterial& Material, const FVertexFactoryType* VFType, int32 PSOCollectorIndex, PSOMissStringBuilder& StringBuilder);
#endif // PSO_PRECACHING_TRACKING

namespace PSOCollectorStats
{
	/**
	 * Combine a set of cooked shader hashes into a single key (sorted + CityHash). Shared by the
	 * FShaderPreloadData and minimal-bound-shader-state hash recipes so producer/consumer keys agree.
	 */
	extern ENGINE_API uint64 CombineShaderHashes(TArray<FShaderHash, TInlineAllocator<3>>& ShaderHashes);
	extern ENGINE_API FString GetShaderIdentityString(const FMaterial* Material, const TShaderRef<FShader>& Shader);
}

#endif // PSO_PRECACHING_VALIDATE

#endif // UE_WITH_PSO_PRECACHING
