// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityContainerElement.h"
#include "Templates/SubclassOf.h"
#include "UObject/Package.h"

#include <map>

#include "EntityContainer.generated.h"

#define UE_API ENTITYREGISTRY_API

class UEntityRegistry;
class UQueryIteratorBase;

namespace verse { class entity; }
namespace verse { class component; }

UCLASS(MinimalAPI)
class UEntityContainer : public UObject
{
	GENERATED_BODY()

public:
	UEntityContainer(){};
	UE_API virtual ~UEntityContainer();

	UEntityContainer(UEntityContainer&) = delete;
	UEntityContainer& operator=(UEntityContainer) = delete;

	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	// Registration
	UE_API void RegisterEntity(TNotNull<verse::entity*> Entity);
	UE_API void UnregisterEntity(TNotNull<verse::entity*> Entity);

	UE_API void RegisterComponentForEntity(TNotNull<verse::component*> Component, TNotNull<verse::entity*> Entity);
	UE_API void UnregisterComponentForEntity(TNotNull<verse::component*> Component, TNotNull<verse::entity*> Entity);

	// Getters
	UE_API verse::entity_query_iterator* GetEntitiesOfTypeIterator(TSubclassOf<verse::entity> EntityType) const;
	UE_API verse::entity_query_iterator* GetEntitiesWithComponentIterator(TSubclassOf<verse::component> ComponentType) const;

	UE_API void GetEntitiesOfType(TArray<TNonNullPtr<verse::entity>>& EntitiesOut, TSubclassOf<verse::entity> EntityType) const;
	UE_API void GetEntitiesWithComponentOfType(TArray< TNonNullPtr<verse::entity>>& EntitiesOut, TSubclassOf<verse::component> ComponentType) const;

	UE_API bool DoesEntityHaveOnReceiveComponent(const TNotNull<const verse::entity*> Entity) const;
	UE_API bool DoesComponentOverrideOnReceive(const TNotNull<const verse::component*> Component) const;

private:
#if WITH_EDITOR
	template<typename BaseClass>
	struct TClassKey
	{

		TClassKey(const TSubclassOf<BaseClass> ClassType)
		{
			FString Name = ClassType.Get()->GetFName().GetPlainNameString();
			Name.RemoveFromStart(TEXT("REINST_"));
			Key = *Name;
		}

		TClassKey(UClass* Class)
			: TClassKey(TSubclassOf<BaseClass>(Class))
		{
		}

		bool operator==(const TClassKey<BaseClass>& Other) const
		{
			return Key == Other.Key;
		}

		friend uint32 GetTypeHash(TClassKey<BaseClass> InKey)
		{
			return GetTypeHash(InKey.Key);
		}
	private:
		FName Key;
	};
#else
	template<typename BaseClass>
	using TClassKey = TSubclassOf<BaseClass>;
#endif // WITH_EDITOR

	TMap<TClassKey<verse::entity>, FEntityContainerElement> EntityTypeToEntitiesMap;
	TMap<TClassKey<verse::component>, FEntityContainerElement> ComponentTypeToEntitiesMap;

	// The instance types of components that override OnReceive somewhere in their hierarchy.
	TMap<TClassKey<verse::component>, bool> ComponentClassesOverrideOnReceive;

	// Count of components on an entity that override OnReceive
	TMap<verse::entity*, int> EntityToOnReceiveComponentCount;
};

#undef UE_API
