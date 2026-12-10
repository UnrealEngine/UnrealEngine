// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshEntityComponent.h"

namespace verse
{

/**
 * The implementation factory registered for the exact asset class name InAssetClassName (mesh_component::RegisterDefaultImplementation),
 * null when none is. Game thread only; the pointer is valid until the next registration or unregistration.
 */
const mesh_component::FImplementationFactory* FindDefaultImplementationFactory(FName InAssetClassName);

} // namespace verse
