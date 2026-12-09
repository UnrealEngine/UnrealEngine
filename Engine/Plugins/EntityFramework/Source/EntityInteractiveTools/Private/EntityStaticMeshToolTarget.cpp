// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityStaticMeshToolTarget.h"

#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "MeshEntityComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityStaticMeshToolTarget)


namespace UE::SceneGraph
{

namespace EntityStaticMeshToolTargetUtils
{
	UStaticMesh* FindStaticMesh(const verse::entity* InEntity)
	{
		if (InEntity == nullptr)
		{
			return nullptr;
		}

		if (verse::mesh_component* MeshComponent = InEntity->GetComponentByType<verse::mesh_component>())
		{
			return Cast<UStaticMesh>(MeshComponent->GetUEAsset());
		}

		return nullptr;
	}

	verse::entity* ResolveEntity(UObject* SourceObject)
	{
		if (verse::entity* AsEntity = Cast<verse::entity>(SourceObject))
		{
			return AsEntity;
		}
		return nullptr;
	}
}

verse::entity* UEntityStaticMeshToolTarget::GetEntity() const
{
	return Entity.Get();
}

verse::mesh_component* UEntityStaticMeshToolTarget::GetMeshComponent() const
{
	if (verse::entity* ResolvedEntity = Entity.Get())
	{
		return ResolvedEntity->GetComponentByType<verse::mesh_component>();
	}
	return nullptr;
}

verse::transform_component* UEntityStaticMeshToolTarget::GetTransformComponent() const
{
	if (verse::entity* ResolvedEntity = Entity.Get())
	{
		return ResolvedEntity->GetComponentByType<verse::transform_component>();
	}
	return nullptr;
}

bool UEntityStaticMeshToolTarget::IsValid() const
{
	const verse::mesh_component* MeshComponent = GetMeshComponent();
	if (MeshComponent == nullptr)
	{
		return false;
	}

	const verse::transform_component* TransformComponent = GetTransformComponent();
	if (TransformComponent == nullptr)
	{
		return false;
	}

	// Not valid if a Verse write reassigns mesh while tool is open.
	if (MeshComponent->GetUEAsset() != StaticMesh.Get())
	{
		return false;
	}

	return Super::IsValid();
}

FTransform UEntityStaticMeshToolTarget::GetWorldTransform() const
{
	verse::transform_component* TransformComponent = GetTransformComponent();
	return TransformComponent ? TransformComponent->GetGlobalFTransform() : FTransform::Identity;
}

void UEntityStaticMeshToolTarget::SetOwnerVisibility(bool bVisible) const
{
	if (verse::mesh_component* MeshComponent = GetMeshComponent())
	{
		MeshComponent->SetIsVisible(Eaccessor{}, bVisible);
	}
}

void UEntityStaticMeshToolTarget::SetWorldTransform(const FTransform& InTransform)
{
	if (verse::transform_component* TransformComponent = GetTransformComponent())
	{
		TransformComponent->Modify();
		UE::SceneGraphAPI::SetGlobalTransformOnComponent(TransformComponent, InTransform);
	}
}

bool UEntityStaticMeshToolTargetFactory::CanBuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& Requirements) const
{
	if (const verse::entity* ResolvedEntity = UE::SceneGraph::EntityStaticMeshToolTargetUtils::ResolveEntity(SourceObject))
	{
		if (ResolvedEntity->GetComponentByType<verse::transform_component>() == nullptr)
		{
			return false;
		}
		if (const UStaticMesh* StaticMesh = GetValid(UE::SceneGraph::EntityStaticMeshToolTargetUtils::FindStaticMesh(ResolvedEntity)))
		{
			if (!StaticMesh->IsUnreachable() && !StaticMesh->GetOutermost()->bIsCookedForEditor
				&& UEntityStaticMeshToolTarget::HasNonGeneratedLOD(StaticMesh, EditingLOD))
			{
				if (CanWriteToSource(StaticMesh))
				{
					return Requirements.AreSatisfiedBy(UEntityStaticMeshToolTarget::StaticClass());
				}
			}
		}
	}
	return false;
}

UToolTarget* UEntityStaticMeshToolTargetFactory::BuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& Requirements)
{
	verse::entity* ResolvedEntity = UE::SceneGraph::EntityStaticMeshToolTargetUtils::ResolveEntity(SourceObject);
	UStaticMesh* StaticMesh = UE::SceneGraph::EntityStaticMeshToolTargetUtils::FindStaticMesh(ResolvedEntity);
	if (ResolvedEntity == nullptr || StaticMesh == nullptr)
	{
		return nullptr;
	}

	if (!CanWriteToSource(StaticMesh))
	{
		return nullptr;
	}
	UEntityStaticMeshToolTarget* Target = NewObject<UEntityStaticMeshToolTarget>();
	Target->Entity = ResolvedEntity;
	Target->StaticMesh = StaticMesh;
	Target->SetEditingLOD(EditingLOD);

	checkSlow(Target->IsValid() && Requirements.AreSatisfiedBy(Target));

	return Target;
}

} // namespace UE::SceneGraph
