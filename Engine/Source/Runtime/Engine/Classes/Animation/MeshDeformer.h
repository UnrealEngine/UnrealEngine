// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MeshDeformer.generated.h"

class UMeshComponent;
class UMeshDeformerInstance;
class UMeshDeformerInstanceSettings;

/** 
 * Base class for mesh deformer assets.
 * Mesh deformers can be added to mesh components to implement flexible deformation systems.
 * A UMeshDeformer needs to implement creation of a UMeshDeformerInstance which will apply deformer actions and store deformer state.
 */
UCLASS(Abstract, MinimalAPI)
class UMeshDeformer : public UObject
{
	GENERATED_BODY()

public:
	/** Create persistent settings for the mesh deformer instance */ 
	virtual UMeshDeformerInstanceSettings* CreateSettingsInstance(
		UMeshComponent* InMeshComponent
		) PURE_VIRTUAL(, return nullptr;);
	
	/** Create an instance of the mesh deformer. */
	virtual UMeshDeformerInstance* CreateInstance(
		UMeshComponent* InMeshComponent,
		UMeshDeformerInstanceSettings* InSettings
		) PURE_VIRTUAL(, return nullptr;);

	/**
	 * Create persistent settings for the mesh deformer instance on any host object, such as a mesh component or a Scene Graph mesh.
	 * The default forwards to CreateSettingsInstance when InHost is a UMeshComponent and returns nullptr otherwise,
	 * so subclasses that only override the component entry point keep working on actor hosts.
	 */
	ENGINE_API virtual UMeshDeformerInstanceSettings* CreateSettingsInstanceOnObject(UObject* InHost);

	/**
	 * Create an instance of the mesh deformer on any host object.
	 * The default forwards to CreateInstance when InHost is a UMeshComponent and returns nullptr otherwise.
	 */
	ENGINE_API virtual UMeshDeformerInstance* CreateInstanceOnObject(UObject* InHost, UMeshDeformerInstanceSettings* InSettings);
};
