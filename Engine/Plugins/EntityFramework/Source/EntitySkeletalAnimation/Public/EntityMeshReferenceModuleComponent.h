// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Module/UAFModuleInstanceComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "EntityMeshReferenceModuleComponent.generated.h"

#define UE_API ENTITYSKELETALANIMATION_API

class UMeshEntityComponentBaseImpl;

// Gives entity-hosted module components access to the mesh impl driving their UAF system, so they can reach the
// animating entity and its sibling components. Injected at system creation by FEntitySkeletonModifierSystemFragment;
// absent on actor-hosted modules.
USTRUCT()
struct FUAFEntityMeshReferenceModuleComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	UE_API void SetMeshImpl(UMeshEntityComponentBaseImpl* InMeshImpl);
	UE_API UMeshEntityComponentBaseImpl* GetMeshImpl() const;

private:
	TWeakObjectPtr<UMeshEntityComponentBaseImpl> MeshImpl;
};

#undef UE_API
