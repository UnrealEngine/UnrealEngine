// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnvironmentQuery/Items/EnvQueryItemType_ObjectBase.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Object.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "BehaviorTree/BlackboardData.h"
#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnvQueryItemType_ObjectBase)

namespace UE::AI::EQS::Private
{
	/**
	 * Returns false when Object must not be written into the selected object key, for example entity items
	 * with a key that was picked while the query returned actors.
	 * Actor item types keep the class-level rule they always had: any actor can go into a narrower actor key (e.g. APawn).
	 * Other item types store only an object of the key class.
	 */
	bool CanStoreInObjectKey(const UBlackboardComponent& Blackboard, const FBlackboardKeySelector& KeySelector, const UClass& ItemObjectClass, const UObject* Object)
	{
		const UBlackboardData* BlackboardAsset = Blackboard.GetBlackboardAsset();
		const FBlackboardEntry* Entry = BlackboardAsset ? BlackboardAsset->GetKey(KeySelector.GetSelectedKeyID()) : nullptr;
		const UBlackboardKeyType_Object* KeyType = Entry ? Cast<const UBlackboardKeyType_Object>(Entry->KeyType) : nullptr;
		const UClass* KeyClass = KeyType ? KeyType->BaseClass.Get() : nullptr;
		if (KeyClass == nullptr)
		{
			return true;
		}

		if (ItemObjectClass.IsChildOf(AActor::StaticClass()))
		{
			return ItemObjectClass.IsChildOf(KeyClass) || KeyClass->IsChildOf(&ItemObjectClass);
		}

		return Object == nullptr || Object->IsA(KeyClass);
	}
}

UObject* UEnvQueryItemType_ObjectBase::GetItemObject(const uint8* RawData) const
{
	return nullptr;
}

void UEnvQueryItemType_ObjectBase::SetObjectContext(FEnvQueryContextData& ContextData, const UObject* Object) const
{
}

UClass* UEnvQueryItemType_ObjectBase::GetBlackboardObjectClass() const
{
	return nullptr;
}

void UEnvQueryItemType_ObjectBase::AddObjectToIgnoreList(const UObject& Object, FCollisionQueryParams& InOutParams) const
{
}

bool UEnvQueryItemType_ObjectBase::GetObjectGameplayTags(const UObject& Object, bool bSearchComponents, FGameplayTagContainer& OutTags) const
{
	return false;
}

const ANavigationData* UEnvQueryItemType_ObjectBase::FindNavigationData(const UNavigationSystemV1& NavSys, const UObject& Object) const
{
	return nullptr;
}

bool UEnvQueryItemType_ObjectBase::GetObjectForward(const UObject& Object, FVector& OutForward) const
{
	return false;
}

void UEnvQueryItemType_ObjectBase::AddBlackboardFilters(FBlackboardKeySelector& KeySelector, UObject* FilterOwner) const
{
	Super::AddBlackboardFilters(KeySelector, FilterOwner);
	if (UClass* BlackboardObjectClass = GetBlackboardObjectClass())
	{
		KeySelector.AddObjectFilter(FilterOwner, GetClass()->GetFName(), BlackboardObjectClass);
	}
}

bool UEnvQueryItemType_ObjectBase::StoreInBlackboard(FBlackboardKeySelector& KeySelector, UBlackboardComponent* Blackboard, const uint8* RawData) const
{
	// Callers can have no blackboard to store into (e.g. a behavior tree running without one); fail soft.
	if (Blackboard == nullptr)
	{
		return false;
	}

	bool bStored = Super::StoreInBlackboard(KeySelector, Blackboard, RawData);
	const UClass* BlackboardObjectClass = GetBlackboardObjectClass();
	if (!bStored && KeySelector.SelectedKeyType == UBlackboardKeyType_Object::StaticClass() && BlackboardObjectClass != nullptr)
	{
		UObject* MyObject = GetItemObject(RawData);
		if (UE::AI::EQS::Private::CanStoreInObjectKey(*Blackboard, KeySelector, *BlackboardObjectClass, MyObject))
		{
			Blackboard->SetValue<UBlackboardKeyType_Object>(KeySelector.GetSelectedKeyID(), MyObject);
			bStored = true;
		}
	}

	return bStored;
}

FString UEnvQueryItemType_ObjectBase::GetDescription(const uint8* RawData) const
{
	const UObject* Object = GetItemObject(RawData);
	return GetNameSafe(Object);
}
