// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Stylization/BaseStylizationSettings.h"

/**
 * Module-internal helper of the base stylization settings; not exported.
 */
namespace UE::TextureSynthesis::Stylization
{
FResolvedMultiscale Resolve(const FMultiscaleSettings& Settings);
}
