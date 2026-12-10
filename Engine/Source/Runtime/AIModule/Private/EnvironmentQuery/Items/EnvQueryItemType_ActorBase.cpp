// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnvironmentQuery/Items/EnvQueryItemType_ActorBase.h"
#include "GameFramework/Actor.h"
#include "AI/Navigation/NavAgentInterface.h"
#include "CollisionQueryParams.h"
#include "GameplayTagAssetInterface.h"
#include "GameplayTagContainer.h"
#include "NavigationSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnvQueryItemType_ActorBase)

AActor* UEnvQueryItemType_ActorBase::GetActor(const uint8* RawData) const
{
	return NULL;
}

UObject* UEnvQueryItemType_ActorBase::GetItemObject(const uint8* RawData) const
{
	return GetActor(RawData);
}

UClass* UEnvQueryItemType_ActorBase::GetBlackboardObjectClass() const
{
	return AActor::StaticClass();
}

void UEnvQueryItemType_ActorBase::AddObjectToIgnoreList(const UObject& Object, FCollisionQueryParams& InOutParams) const
{
	if (const AActor* Actor = Cast<const AActor>(&Object))
	{
		InOutParams.AddIgnoredActor(Actor);
	}
}

bool UEnvQueryItemType_ActorBase::GetObjectGameplayTags(const UObject& Object, bool bSearchComponents, FGameplayTagContainer& OutTags) const
{
	const IGameplayTagAssetInterface* GameplayTagAssetInterface = Cast<const IGameplayTagAssetInterface>(&Object);
	if (bSearchComponents && GameplayTagAssetInterface == nullptr)
	{
		if (const AActor* Actor = Cast<const AActor>(&Object))
		{
			GameplayTagAssetInterface = Actor->FindComponentByInterface<const IGameplayTagAssetInterface>();
		}
	}

	if (GameplayTagAssetInterface == nullptr)
	{
		return false;
	}

	GameplayTagAssetInterface->GetOwnedGameplayTags(OutTags);
	return true;
}

const ANavigationData* UEnvQueryItemType_ActorBase::FindNavigationData(const UNavigationSystemV1& NavSys, const UObject& Object) const
{
	if (const INavAgentInterface* NavAgent = Cast<const INavAgentInterface>(&Object))
	{
		const FNavAgentProperties& NavAgentProps = NavAgent->GetNavAgentPropertiesRef();
		// Test that to avoid the GetNavDataForProps warning.
		if (NavAgentProps.IsValid() || NavAgentProps.PreferredNavData.IsValid())
		{
			return NavSys.GetNavDataForProps(NavAgentProps, NavAgent->GetNavAgentLocation());
		}
	}

	return nullptr;
}

bool UEnvQueryItemType_ActorBase::GetObjectForward(const UObject& Object, FVector& OutForward) const
{
	if (const AActor* Actor = Cast<const AActor>(&Object))
	{
		OutForward = Actor->GetActorForwardVector();
		return true;
	}

	return false;
}
