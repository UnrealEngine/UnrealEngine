// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use AchievementsEpicGame.h instead of AchievementsEOSGS.h. AchievementsEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/AchievementsEpicGame.h"

namespace UE::Online {

using FAchievementsEOSGS UE_DEPRECATED(6.0, "Use FAchievementsEpicGame instead.") = FAchievementsEpicGame;

} /* namespace UE::Online */
