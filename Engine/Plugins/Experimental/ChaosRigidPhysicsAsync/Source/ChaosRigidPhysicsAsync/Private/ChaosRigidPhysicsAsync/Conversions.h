// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "BodySetupEnums.h"
#include "Chaos/Particles.h"

namespace Chaos::Rigids::Async
{
	inline Chaos::EChaosCollisionTraceFlag ConvertCollisionTraceFlag(const ECollisionTraceFlag InFlag)
	{
		switch (InFlag)
		{
			case ECollisionTraceFlag::CTF_UseDefault:
				return Chaos::EChaosCollisionTraceFlag::Chaos_CTF_UseDefault;
			case ECollisionTraceFlag::CTF_UseSimpleAndComplex:
				return Chaos::EChaosCollisionTraceFlag::Chaos_CTF_UseSimpleAndComplex;
			case ECollisionTraceFlag::CTF_UseSimpleAsComplex:
				return Chaos::EChaosCollisionTraceFlag::Chaos_CTF_UseSimpleAsComplex;
			case ECollisionTraceFlag::CTF_UseComplexAsSimple:
				return Chaos::EChaosCollisionTraceFlag::Chaos_CTF_UseComplexAsSimple;
			case ECollisionTraceFlag::CTF_MAX:
				return Chaos::EChaosCollisionTraceFlag::Chaos_CTF_MAX;
			default:
			{
				ensure(false);
				return Chaos::EChaosCollisionTraceFlag::Chaos_CTF_UseDefault;
			}
		}
	}
} // namespace Chaos::Rigids::Async

#endif // UE_RIGIDPHYSICS_API_ENABLED
