// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_ObjectBase.h"
#include "Math/MathFwd.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtr.h"

#include "EnvQueryItemType_Entity.generated.h"

namespace verse { class entity; }

/**
 * EQS item type that stores a Scene Graph entity. Location, rotation and forward come from the
 * entity's transform_component. Registered as the item type of entity queriers by the EntityEQS module.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Entity Item Type"))
class UEnvQueryItemType_Entity : public UEnvQueryItemType_ObjectBase
{
	GENERATED_BODY()

public:
	typedef const FWeakObjectPtr& FValueType;

	ENTITYEQS_API UEnvQueryItemType_Entity();

	/** Entity stored in the item. Null when the entity is gone. */
	ENTITYEQS_API static verse::entity* GetValue(const uint8* RawData);
	ENTITYEQS_API static void SetValue(uint8* RawData, const FWeakObjectPtr& Value);

	/** False when Entity is null, not in the scene, or has no transform_component. UE coordinates. Game thread. */
	ENTITYEQS_API static bool GetEntityTransform(const verse::entity* Entity, FTransform& OutTransform);

	ENTITYEQS_API static void SetContextHelper(FEnvQueryContextData& ContextData, const verse::entity* SingleEntity);
	ENTITYEQS_API static void SetContextHelper(FEnvQueryContextData& ContextData, TConstArrayView<verse::entity*> MultipleEntities);

	/**
	 * An entity that leaves the scene or is destroyed after its item was generated (time-sliced query) gives
	 * FAISystem::InvalidLocation / InvalidRotation, as UEnvQueryItemType_Actor does for a destroyed actor. Its score can
	 * stretch the normalization of a scoring-only distance test; use a Filter or FilterAndScore distance test with a max
	 * value to drop such items.
	 */
	ENTITYEQS_API virtual FVector GetItemLocation(const uint8* RawData) const override;
	ENTITYEQS_API virtual FRotator GetItemRotation(const uint8* RawData) const override;
	ENTITYEQS_API virtual UObject* GetItemObject(const uint8* RawData) const override;
	ENTITYEQS_API virtual void SetObjectContext(FEnvQueryContextData& ContextData, const UObject* Object) const override;
	ENTITYEQS_API virtual UClass* GetBlackboardObjectClass() const override;
	ENTITYEQS_API virtual void AddObjectToIgnoreList(const UObject& Object, FCollisionQueryParams& InOutParams) const override;

	// FindNavigationData is not overridden: Scene Graph entities have no navigation agent yet, so entity queriers
	// use the default navigation data (the base implementation returns null).
	// @todo EntityEQS: select the navigation data of the entity's navigation agent once entities support one.
	ENTITYEQS_API virtual bool GetObjectForward(const UObject& Object, FVector& OutForward) const override;
};
