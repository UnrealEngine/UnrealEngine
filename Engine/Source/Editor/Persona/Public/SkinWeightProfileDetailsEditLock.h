// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtr.h"

class USkeletalMesh;

/** Locks skin weight profiles from being edited via details during its lifetime */
class FSkinWeightProfileDetailsEditLock
	: FNoncopyable
{
public:
	PERSONA_API explicit FSkinWeightProfileDetailsEditLock(const USkeletalMesh* InMesh);
	PERSONA_API ~FSkinWeightProfileDetailsEditLock();

	/** True while a lock is currently held for InMesh. */
	PERSONA_API static bool IsLocked(const USkeletalMesh* InMesh);

private:
	TWeakObjectPtr<const USkeletalMesh> Mesh;
};
