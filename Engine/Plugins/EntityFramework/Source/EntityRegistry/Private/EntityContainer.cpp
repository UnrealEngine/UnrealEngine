// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityContainer.h"

#include "Component.h"
#include "EntityQueryIterator.h"
#include "Entity.h"
#include "EntityRegistryLogging.h"
#include "HAL/IConsoleManager.h"
#include "VerseVM/VVMVerseClass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityContainer)

namespace EntityContainer
{
	static bool bCacheOnReceiveState = true;
	static FAutoConsoleVariableRef CVarCacheOnReceiveState(
		TEXT("EntityContainer.CacheOnReceiveState"), bCacheOnReceiveState,
		TEXT("Whether scene event dispatch skips components/entities without an OnReceive override."));

	inline bool DoesComponentOverrideOnReceiveImpl(TNotNull<const verse::component*> Component)
	{
		return CastChecked<UVerseClass>(Component->GetClass())->OverridesSceneEventOnReceive();
	}

	template<class BaseClass>
	void GetObjectClassHierarchySet(TNotNull<BaseClass*> Object, TSet<TNotNull<UClass*>>& OutClasses)
	{
		OutClasses.Empty();
		if (UClass* Class = Object->GetClass())
		{
			while (Class)
			{
				OutClasses.Add(Class);
				if (Class != BaseClass::StaticClass())
				{
					Class = Class->GetSuperClass();
				}
				else
				{
					break;
				}
			}
		}
		else
		{
			ENTITYREGISTRY_LOGF(Warning, "Expecting object (%ls) to have a valid class.", *Object->GetName());
		}
	}
}

UEntityContainer::~UEntityContainer()
{
	if (EntityTypeToEntitiesMap.IsEmpty() == false)
	{
		ENTITYREGISTRY_LOGF(Display, "Expecting no registered entities at this point, clearing the registered elements.");
		EntityTypeToEntitiesMap.Empty();
	}

	if (ComponentTypeToEntitiesMap.IsEmpty() == false)
	{
		ENTITYREGISTRY_LOGF(Display, "Expecting no registered entities at this point, clearing the registered elements.");
		ComponentTypeToEntitiesMap.Empty();
	}
}

void UEntityContainer::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(EntityTypeToEntitiesMap.GetAllocatedSize() + 
		ComponentTypeToEntitiesMap.GetAllocatedSize() + 
		EntityToOnReceiveComponentCount.GetAllocatedSize());
}

void UEntityContainer::RegisterEntity(TNotNull<verse::entity*> Entity)
{
	TSet<TNotNull<UClass*>> EntityClasses;
	EntityContainer::GetObjectClassHierarchySet<verse::entity>(Entity, EntityClasses);

	for (UClass* Class : EntityClasses)
	{
		EntityTypeToEntitiesMap.FindOrAdd(Class).AddEntity(Entity);
	}
}

void UEntityContainer::UnregisterEntity(TNotNull<verse::entity*> Entity)
{
	TSet<TNotNull<UClass*>> EntityClasses;
	EntityContainer::GetObjectClassHierarchySet<verse::entity>(Entity, EntityClasses);

	for (UClass* Class : EntityClasses)
	{
		FEntityContainerElement* ResultElement = EntityTypeToEntitiesMap.Find(Class);
		if (ResultElement != nullptr)
		{
			ResultElement->RemoveEntity(Entity);
			if (ResultElement->IsEmpty())
			{
				EntityTypeToEntitiesMap.Remove(Class);
			}
		}
	}

	if (EntityContainer::bCacheOnReceiveState)
	{
		EntityToOnReceiveComponentCount.Remove(Entity);
	}
}

void UEntityContainer::RegisterComponentForEntity(TNotNull<verse::component*> Component, TNotNull<verse::entity*> Entity)
{
	TSet<TNotNull<UClass*>> ComponentClasses;
	EntityContainer::GetObjectClassHierarchySet<verse::component>(Component, ComponentClasses);

	for (UClass* Class : ComponentClasses)
	{
		ComponentTypeToEntitiesMap.FindOrAdd(Class).AddEntity(Entity);
	}

	if (EntityContainer::bCacheOnReceiveState)
	{
		if (EntityContainer::DoesComponentOverrideOnReceiveImpl(Component))
		{
			EntityToOnReceiveComponentCount.FindOrAdd(Entity, 0) += 1;
		}
	}
}

