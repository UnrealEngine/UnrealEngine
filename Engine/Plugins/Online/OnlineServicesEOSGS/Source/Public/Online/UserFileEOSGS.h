// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use UserFileEpicGame.h instead of UserFileEOSGS.h. UserFileEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/UserFileEpicGame.h"

namespace UE::Online {

using FUserFileEOSGSConfig UE_DEPRECATED(6.0, "Use FUserFileEpicGameConfig instead.") = FUserFileEpicGameConfig;
using FUserFileEOSGS UE_DEPRECATED(6.0, "Use FUserFileEpicGame instead.") = FUserFileEpicGame;

} /* namespace UE::Online */
