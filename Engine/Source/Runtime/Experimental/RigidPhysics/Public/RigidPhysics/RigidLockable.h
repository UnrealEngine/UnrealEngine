// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"
#include "RigidPhysics/RigidTyped.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	class UE_INTERNAL IRigidLockable : public IRigidTyped
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(RIGIDPHYSICS_API, IRigidLockable);

		UE_INTERNAL IRigidLockable()
		{
		}

		UE_INTERNAL virtual ~IRigidLockable()
		{
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void Lock(ERigidLockType InLockType) const = 0;
		UE_INTERNAL RIGIDPHYSICS_API virtual void Unlock(ERigidLockType InLockType) const = 0;
	};
}

#endif // UE_RIGIDPHYSICS_API_ENABLED