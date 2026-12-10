// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"

#if WITH_EDITOR

class UWorld;
class AActor;
class UMapBuildDataRegistry;
class FLightmassExporter;
class FBSPSurfaceStaticLighting;
class FStaticMeshStaticLightingMesh;
class FStaticMeshStaticLightingTextureMapping;
class FStaticLightingTextureMapping;
class FStaticLightingGlobalVolumeMapping;
struct FStaticLightingDescriptors;
struct FSelectedLightmapSample;

/**
 * Editor-side static-lighting build operations callable from the runtime Engine module.
 *
 * Forwards FStaticLightingDescriptors methods (Engine-defined struct, UNREALED_API methods)
 * and access to the GCurrentSelectedLightmapSample editor debug-selection global.
 */
class IEditorStaticLightingProvider
{
public:
	virtual ~IEditorStaticLightingProvider() = default;

	// --- FStaticLightingDescriptors (UnrealEd-implemented methods forwarded) ---
	virtual FStaticLightingDescriptors* GetDescriptors() = 0;
	virtual void SetDescriptors(FStaticLightingDescriptors* InDescriptors) = 0;
	virtual void InitializeFromWorld(FStaticLightingDescriptors* Descriptors, UWorld* World) = 0;
	virtual bool CreateAndUpdateActors(FStaticLightingDescriptors* Descriptors) = 0;
	virtual UMapBuildDataRegistry* GetOrCreateRegistryForActor(FStaticLightingDescriptors* Descriptors, AActor* Actor) = 0;
	virtual UMapBuildDataRegistry* GetRegistryForActor(FStaticLightingDescriptors* Descriptors, AActor* Actor, bool bCreateIfNotFound) = 0;
	virtual TArray<UMapBuildDataRegistry*> GetAllMapBuildData(FStaticLightingDescriptors* Descriptors) = 0;

	// --- GCurrentSelectedLightmapSample (editor texel-debug selection global) ---
	/** Returns &GCurrentSelectedLightmapSample (mutable Engine struct), or nullptr if unavailable. */
	virtual FSelectedLightmapSample* GetCurrentSelectedLightmapSample() = 0;

	// --- Lightmass static-lighting export (mapping/mesh ExportMapping/ExportMeshInstance bodies).
	//     FLightmassExporter is a forward-declared pass-through pointer. ---
	virtual void ExportBSPSurfaceMapping(FBSPSurfaceStaticLighting* Mapping, FLightmassExporter* Exporter) = 0;
	virtual void ExportStaticMeshMeshInstance(const FStaticMeshStaticLightingMesh* Mesh, FLightmassExporter* Exporter) = 0;
	virtual void ExportStaticMeshMapping(FStaticMeshStaticLightingTextureMapping* Mapping, FLightmassExporter* Exporter) = 0;
	virtual void ExportGlobalVolumeMapping(FStaticLightingGlobalVolumeMapping* Mapping, FLightmassExporter* Exporter) = 0;

	/** FStaticLightingTextureMapping::DebugThisMapping body (reads GCurrentSelectedLightmapSample). */
	virtual bool DebugStaticLightingTextureMapping(const FStaticLightingTextureMapping* Mapping) = 0;
};

extern ENGINE_API IEditorStaticLightingProvider* GEditorStaticLightingProvider;

#endif // WITH_EDITOR
