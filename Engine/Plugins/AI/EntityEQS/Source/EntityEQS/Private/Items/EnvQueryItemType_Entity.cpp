// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Items/EnvQueryItemType_Entity.h"

#include "AITypes.h"
#include "CollisionQueryParams.h"
#include "CoreGlobals.h"
#include "Entity.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "SightPerceivable.h"
#include "TransformEntityComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnvQueryItemType_Entity)

UEnvQueryItemType_Entity::UEnvQueryItemType_Entity()
{
	ValueSize = sizeof(FWeakObjectPtr);
}

verse::entity* UEnvQueryItemType_Entity::GetValue(const uint8* RawData)
{
	const FWeakObjectPtr& WeakObjPtr = GetValueFromMemory<FWeakObjectPtr>(RawData);
	return Cast<verse::entity>(WeakObjPtr.Get());
}

void UEnvQueryItemType_Entity::SetValue(uint8* RawData, const FWeakObjectPtr& Value)
{
	SetValueInMemory<FWeakObjectPtr>(RawData, Value);
}

bool UEnvQueryItemType_Entity::GetEntityTransform(const verse::entity* Entity, FTransform& OutTransform)
{
	if (!Entity || !Entity->IsInScene())
	{
		return false;
	}

	const verse::transform_component* Transform = Entity->GetTransformComponent();
	if (!Transform)
	{
		return false;
	}

	// The tracked getter ensures when it runs off the game thread.
	OutTransform = IsInGameThread() ? Transform->GetGlobalFTransform() : Transform->GetGlobalFTransformDirect();
	return true;
}

void UEnvQueryItemType_Entity::SetContextHelper(FEnvQueryContextData& ContextData, const verse::entity* SingleEntity)
{
	ContextData.ValueType = UEnvQueryItemType_Entity::StaticClass();
	ContextData.NumValues = 1;
	ContextData.RawData.SetNumZeroed(sizeof(FWeakObjectPtr));

	SetValue(ContextData.RawData.GetData(), SingleEntity);
}

void UEnvQueryItemType_Entity::SetContextHelper(FEnvQueryContextData& ContextData, TConstArrayView<verse::entity*> MultipleEntities)
{
	ContextData.ValueType = UEnvQueryItemType_Entity::StaticClass();
	ContextData.NumValues = MultipleEntities.Num();
	ContextData.RawData.SetNumZeroed(sizeof(FWeakObjectPtr) * MultipleEntities.Num());

	uint8* RawData = ContextData.RawData.GetData();
	for (const verse::entity* Entity : MultipleEntities)
	{
		SetValue(RawData, Entity);
		RawData += sizeof(FWeakObjectPtr);
	}
}

FVector UEnvQueryItemType_Entity::GetItemLocation(const uint8* RawData) const
{
	FTransform Transform;
	return GetEntityTransform(GetValue(RawData), Transform) ? Transform.GetLocation() : FAISystem::InvalidLocation;
}

FRotator UEnvQueryItemType_Entity::GetItemRotation(const uint8* RawData) const
{
	FTransform Transform;
	return GetEntityTransform(GetValue(RawData), Transform) ? Transform.Rotator() : FAISystem::InvalidRotation;
}

UObject* UEnvQueryItemType_Entity::GetItemObject(const uint8* RawData) const
{
	return GetValue(RawData);
}

void UEnvQueryItemType_Entity::SetObjectContext(FEnvQueryContextData& ContextData, const UObject* Object) const
{
	SetContextHelper(ContextData, Cast<const verse::entity>(Object));
}

UClass* UEnvQueryItemType_Entity::GetBlackboardObjectClass() const
{
	return verse::entity::StaticClass();
}

void UEnvQueryItemType_Entity::AddObjectToIgnoreList(const UObject& Object, FCollisionQueryParams& InOutParams) const
{
	// AddEntityBodyExclusions takes a mutable entity, but only reads its bodies.
	verse::entity* Entity = const_cast<verse::entity*>(Cast<verse::entity>(&Object));
	if (!Entity)
	{
		return;
	}

	USightPerceivable::AddEntityBodyExclusions(Entity, InOutParams);
	// AddOwningActorExclusion ignores the actor of the entity or of its nearest actor-backed ancestor in its simulation.
	// VersePerception sight traces do the same.
	USightPerceivable::AddOwningActorExclusion(Entity->GetWorld(), Entity, InOutParams);
}

bool UEnvQueryItemType_Entity::GetObjectForward(const UObject& Object, FVector& OutForward) const
{
	FTransform Transform;
	if (!GetEntityTransform(Cast<verse::entity>(&Object), Transform))
	{
		return false;
	}

	OutForward = Transform.GetRotation().GetForwardVector();
	return true;
}
