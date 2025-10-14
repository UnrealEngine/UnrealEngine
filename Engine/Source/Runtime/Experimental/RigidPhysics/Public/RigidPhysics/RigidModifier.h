// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidContext.h"
#include "Misc/Crc.h"
#include "Templates/SharedPointer.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	class IRigidSceneModifier
	{
	public:
		IRigidSceneModifier()
		{
		}

		virtual ~IRigidSceneModifier()
		{
		}

		// Called from the game context before physics is ticked for this frame. Can be used to
		// update inputs to the objects used in the physics context.
		virtual void PreSimulate(TRigidScenePtr<FGameContextRW>& ScenePtr)
		{
		}

		// Call from the game context after physics is ticked for this frame, but before the
		// rigid body results have been sent out to the game framework objects (Actors, Components, etc.)
		virtual void PostSimulate(TRigidScenePtr<FGameContextRW>& ScenePtr)
		{
		}

		// Called from the simulation context before each simulation tick. At this point you can add forces, move bodies,
		// or do pretty much anything to the scene or objects in it, and the results will impact the next tick.
		virtual void SimPreTick(TRigidScenePtr<FSimContextRW>& ScenePtr)
		{
		}

		// Called from the simulation context at the end of each simulation tick. At this point you can modify physics
		// object state and the altered results will be reported back to the game, and be used for the next tick.
		virtual void SimPostTick(TRigidScenePtr<FSimContextRW>& ScenePtr)
		{
		}
	};

}

#endif // UE_RIGIDPHYSICS_API_ENABLED