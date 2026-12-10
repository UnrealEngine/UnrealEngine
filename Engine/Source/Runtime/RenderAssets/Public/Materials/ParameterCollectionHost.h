// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/Vector4.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class FMaterialParameterCollectionInstanceResource;
class UMaterialParameterCollection;

namespace UE::Materials
{

/**
 * What UMaterialParameterCollection needs from the layers above RenderAssets (Engine): the render resource that
 * holds a collection's default values, and the worlds and materials that use a collection.
 * Registered by Engine at startup via SetParameterCollectionHost().
 * A process without Engine uses a no-op default host: collections then have no default resource and no world instances.
 */
class IParameterCollectionHost
{
public:
	/** Creates the render resource that holds a collection's default values, outside of any scene. May return null. */
	virtual FMaterialParameterCollectionInstanceResource* CreateDefaultResource() = 0;

	/** Sends a collection's default values to its default resource on the rendering thread. */
	virtual void UpdateDefaultResource(FMaterialParameterCollectionInstanceResource& Resource, const FGuid& StateId, const TArray<FVector4f>& Data, FName OwnerName, bool bCreating) = 0;

	/** Destroys a default resource on the rendering thread. */
	virtual void DestroyDefaultResource(FMaterialParameterCollectionInstanceResource& Resource) = 0;

	/** Creates an instance of the collection in every loaded world. */
	virtual void AddCollectionToWorlds(UMaterialParameterCollection& Collection) = 0;

#if WITH_EDITOR
	/**
	 * Updates what uses an edited collection: the instances of every loaded world, and, if its layout changed, the loaded
	 * materials that reference it or a collection derived from it, which are recompiled.
	 * Calls UpdateDefaultResources before the render state of those users is recreated.
	 */
	virtual void UpdateUsersOfEditedCollection(UMaterialParameterCollection& Collection, bool bLayoutChanged, TFunctionRef<void()> UpdateDefaultResources) = 0;
#endif

protected:
	~IParameterCollectionHost() = default;
};

/** Sets the parameter collection host of the process. Must outlive collection usage. */
RENDERASSETS_API void SetParameterCollectionHost(IParameterCollectionHost* Host);
RENDERASSETS_API IParameterCollectionHost& GetParameterCollectionHost();

} // namespace UE::Materials
