// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR
/**
 * Scope to allow World Partition actors that are normally not user-managed to be deleted via the editor actor-deletion path.
 */
class FScopedAllowNonUserManagedActorDeletion
{ 
public:
	ENGINE_API FScopedAllowNonUserManagedActorDeletion();
	ENGINE_API ~FScopedAllowNonUserManagedActorDeletion();

	ENGINE_API static bool IsAllowed();

private:
	FScopedAllowNonUserManagedActorDeletion(const FScopedAllowNonUserManagedActorDeletion&) = delete;
	FScopedAllowNonUserManagedActorDeletion& operator=(const FScopedAllowNonUserManagedActorDeletion&) = delete;
};
#endif
