// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "HAL/CriticalSection.h"
#include "Materials/MaterialSharedInternal.h"
#include "RHIShaderPlatform.h"

#if WITH_EDITOR

#define UE_API MATERIALBUILD_API

class FMaterial;
namespace UE::Cook { class FCookEventContext; }
struct FAppendToClassSchemaContext;
struct FMaterialResourceForCooking;

/** Returns true if the current thread is deserializing a material shader map on its DDC completion callback. */
UE_API bool IsDeserializingMaterialShaderMapOnCompletion();

/**
 * Waits for the material shader maps being deserialized on the threads completing their DDC request, after which Get
 * deserializes them on the waiting thread until ResumeDeserializingMaterialShaderMapsOnCompletion. Game thread.
 */
UE_API void StopDeserializingMaterialShaderMapsOnCompletion();
UE_API void ResumeDeserializingMaterialShaderMapsOnCompletion();

#if ALLOW_SHADERMAP_DEBUG_DATA
/** RW lock held shared while DDC completion threads deserialize shader maps, exclusive when iterating AllMaterialShaderMaps. */
UE_API FRWLock& GetDeserializingMaterialShaderMapsLock();
#endif

/** Read-only setting the material blend expressions and the shader map key read. */
extern UE_API bool GAllowSkipAlphaComputationForMaterialBlend;

/** Blocks until all in-flight async material shader-map DDC key validations complete, asserting on any mismatch. */
UE_API void WaitForPendingMaterialShaderMapDDCKeyValidations();

namespace UE::MaterialInterface::Private
{

/** Record the instance-specific cook dependencies (config, hlsl) from the resources for a UMaterialInterface. */
UE_API void RecordMaterialDependenciesForCook(UE::Cook::FCookEventContext CookContext,
	TConstArrayView<FMaterialResourceForCooking> Resources);

/** Record the cook dependencies that apply to every UMaterialInterface. */
UE_API void HashMaterialStaticClassDependenciesForCook(FAppendToClassSchemaContext& Context);

} // namespace UE::MaterialInterface::Private

namespace UE::MaterialDebug
{
	/**
	 * Reports Material's shader debug info directory to the log, when r.DumpShaderDebugInfo=1.  Reports persistent materials only,
	 * to avoid spam from transient material editor stat or preview materials, on every edit.
	 */
	UE_API void ReportShaderDebugInfoPath(const FMaterial& Material, EShaderPlatform ShaderPlatform);
}

#undef UE_API

#endif // WITH_EDITOR
