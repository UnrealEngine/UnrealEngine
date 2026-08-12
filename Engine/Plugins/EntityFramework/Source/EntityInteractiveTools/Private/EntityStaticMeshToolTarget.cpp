// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityStaticMeshToolTarget.h"

#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "MeshEntityComponent.h"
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


bool UEntityStaticMeshToolTarget::IsValid() const
{
	const verse::mesh_component* MeshComponent = GetMeshComponent();
	if (MeshComponent == nullptr)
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
	const verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? MeshComponent->GetTransform() : FTransform::Identity;
}

void UEntityStaticMeshToolTarget::SetOwnerVisibility(bool bVisible) const
{
	if (verse::mesh_component* MeshComponent = GetMeshComponent())
	{
		MeshComponent->SetIsVisible(Eaccessor{}, bVisible);
	}
}


bool UEntityStaticMeshToolTargetFactory::CanBuildTarget(UObject* SourceObject, const FToolTargetTypeRequirements& Requirements) const
{
	if (const verse::entity* ResolvedEntity = UE::SceneGraph::EntityStaticMeshToolTargetUtils::ResolveEntity(SourceObject))
	{
		if (const UStaticMesh* StaticMesh = GetValid(UE::SceneGraph::EntityStaticMeshToolTargetUtils::FindStaticMesh(ResolvedEntity)))
		{
			if (!StaticMesh->IsUnreachable() && !StaticMesh->GetOutermost()->bIsCookedForEditor
				&& UEntityStaticMeshToolTarget::HasNonGeneratedLOD(StaticMesh, EditingLOD))
			{
				if (UStaticMeshToolTargetFactory::CanWriteToSource(StaticMesh))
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

	if (!UStaticMeshToolTargetFactory::CanWriteToSource(StaticMesh))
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
