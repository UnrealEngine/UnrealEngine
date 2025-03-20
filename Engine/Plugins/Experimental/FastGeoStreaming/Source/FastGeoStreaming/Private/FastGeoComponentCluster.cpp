// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoComponentCluster.h"
#include "FastGeoStaticMeshComponent.h"
#include "FastGeoInstancedStaticMeshComponent.h"
#include "FastGeoContainer.h"

const FFastGeoElementType FFastGeoComponentCluster::Type(&IFastGeoElement::Type);

FFastGeoComponentCluster::FFastGeoComponentCluster(UFastGeoContainer* InOwner, FName InName, FFastGeoElementType InType)
	: Super(InType)
	, Owner(InOwner)
	, Name(InName.ToString())
	, ComponentClusterIndex(INDEX_NONE)
{
}

#if WITH_EDITOR
FFastGeoComponentCluster::FFastGeoComponentCluster(const FFastGeoComponentCluster& InOther)
	: Super(InOther.ElementType)
{
	ComponentClusterIndex = InOther.ComponentClusterIndex;
	Owner = InOther.Owner;
	Name = InOther.Name;
	StaticMeshComponents = InOther.StaticMeshComponents;
	InstancedStaticMeshComponents = InOther.InstancedStaticMeshComponents;
}
#endif

FArchive& operator<<(FArchive& Ar, FFastGeoComponentCluster& ComponentCluster)
{
	ComponentCluster.Serialize(Ar);
	return Ar;
}

void FFastGeoComponentCluster::Serialize(FArchive& Ar)
{
	Ar << Name;
	Ar << ComponentClusterIndex;
	Ar << StaticMeshComponents;
	Ar << InstancedStaticMeshComponents;
}

void FFastGeoComponentCluster::InitializeDynamicProperties()
{
	ForEachComponent([this](FFastGeoComponent& Component)
	{
		Component.SetOwnerComponentCluster(this);
		Component.InitializeDynamicProperties();
	});
}

void FFastGeoComponentCluster::SetOwnerContainer(UFastGeoContainer* InOwner)
{
	check(InOwner);
	Owner = InOwner;
}

void FFastGeoComponentCluster::SetComponentClusterIndex(int32 InComponentClusterIndex)
{
	ComponentClusterIndex = InComponentClusterIndex;
}

UFastGeoContainer* FFastGeoComponentCluster::GetOwnerContainer() const
{
	return Owner;
}

FFastGeoComponent* FFastGeoComponentCluster::GetComponent(uint32 InComponentTypeID, int32 InComponentIndex)
{
	if (FFastGeoInstancedStaticMeshComponent::Type.IsSameTypeID(InComponentTypeID))
	{
		return InstancedStaticMeshComponents.IsValidIndex(InComponentIndex) ? &InstancedStaticMeshComponents[InComponentIndex] : nullptr;
	}
	else if (FFastGeoStaticMeshComponent::Type.IsSameTypeID(InComponentTypeID))
	{
		return StaticMeshComponents.IsValidIndex(InComponentIndex) ? &StaticMeshComponents[InComponentIndex] : nullptr;
	}
	check(false);
	return nullptr;
}

ULevel* FFastGeoComponentCluster::GetLevel() const
{
	return GetOwnerContainer()->GetLevel();
}

void FFastGeoComponentCluster::UpdateVisibility()
{
	TArray<FPrimitiveSceneProxy*, TInlineAllocator<32>> ShowProxies;
	TArray<FPrimitiveSceneProxy*, TInlineAllocator<32>> HideProxies;
	ForEachComponent<FFastGeoPrimitiveComponent>([&ShowProxies, &HideProxies](FFastGeoPrimitiveComponent& Component)
	{
		const bool bOldIsVisible = Component.IsVisible();
		Component.UpdateVisibility();
		const bool bIsVisible = Component.IsVisible();
		if (bIsVisible != bOldIsVisible)
		{
			if (FPrimitiveSceneProxy* SceneProxy = Component.GetSceneProxy())
			{
				if (bIsVisible)
				{
					ShowProxies.Add(SceneProxy);
				}
				else
				{
					HideProxies.Add(SceneProxy);
				}
			}
		}
	});

	if (!ShowProxies.IsEmpty() || !HideProxies.IsEmpty())
	{
		ENQUEUE_RENDER_COMMAND()([ShowProxies = MoveTemp(ShowProxies), HideProxies = MoveTemp(HideProxies)](FRHICommandListBase&)
		{
			for (FPrimitiveSceneProxy* Proxy : ShowProxies)
			{
				Proxy->SetDrawnInGame_RenderThread(true);
			}

			for (FPrimitiveSceneProxy* Proxy : HideProxies)
			{
				Proxy->SetDrawnInGame_RenderThread(false);
			}
		});
	}
}

#if WITH_EDITOR
FFastGeoComponent& FFastGeoComponentCluster::AddComponent(FFastGeoElementType InComponentType)
{
	FFastGeoComponent* NewComponent = nullptr;

	if (InComponentType == FFastGeoInstancedStaticMeshComponent::Type)
	{
		NewComponent = &InstancedStaticMeshComponents.Emplace_GetRef(InstancedStaticMeshComponents.Num());
	}
	else if (InComponentType == FFastGeoStaticMeshComponent::Type)
	{
		NewComponent = &StaticMeshComponents.Emplace_GetRef(StaticMeshComponents.Num());
	}
	else
	{
		unimplemented(); // Should never be reached, missing type handling
	}

	return *NewComponent;
}

bool FFastGeoComponentCluster::HasComponents() const
{
	return InstancedStaticMeshComponents.Num() > 0 || StaticMeshComponents.Num() > 0;
}
#endif