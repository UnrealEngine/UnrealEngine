// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidTyped.h"

namespace UE::Physics
{
	class IRigidSceneSettings : public IRigidTyped
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(RIGIDPHYSICS_API, IRigidSceneSettings);

		IRigidSceneSettings() = default;
		virtual ~IRigidSceneSettings() = default;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
