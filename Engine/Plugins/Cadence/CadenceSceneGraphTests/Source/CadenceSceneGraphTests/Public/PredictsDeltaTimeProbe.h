// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"
#include "SpatialMath/Vector3.h"

#include "Tests.predicts_deltatime_probe.gen.h"

namespace verse
{

/** The probe of the DeltaTime-vars spec: its Verse side integrates <predicts> floats by the handler's DeltaTime on both sides alike. */
class predicts_deltatime_probe : public component
{
	PREDICTS_DELTATIME_PROBE_BODY();
};

} // namespace verse
