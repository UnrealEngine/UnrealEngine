// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use PlayerSanctionsEpicGame.h instead of PlayerSanctionsEOSGS.h. PlayerSanctionsEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/PlayerSanctionsEpicGame.h"

namespace UE::Online {

using FPlayerSanctionsEOSGS UE_DEPRECATED(6.0, "Use FPlayerSanctionsEpicGame instead.") = FPlayerSanctionsEpicGame;

} /* namespace UE::Online */
