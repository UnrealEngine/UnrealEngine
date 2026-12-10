// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_ObjectBase.h"

#include "MockEnvQueryObjectItemType.generated.h"

class ANavigationData;
class UNavigationSystemV1;
struct FCollisionQueryParams;
struct FEnvQueryContextData;
struct FWeakObjectPtr;

/** Plain (non-actor) object used as an EQS querier and item in tests. */
UCLASS(HideDropdown)
class UMockEnvQueryObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FVector Location = FVector::ZeroVector;

	UPROPERTY()
	FVector Forward = FVector::ForwardVector;
};

UCLASS(HideDropdown)
class UMockEnvQueryObjectChild : public UMockEnvQueryObject
{
	GENERATED_BODY()
};

/** Item type storing a UMockEnvQueryObject as a weak pointer. Records the calls to its ignore-list and navigation hooks. */
UCLASS(HideDropdown)
class UMockEnvQueryItemType_Object : public UEnvQueryItemType_ObjectBase
{
	GENERATED_BODY()

public:
	typedef const FWeakObjectPtr& FValueType;

	UMockEnvQueryItemType_Object(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	static UMockEnvQueryObject* GetValue(const uint8* RawData);
	static void SetValue(uint8* RawData, const FWeakObjectPtr& Value);

	virtual FVector GetItemLocation(const uint8* RawData) const override;
	virtual FRotator GetItemRotation(const uint8* RawData) const override;
	virtual UObject* GetItemObject(const uint8* RawData) const override;
	virtual void SetObjectContext(FEnvQueryContextData& ContextData, const UObject* Object) const override;
	virtual UClass* GetBlackboardObjectClass() const override;
	virtual void AddObjectToIgnoreList(const UObject& Object, FCollisionQueryParams& InOutParams) const override;
	virtual const ANavigationData* FindNavigationData(const UNavigationSystemV1& NavSys, const UObject& Object) const override;
	virtual bool GetObjectForward(const UObject& Object, FVector& OutForward) const override;

	/** Objects passed to AddObjectToIgnoreList since the last reset, in call order. Compared by address only. Game thread only. */
	static TArray<const UObject*> IgnoreListObjects;

	/** Returned by FindNavigationData. Game thread only. */
	static const ANavigationData* NavigationDataToReturn;

	/** Number of FindNavigationData calls since the last reset. Game thread only. */
	static int32 NumFindNavigationDataCalls;

	static void ResetRecordedCalls();
};

/**
 * Item type storing a UMockEnvQueryObject that keeps the UEnvQueryItemType_ObjectBase defaults:
 * no context written by SetObjectContext and no blackboard object class.
 */
UCLASS(HideDropdown)
class UMockEnvQueryItemType_BaseObject : public UEnvQueryItemType_ObjectBase
{
	GENERATED_BODY()

public:
	UMockEnvQueryItemType_BaseObject(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	virtual FVector GetItemLocation(const uint8* RawData) const override;
	virtual UObject* GetItemObject(const uint8* RawData) const override;
};

/** Second item type, registered for UMockEnvQueryObjectChild to test that the most derived registration wins. */
UCLASS(HideDropdown)
class UMockEnvQueryItemType_ObjectChild : public UMockEnvQueryItemType_Object
{
	GENERATED_BODY()
};
