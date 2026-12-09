// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Module/UAFModuleInstanceComponent.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "EntityMeshReferenceModuleComponent.generated.h"

#define UE_API ENTITYSKELETALANIMATION_API

namespace verse
{
class mesh_component;
}

// Gives entity-hosted module components access to the mesh component driving their UAF system, so they can reach the
// animating entity and its sibling components. Injected at system creation by FEntitySkeletonModifierSystemFragment;
// absent on actor-hosted modules.
USTRUCT()
struct FUAFEntityMeshReferenceModuleComponent : public FUAFModuleInstanceComponent
{
	GENERATED_BODY()
	DECLARE_UAF_ASSET_INSTANCE_COMPONENT()

	UE_API void SetMeshComponent(verse::mesh_component* InMeshComponent);
	UE_API verse::mesh_component* GetMeshComponent() const;

private:
	TWeakObjectPtr<verse::mesh_component> MeshComponent;
};

#undef UE_API
