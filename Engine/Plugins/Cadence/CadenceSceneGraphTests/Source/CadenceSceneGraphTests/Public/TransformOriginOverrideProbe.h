// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Entity.h"

#include "SceneGraph.transform_bridge_origin.gen.h"
#include "Tests.transform_origin_override_probe.gen.h"

namespace verse
{

class transform_origin_override_probe : public entity
{
	TRANSFORM_ORIGIN_OVERRIDE_PROBE_BODY();
};

} // namespace verse
