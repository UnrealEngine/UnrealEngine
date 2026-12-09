// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityContainer.h"

#include "Component.h"
#include "EntityQueryIterator.h"
#include "Entity.h"
#include "EntityRegistryLogging.h"
#include "HAL/IConsoleManager.h"
#include "VerseVM/VVMNames.h"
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

	template<class ObjectType, typename VisitorType>
	void ForEachObjectClass(TNotNull<ObjectType*> Object, VisitorType&& Visitor)
	{
		if (UClass* Class = Object->GetClass())
		{
			while (Class)
			{
				Visitor(Class);
				if (Class != ObjectType::StaticClass())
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

#if WITH_EDITOR
FName UEntityContainer::MakeClassKeyName(TNotNull<const UClass*> Class)
{
	static const FStringView ReinstPrefix = TEXTVIEW("REINST_");
	static const FStringView VerseDeadPrefix = ::Verse::Names::GetVerseDeadPrefix();
	static const int32 MinLen = FMath::Min(ReinstPrefix.Len(), VerseDeadPrefix.Len());

	const FName ClassName = Class->GetFName();

	const FNameEntry* Entry = ClassName.GetDisplayNameEntry();
	const int32 NameLength = Entry->GetNameLength();
	if (NameLength > MinLen) // Maybe we could gate this behind smth like CLASS_NewerVersionExists | CLASS_Deprecated, but there are many edge cases.
	{
		TCHAR Buffer[NAME_SIZE];
		Entry->GetName(Buffer);
		const FStringView PlainName(Buffer, NameLength);

		if (PlainName.StartsWith(ReinstPrefix, ESearchCase::CaseSensitive))
		{
			return FName(PlainName.RightChop(ReinstPrefix.Len()), NAME_NO_NUMBER_INTERNAL);
		}
		if (PlainName.StartsWith(VerseDeadPrefix, ESearchCase::CaseSensitive))
		{
			return FName(PlainName.RightChop(VerseDeadPrefix.Len()), NAME_NO_NUMBER_INTERNAL);
		}
	}

	// The prefixed cases cannot recover the original name number, so this case must not do it either.
	return FName(ClassName, NAME_NO_NUMBER_INTERNAL);
}
#endif // WITH_EDITOR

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
	EntityContainer::ForEachObjectClass<verse::entity>(Entity, [this, Entity](UClass* Class)
	{
		EntityTypeToEntitiesMap.FindOrAdd(Class).AddEntity(Entity);
	});
}

void UEntityContainer::UnregisterEntity(TNotNull<verse::entity*> Entity)
{
	EntityContainer::ForEachObjectClass<verse::entity>(Entity, [this, Entity](UClass* Class)
	{
		const TClassKey<verse::entity> Key(Class);
		FEntityContainerElement* ResultElement = EntityTypeToEntitiesMap.Find(Key);
		if (ResultElement != nullptr)
		{
			ResultElement->RemoveEntity(Entity);
			if (ResultElement->IsEmpty())
			{
				EntityTypeToEntitiesMap.Remove(Key);
			}
		}
	});

	if (EntityContainer::bCacheOnReceiveState)
	{
		EntityToOnReceiveComponentCount.Remove(Entity);
	}
}

void UEntityContainer::RegisterComponentForEntity(TNotNull<verse::component*> Component, TNotNull<verse::entity*> Entity)
{
	EntityContainer::ForEachObjectClass<verse::component>(Component, [this, Entity](UClass* Class)
	{
		ComponentTypeToEntitiesMap.FindOrAdd(Class).AddEntity(Entity);
	});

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
	const bool bDidComponentImplementOnReceive = EntityContainer::DoesComponentOverrideOnReceiveImpl(Component);

	EntityContainer::ForEachObjectClass<verse::component>(Component, [this, Entity](UClass* Class)
	{
		const TClassKey<verse::component> Key(Class);
		FEntityContainerElement* ResultElement = ComponentTypeToEntitiesMap.Find(Key);
		if (ResultElement != nullptr)
		{
			ResultElement->RemoveEntity(Entity);
			if (ResultElement->IsEmpty())
			{
				ComponentTypeToEntitiesMap.Remove(Key);
			}
		}
	});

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
