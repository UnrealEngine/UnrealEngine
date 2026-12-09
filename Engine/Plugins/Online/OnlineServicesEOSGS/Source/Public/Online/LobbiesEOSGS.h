// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use LobbiesEpicGame.h instead of LobbiesEOSGS.h. LobbiesEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/LobbiesEpicGame.h"

namespace UE::Online {

using FLobbiesEOSGS UE_DEPRECATED(6.0, "Use FLobbiesEpicGame instead.") = FLobbiesEpicGame;

} /* namespace UE::Online */
