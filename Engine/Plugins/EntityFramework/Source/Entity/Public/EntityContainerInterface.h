// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Interface.h"

#include "EntityContainerInterface.generated.h"

namespace verse
{
	class entity;
}

UINTERFACE(MinimalAPI)
class UEntityContainerInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

class IEntityContainerInterface
{
	GENERATED_IINTERFACE_BODY()

public:
	virtual TNotNull<const UObject*> GetContainerObject() const = 0;
	virtual TNotNull<verse::entity*> GetContainedEntity() const = 0;

	/**
	 * Delegate fired when entities from a given EntityContainer are about to be added to the scene.
	 */
	static ENTITY_API TMulticastDelegate<void(TNotNull<IEntityContainerInterface*>)> OnAddEntitiesToScene;

	/**
	 * Delegate fired when entities from a given EntityContainer are about to be removed from the scene.
	 */
	static ENTITY_API TMulticastDelegate<void(TNotNull<IEntityContainerInterface*>)> OnRemoveEntitiesFromScene;
};
