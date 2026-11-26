// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use OnlineIdEpicGame.h instead of OnlineIdEOSGS.h. OnlineIdEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/OnlineIdEpicGame.h"

namespace UE::Online {

using FOnlineAccountIdRegistryEOSGS UE_DEPRECATED(6.0, "Use FOnlineAccountIdRegistryEpicGame instead.") = FOnlineAccountIdRegistryEpicGame;

} /* namespace UE::Online */
