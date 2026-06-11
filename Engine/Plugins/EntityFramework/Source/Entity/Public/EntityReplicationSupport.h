// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/Delegate.h"
#include "UObject/Interface.h"

#include "EntityReplicationSupport.generated.h"

class ULevel;

namespace verse
{
class entity;
}

/**
 * Minimal API to access ALevelEntity from the Entity module to add and destroy replicated entities.
 */
UINTERFACE()
class UEntityReplicationSupport : public UInterface
{
	GENERATED_BODY()
};
class IEntityReplicationSupport
{
	GENERATED_BODY()

public:

	ENTITY_API static IEntityReplicationSupport* GetReplicationSupportForLevel(ULevel* Level);

protected:

	using FGetReplicationSupportForLevelDelegate = TDelegate<IEntityReplicationSupport*(ULevel* Level)>;
	ENTITY_API static FGetReplicationSupportForLevelDelegate GetReplicationSupportForLevelDelegate;
};
