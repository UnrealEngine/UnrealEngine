// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::Net
{

// Intentionally empty. The module calls it so this translation unit is linked in and its static
// Iris registry delegates are constructed before IrisCore freezes the registry.
CHAOSMOVER_API void RegisterNetworkChaosMoverIrisSerializers();

} // namespace UE::Net
