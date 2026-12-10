// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
