// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#ifndef UE_ENABLE_ASSET_READ_LOGGER
// Controls whether the asset read logger and related functionality is compiled in.
// Default: Enabled in non-shipping and editor builds. Define to 1 via Build.cs / UBT to opt in for shipping explicitly.
// Note: Need to pass -LogAssetReads to enable asset read logger even if this is enabled.
#define UE_ENABLE_ASSET_READ_LOGGER (WITH_EDITOR || !UE_BUILD_SHIPPING)
#endif
