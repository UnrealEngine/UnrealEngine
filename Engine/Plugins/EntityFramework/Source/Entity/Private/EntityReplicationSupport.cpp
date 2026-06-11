// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityReplicationSupport.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityReplicationSupport)

IEntityReplicationSupport::FGetReplicationSupportForLevelDelegate IEntityReplicationSupport::GetReplicationSupportForLevelDelegate;
IEntityReplicationSupport* IEntityReplicationSupport::GetReplicationSupportForLevel(ULevel* Level)
{
	return GetReplicationSupportForLevelDelegate.IsBound()
		? GetReplicationSupportForLevelDelegate.Execute(Level)
		: nullptr;
}
