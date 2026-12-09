// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use TitleFileEpicGame.h instead of TitleFileEOSGS.h. TitleFileEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/TitleFileEpicGame.h"

namespace UE::Online {

using FTitleFileEOSGSConfig UE_DEPRECATED(6.0, "Use FTitleFileEpicGameConfig instead.") = FTitleFileEpicGameConfig;
using FTitleFileEOSGS UE_DEPRECATED(6.0, "Use FTitleFileEpicGame instead.") = FTitleFileEpicGame;

} /* namespace UE::Online */
