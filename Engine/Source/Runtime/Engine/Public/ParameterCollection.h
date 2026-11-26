// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	ParameterCollection.h: 
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "RHI.h"

class FSceneInterface;

UE_DEPRECATED(6.0, "The limit is now a project setting, use GetMaxNumParameterCollectionsPerMaterial() instead.")
static const uint32 MaxNumParameterCollectionsPerMaterial = 2;

/** Default of the r.MPC.MaxCollectionsPerMaterial project setting. */
inline constexpr int32 DefaultMaxNumParameterCollectionsPerMaterial = 2;

/**
 * Maximum number of parameter collections a material compiled for the given platform may reference.
 * Each collection binds its own constant buffer, so the value must stay within the platform's constant buffer slots left over by engine code.
 */
ENGINE_API int32 GetMaxNumParameterCollectionsPerMaterial(EShaderPlatform ShaderPlatform);

/** 
 * Rendering thread mirror of UMaterialParameterCollectionInstance. 
 * Stores data needed to render a material that references a UMaterialParameterCollection.
 */
class FMaterialParameterCollectionInstanceResource
{
public:
	
	/**
	 * Update the contents of this collection's uniform buffer, called from the game thread.  Scene selects
	 * which per-world buffer store owns the buffer, or the global default store when null.
	 */
	void GameThread_UpdateContents(FSceneInterface* Scene, const FGuid& InId, const TArray<FVector4f>& Data, const FName& InOwnerName, bool bCreating);

	UE_DEPRECATED(6.0, "Use version of function that provides an FSceneInterface.")
	void GameThread_UpdateContents(const FGuid& InId, const TArray<FVector4f>& Data, const FName& InOwnerName, bool bCreating);

	/** Destroy, called from the game thread. */
	void GameThread_Destroy();

	FGuid GetId() const 
	{ 
		return Id; 
	}

	FName GetOwnerName() const
	{
		return OwnerName;
	}

	FMaterialParameterCollectionInstanceResource();

private:
	~FMaterialParameterCollectionInstanceResource();

	/** Unique identifier for the UMaterialParameterCollection that material shaders were compiled with. */
	FGuid Id;

	FName OwnerName;

	/**
	 * StateId this resource holds a reference to in the global default store, to support reference count updates
	 * when Id changes.  Invalid and ignored for instances stored in a scene.
	 */
	FGuid AttachedSharedId;
	
	void UpdateContents(FSceneInterface* Scene, const FGuid& InId, const TArray<FVector4f>& Data, const FName& InOwnerName, bool bCreating);
};

