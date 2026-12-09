// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use LeaderboardsEpicGame.h instead of LeaderboardsEOSGS.h. LeaderboardsEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/LeaderboardsEpicGame.h"

namespace UE::Online {

using FLeaderboardsEOSGS UE_DEPRECATED(6.0, "Use FLeaderboardsEpicGame instead.") = FLeaderboardsEpicGame;

} /* namespace UE::Online */
