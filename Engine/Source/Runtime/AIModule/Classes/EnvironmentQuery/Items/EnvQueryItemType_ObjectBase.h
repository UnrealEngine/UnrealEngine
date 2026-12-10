// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_VectorBase.h"
#include "EnvQueryItemType_ObjectBase.generated.h"

class ANavigationData;
class UBlackboardComponent;
class UNavigationSystemV1;
struct FBlackboardKeySelector;
struct FCollisionQueryParams;
struct FEnvQueryContextData;
struct FGameplayTagContainer;

/**
 * Base for item types that store a reference to an object (actors and non-actor objects alike).
 * The virtual hooks let EQS tests, generators and contexts work on any such object without
 * knowing its concrete type.
 * Derived item types must also implement GetItemLocation and GetItemRotation from the vector base:
 * rotation contexts (e.g. the ArcDirection of the OnCircle generator) read the rotation of the object.
 */
UCLASS(Abstract, MinimalAPI)
class UEnvQueryItemType_ObjectBase : public UEnvQueryItemType_VectorBase
{
	GENERATED_BODY()

public:
	/** Object stored in the item. Null when the object is gone. */
	AIMODULE_API virtual UObject* GetItemObject(const uint8* RawData) const;

	/**
	 * Writes one object as the only value of a context. Used by the Querier context.
	 * Overrides must fill ContextData (value type, value count and raw data). Base: nothing, so the
	 * Querier context falls back to its actor path.
	 */
	AIMODULE_API virtual void SetObjectContext(FEnvQueryContextData& ContextData, const UObject* Object) const;

	/**
	 * Class accepted by the blackboard object key filter. Base: null, which adds no object key filter
	 * and stores no object in a blackboard. Item types that store objects in a blackboard must override
	 * this with their narrowest object class.
	 */
	AIMODULE_API virtual UClass* GetBlackboardObjectClass() const;

	/** Makes a scene query ignore the object. Base: nothing. */
	AIMODULE_API virtual void AddObjectToIgnoreList(const UObject& Object, FCollisionQueryParams& InOutParams) const;

	/** Returns false when the object has no gameplay tag source. Base: false. */
	AIMODULE_API virtual bool GetObjectGameplayTags(const UObject& Object, bool bSearchComponents, FGameplayTagContainer& OutTags) const;

	/** Navigation data for the object as a nav agent. Null means "use the default". Base: null. */
	AIMODULE_API virtual const ANavigationData* FindNavigationData(const UNavigationSystemV1& NavSys, const UObject& Object) const;

	/**
	 * Forward direction of the object, as a unit vector. Returns false when the object has none. Base: false.
	 * Callers normalize the result, and treat a zero vector as no forward direction.
	 */
	AIMODULE_API virtual bool GetObjectForward(const UObject& Object, FVector& OutForward) const;

	AIMODULE_API virtual void AddBlackboardFilters(FBlackboardKeySelector& KeySelector, UObject* FilterOwner) const override;
	AIMODULE_API virtual bool StoreInBlackboard(FBlackboardKeySelector& KeySelector, UBlackboardComponent* Blackboard, const uint8* RawData) const override;
	AIMODULE_API virtual FString GetDescription(const uint8* RawData) const override;
};
