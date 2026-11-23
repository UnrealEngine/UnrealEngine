// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UWorld;

namespace UE::SkyLight::Private
{
	/** How many of World's sky lights USkyLightComponent::HasSkyLightRequiringLightingBuild chooses from: the ones registered with a proxy. Any thread. */
	ENGINE_API int32 GetNumRegisteredSkyLights(const UWorld* World);
}
