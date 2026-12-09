// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"

// Generated declarations with the module API macro; avoids C2375 in unity builds.
#include "Component.gen.h"

namespace verse::SceneGraph
{
	TOptional<TNonNullPtr<verse::component>> GetComponent_Internal(TNonNullPtr<verse::component> Component)
	{
		// TODO: Determine accessibility
		return Component;
	}
}
