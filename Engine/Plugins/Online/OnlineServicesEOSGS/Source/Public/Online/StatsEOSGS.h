// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use StatsEpicGame.h instead of StatsEOSGS.h. StatsEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/StatsEpicGame.h"

namespace UE::Online {

using FStatsEOSGS UE_DEPRECATED(6.0, "Use FStatsEpicGame instead.") = FStatsEpicGame;

} /* namespace UE::Online */
