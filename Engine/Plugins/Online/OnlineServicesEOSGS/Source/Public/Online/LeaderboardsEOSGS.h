// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use LeaderboardsEpicGame.h instead of LeaderboardsEOSGS.h. LeaderboardsEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/LeaderboardsEpicGame.h"

namespace UE::Online {

using FLeaderboardsEOSGS UE_DEPRECATED(6.0, "Use FLeaderboardsEpicGame instead.") = FLeaderboardsEpicGame;

} /* namespace UE::Online */
