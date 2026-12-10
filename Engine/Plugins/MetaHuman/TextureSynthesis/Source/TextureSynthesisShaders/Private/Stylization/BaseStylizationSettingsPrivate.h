// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Stylization/BaseStylizationSettings.h"

/**
 * Module-internal helper of the base stylization settings; not exported.
 */
namespace UE::TextureSynthesis::Stylization
{
FResolvedMultiscale Resolve(const FMultiscaleSettings& Settings);
}
