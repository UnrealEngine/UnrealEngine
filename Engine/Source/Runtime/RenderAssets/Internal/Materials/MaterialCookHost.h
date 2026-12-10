// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Misc/StringBuilder.h"
#include "RHIDefinitions.h"
#include "RHIShaderPlatform.h"

#define UE_API RENDERASSETS_API

#if WITH_EDITOR

class FArchive;
class FMaterialResource;
class FOutputDevice;
class FReferenceCollector;
class ITargetPlatform;
class UMaterial;
class UMaterialInstance;
class UMaterialInterface;
struct FAppendToClassSchemaContext;
struct FMaterialResourceForCooking;
struct FStableShaderKeyAndValue;

namespace UE::Cook
{
	enum class ECookEvent : uint32;
	class FCookEventContext;
}

namespace UE::Materials
{

/**
 * Cook-time material host interface.
 * Registered by RenderCooker when material cooking is available.
 */
class IMaterialCookHost
{
public:
	virtual void IncrementMaterialCookStat() = 0;
	virtual void HashMaterialStaticClassDependenciesForCook(FAppendToClassSchemaContext& Context) = 0;
	virtual void GetCookedCacheMaterialResources(const UMaterialInterface& Material, TArray<const FMaterialResource*, TInlineAllocator<4>>& OutResources) = 0;
	virtual void SerializeInlineShaderMapsForCook(UMaterialInterface& Material, FArchive& Ar, TArray<FMaterialResource>& OutLoadedResources) = 0;
	virtual void AddCookedMaterialResourceReferences(UMaterial& Material, FReferenceCollector& Collector) = 0;
	virtual void DumpCookedMaterialResourcesDebugInfo(const UMaterialInterface& Material, FOutputDevice& OutputDevice) = 0;

	virtual void Material_OnCookEvent(UMaterial& Material, UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) = 0;
	virtual void Material_BeginCacheForCookedPlatformData(UMaterial& Material, const ITargetPlatform* TargetPlatform) = 0;
	virtual bool Material_IsCachedCookedPlatformDataLoaded(UMaterial& Material, const ITargetPlatform* TargetPlatform) = 0;
	virtual void Material_ClearCachedCookedPlatformData(UMaterial& Material, const ITargetPlatform* TargetPlatform) = 0;
	virtual void Material_ClearAllCachedCookedPlatformData(UMaterial& Material) = 0;
	virtual void Material_SaveShaderStableKeysInner(UMaterial& Material, const ITargetPlatform* TP, const FStableShaderKeyAndValue& InSaveKeyVal) = 0;
	virtual void Material_AppendCompileStateDebugInfo(const UMaterial& Material, FStringBuilderBase& OutDebugInfo) = 0;
	virtual void Material_CacheResourceShadersForCooking(UMaterial& Material, EShaderPlatform ShaderPlatform, TArray<FMaterialResourceForCooking>& OutCachedMaterialResources, const ITargetPlatform* TargetPlatform, bool bBlocking) = 0;

	virtual void MaterialInstance_OnCookEvent(UMaterialInstance& Instance, UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) = 0;
	virtual void MaterialInstance_BeginCacheForCookedPlatformData(UMaterialInstance& Instance, const ITargetPlatform* TargetPlatform) = 0;
	virtual bool MaterialInstance_IsCachedCookedPlatformDataLoaded(UMaterialInstance& Instance, const ITargetPlatform* TargetPlatform) = 0;
	virtual void MaterialInstance_ClearCachedCookedPlatformData(UMaterialInstance& Instance, const ITargetPlatform* TargetPlatform) = 0;
	virtual void MaterialInstance_ClearAllCachedCookedPlatformData(UMaterialInstance& Instance) = 0;
	virtual void MaterialInstance_SaveShaderStableKeysInner(UMaterialInstance& Instance, const ITargetPlatform* TP, const FStableShaderKeyAndValue& InSaveKeyVal) = 0;
	virtual void MaterialInstance_AppendCompileStateDebugInfo(const UMaterialInstance& Instance, FStringBuilderBase& OutDebugInfo) = 0;

protected:
	~IMaterialCookHost() = default;
};

UE_API void SetMaterialCookHost(IMaterialCookHost* Host);
UE_API IMaterialCookHost& GetMaterialCookHost();

} // namespace UE::Materials

#endif // WITH_EDITOR

#undef UE_API