void UEntityContainer::UnregisterComponentForEntity(TNotNull<verse::component*> Component, TNotNull<verse::entity*> Entity)
{
	TSet<TNotNull<UClass*>> ComponentClasses;
	EntityContainer::GetObjectClassHierarchySet<verse::component>(Component, ComponentClasses);
	const bool bDidComponentImplementOnReceive = EntityContainer::DoesComponentOverrideOnReceiveImpl(Component);

	for (UClass* Class : ComponentClasses)
	{
		FEntityContainerElement* ResultElement = ComponentTypeToEntitiesMap.Find(Class);
		if (ResultElement != nullptr)
		{
			ResultElement->RemoveEntity(Entity);
			if (ResultElement->IsEmpty())
			{
				ComponentTypeToEntitiesMap.Remove(Class);
			}
		}
	}

	if (EntityContainer::bCacheOnReceiveState)
	{
		if (bDidComponentImplementOnReceive)
		{
			if (const int* CountResult = EntityToOnReceiveComponentCount.Find(Entity))
			{
				const int NewCount = (*CountResult) - 1;
				ensure(NewCount >= 0); // If this fires, check the increment logic in RegisterComponentForEntity to ensure we are adding/removing symmetrically.
	
				if (NewCount > 0)
				{
					EntityToOnReceiveComponentCount[Entity] = NewCount;
				}
				else
				{
					EntityToOnReceiveComponentCount.Remove(Entity);
				}
			}
		}
	}
}

verse::entity_query_iterator* UEntityContainer::GetEntitiesOfTypeIterator(TSubclassOf<verse::entity> EntityType) const
{
	const FEntityContainerElement* ResultElement = EntityTypeToEntitiesMap.Find(EntityType);
	if (ResultElement == nullptr)
	{
		return nullptr;
	}

	verse::entity_query_iterator* IteratorOut = NewObject<verse::entity_query_iterator>(GetTransientPackage());
	check(IteratorOut);
	ResultElement->InitializeIterator(*IteratorOut);
	return IteratorOut;
}

verse::entity_query_iterator* UEntityContainer::GetEntitiesWithComponentIterator(TSubclassOf<verse::component> ComponentType) const
{
	const FEntityContainerElement* ResultElement = ComponentTypeToEntitiesMap.Find(ComponentType);
	if (ResultElement == nullptr)
	{
		return nullptr;
	}

	verse::entity_query_iterator* IteratorOut = NewObject<verse::entity_query_iterator>(GetTransientPackage());
	check(IteratorOut);
	ResultElement->InitializeIterator(*IteratorOut);
	return IteratorOut;
}

void UEntityContainer::GetEntitiesOfType(TArray<TNonNullPtr<verse::entity>>& EntitiesOut, TSubclassOf<verse::entity> EntityType) const
{
	const FEntityContainerElement* ResultElement = EntityTypeToEntitiesMap.Find(EntityType);
	if (ResultElement == nullptr)
	{
		return;
	}

	EntitiesOut = ResultElement->GetEntitiesCopy();
}

void UEntityContainer::GetEntitiesWithComponentOfType(TArray<TNonNullPtr<verse::entity>>& EntitiesOut, TSubclassOf<verse::component> ComponentType) const
{
	const FEntityContainerElement* ResultElement = ComponentTypeToEntitiesMap.Find(ComponentType);
	if (ResultElement == nullptr)
	{
		return;
	}

	EntitiesOut = ResultElement->GetEntitiesCopy();
}

bool UEntityContainer::DoesEntityHaveOnReceiveComponent(const TNotNull<const verse::entity*> Entity) const
{
	if (!EntityContainer::bCacheOnReceiveState)
	{
		return true;
	}

	// Note: we remove entries when count goes to 0 in UnregisterComponentForEntity
	return EntityToOnReceiveComponentCount.Contains(Entity);
}

bool UEntityContainer::DoesComponentOverrideOnReceive(const TNotNull<const verse::component*> Component) const
{
	if (!EntityContainer::bCacheOnReceiveState)
	{
		return true;
	}

	return EntityContainer::DoesComponentOverrideOnReceiveImpl(Component);
}
