// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityContainer.h"

#include "Component.h"
#include "EntityQueryIterator.h"
#include "Entity.h"
#include "EntityRegistryLogging.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityContainer)

namespace EntityContainer
{
	static bool bCacheOnReceiveState = true;
	static FAutoConsoleVariableRef CVarCacheOnReceiveState(
		TEXT("EntityContainer.CacheOnReceiveState"), bCacheOnReceiveState,
		TEXT("Whether to cache component/entity OnReceive status."));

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
			ENTITYREGISTRY_LOG(Warning, TEXT("Expecting object (%s) to have a valid class."), *Object->GetName());
		}
	}
}

UEntityContainer::~UEntityContainer()
{
	if (EntityTypeToEntitiesMap.IsEmpty() == false)
	{
		ENTITYREGISTRY_LOG(Display, TEXT("Expecting no registered entities at this point, clearing the registered elements."));
		EntityTypeToEntitiesMap.Empty();
	}

	if (ComponentTypeToEntitiesMap.IsEmpty() == false)
	{
		ENTITYREGISTRY_LOG(Display, TEXT("Expecting no registered entities at this point, clearing the registered elements."));
		ComponentTypeToEntitiesMap.Empty();
	}
}

void UEntityContainer::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(EntityTypeToEntitiesMap.GetAllocatedSize() + 
		ComponentTypeToEntitiesMap.GetAllocatedSize() + 
		ComponentClassesOverrideOnReceive.GetAllocatedSize() +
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

	EntityToOnReceiveComponentCount.Remove(Entity);
}

void UEntityContainer::RegisterComponentForEntity(TNotNull<verse::component*> Component, TNotNull<verse::entity*> Entity)
{
	TSet<TNotNull<UClass*>> ComponentClasses;
	EntityContainer::GetObjectClassHierarchySet<verse::component>(Component, ComponentClasses);

	for (UClass* Class : ComponentClasses)
	{
		ComponentTypeToEntitiesMap.FindOrAdd(Class).AddEntity(Entity);
	}

	// Cache OnReceive override state
	if (EntityContainer::bCacheOnReceiveState)
	{
		if (!ComponentClassesOverrideOnReceive.Contains(Component->GetClass()))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(RegisterComponentForEntity_OnReceiveCache);

			// Set to true when we can't detect OnReceive for some reason.
			static bool bForceAllOverrides = false;

			// Get and cache the UE name of the OnReceive function.
			static const FName OnReceiveUEName = [&]() -> FName
			{
				const UVerseClass* ComponentBaseClass = Cast<UVerseClass>(verse::component::StaticClass());
				const FName* FoundName = ComponentBaseClass ? ComponentBaseClass->DisplayNameToUENameFunctionMap.Find(TEXT("OnReceive")) : nullptr;
				if (!ensureMsgf(FoundName, TEXT("UEntityContainer::RegisterComponentForEntity cannot properly detect the presence of OnReceive in a UVerseClass.")))
				{
					bForceAllOverrides = true;
				}
				return FoundName ? *FoundName : FName();
			}();

			bool bOverridesOnReceive = bForceAllOverrides;

			if (!bOverridesOnReceive)
			{
				for (const UClass* Class : ComponentClasses)
				{
					if (Class != verse::component::StaticClass())
					{
						const UVerseClass* VerseClass = StaticCast<const UVerseClass*>(Class);
						const UFunction* OnReceiveFunction = VerseClass->FindFunctionByName(OnReceiveUEName, EIncludeSuperFlag::ExcludeSuper);

						if (OnReceiveFunction)
						{
							bOverridesOnReceive = true;
							break;
						}
					}
				}
			}

			ComponentClassesOverrideOnReceive.Add(Component->GetClass(), bOverridesOnReceive);
		}

		if (ComponentClassesOverrideOnReceive.FindChecked(Component->GetClass()))
		{
			EntityToOnReceiveComponentCount.FindOrAdd(Entity, 0) += 1;
		}
	}
}

void UEntityContainer::UnregisterComponentForEntity(TNotNull<verse::component*> Component, TNotNull<verse::entity*> Entity)
{
	TSet<TNotNull<UClass*>> ComponentClasses;
	EntityContainer::GetObjectClassHierarchySet<verse::component>(Component, ComponentClasses);
	const bool bDidComponentImplementOnReceive = EntityContainer::bCacheOnReceiveState && DoesComponentOverrideOnReceive(Component);

	for (UClass* Class : ComponentClasses)
	{
		FEntityContainerElement* ResultElement = ComponentTypeToEntitiesMap.Find(Class);
		if (ResultElement != nullptr)
		{
			ResultElement->RemoveEntity(Entity);
			if (ResultElement->IsEmpty())
			{
				ComponentTypeToEntitiesMap.Remove(Class);
				ComponentClassesOverrideOnReceive.Remove(Class);
			}
		}
	}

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

	const bool* Overrides = ComponentClassesOverrideOnReceive.Find(Component->GetClass());
	// If we don't have results, we should just say yes because we can't reason about this component. This means it is from a different registry most likely.
	return !Overrides || *Overrides;
}
