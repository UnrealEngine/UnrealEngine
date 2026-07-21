// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldPartition/WorldPartitionActorDeletionScope.h"

#if WITH_EDITOR

namespace
{
	static thread_local int32 GAllowNonUserManagedActorDeletionCount = 0;
}

FScopedAllowNonUserManagedActorDeletion::FScopedAllowNonUserManagedActorDeletion()
{
	++GAllowNonUserManagedActorDeletionCount;
}

FScopedAllowNonUserManagedActorDeletion::~FScopedAllowNonUserManagedActorDeletion()
{
	check(GAllowNonUserManagedActorDeletionCount > 0);
	--GAllowNonUserManagedActorDeletionCount;
}

bool FScopedAllowNonUserManagedActorDeletion::IsAllowed()
{
	return GAllowNonUserManagedActorDeletionCount > 0;
}

#endif
