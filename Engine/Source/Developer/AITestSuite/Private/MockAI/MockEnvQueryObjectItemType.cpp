// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MockEnvQueryObjectItemType.h"
#include "AITypes.h"
#include "CollisionQueryParams.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "UObject/WeakObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MockEnvQueryObjectItemType)

TArray<const UObject*> UMockEnvQueryItemType_Object::IgnoreListObjects;
const ANavigationData* UMockEnvQueryItemType_Object::NavigationDataToReturn = nullptr;
int32 UMockEnvQueryItemType_Object::NumFindNavigationDataCalls = 0;

UMockEnvQueryItemType_Object::UMockEnvQueryItemType_Object(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ValueSize = sizeof(FWeakObjectPtr);
}

void UMockEnvQueryItemType_Object::ResetRecordedCalls()
{
	IgnoreListObjects.Reset();
	NavigationDataToReturn = nullptr;
	NumFindNavigationDataCalls = 0;
}

UMockEnvQueryObject* UMockEnvQueryItemType_Object::GetValue(const uint8* RawData)
{
	const FWeakObjectPtr& WeakObjPtr = GetValueFromMemory<FWeakObjectPtr>(RawData);
	return Cast<UMockEnvQueryObject>(WeakObjPtr.Get());
}

void UMockEnvQueryItemType_Object::SetValue(uint8* RawData, const FWeakObjectPtr& Value)
{
	SetValueInMemory<FWeakObjectPtr>(RawData, Value);
}

FVector UMockEnvQueryItemType_Object::GetItemLocation(const uint8* RawData) const
{
	const UMockEnvQueryObject* Object = GetValue(RawData);
	return Object ? Object->Location : FAISystem::InvalidLocation;
}

FRotator UMockEnvQueryItemType_Object::GetItemRotation(const uint8* RawData) const
{
	const UMockEnvQueryObject* Object = GetValue(RawData);
	return Object ? Object->Forward.Rotation() : FAISystem::InvalidRotation;
}

UObject* UMockEnvQueryItemType_Object::GetItemObject(const uint8* RawData) const
{
	return GetValue(RawData);
}

UClass* UMockEnvQueryItemType_Object::GetBlackboardObjectClass() const
{
	return UMockEnvQueryObject::StaticClass();
}

void UMockEnvQueryItemType_Object::SetObjectContext(FEnvQueryContextData& ContextData, const UObject* Object) const
{
	ContextData.ValueType = GetClass();
	ContextData.NumValues = 1;
	ContextData.RawData.SetNumZeroed(sizeof(FWeakObjectPtr));

	SetValue(ContextData.RawData.GetData(), Object);
}

void UMockEnvQueryItemType_Object::AddObjectToIgnoreList(const UObject& Object, FCollisionQueryParams& InOutParams) const
{
	IgnoreListObjects.Add(&Object);
	InOutParams.AddIgnoredSourceObject(&Object);
}

const ANavigationData* UMockEnvQueryItemType_Object::FindNavigationData(const UNavigationSystemV1& NavSys, const UObject& Object) const
{
	++NumFindNavigationDataCalls;
	return NavigationDataToReturn;
}

bool UMockEnvQueryItemType_Object::GetObjectForward(const UObject& Object, FVector& OutForward) const
{
	if (const UMockEnvQueryObject* MockObject = Cast<UMockEnvQueryObject>(&Object))
	{
		OutForward = MockObject->Forward;
		return true;
	}

	return false;
}

UMockEnvQueryItemType_BaseObject::UMockEnvQueryItemType_BaseObject(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ValueSize = sizeof(FWeakObjectPtr);
}

FVector UMockEnvQueryItemType_BaseObject::GetItemLocation(const uint8* RawData) const
{
	const UMockEnvQueryObject* Object = UMockEnvQueryItemType_Object::GetValue(RawData);
	return Object ? Object->Location : FAISystem::InvalidLocation;
}

UObject* UMockEnvQueryItemType_BaseObject::GetItemObject(const uint8* RawData) const
{
	return UMockEnvQueryItemType_Object::GetValue(RawData);
}
