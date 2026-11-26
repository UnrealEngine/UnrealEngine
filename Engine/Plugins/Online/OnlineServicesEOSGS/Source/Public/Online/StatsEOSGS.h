// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use StatsEpicGame.h instead of StatsEOSGS.h. StatsEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/StatsEpicGame.h"

namespace UE::Online {

using FStatsEOSGS UE_DEPRECATED(6.0, "Use FStatsEpicGame instead.") = FStatsEpicGame;

} /* namespace UE::Online */
