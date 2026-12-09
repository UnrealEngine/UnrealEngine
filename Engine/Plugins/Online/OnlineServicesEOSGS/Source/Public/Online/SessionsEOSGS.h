// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use SessionsEpicGame.h instead of SessionsEOSGS.h. SessionsEOSGS.h will be removed with OnlineServicesEOSGS.")

#include "Online/SessionsEpicGame.h"

namespace UE::Online {

using FOnlineSessionIdRegistryEOSGS UE_DEPRECATED(6.0, "Use FOnlineSessionIdRegistryEpicGame instead.") = FOnlineSessionIdRegistryEpicGame;
using FOnlineSessionInviteIdRegistryEOSGS UE_DEPRECATED(6.0, "Use FOnlineSessionInviteIdRegistryEpicGame instead.") = FOnlineSessionInviteIdRegistryEpicGame;
using FSessionModificationHandleEOSGS UE_DEPRECATED(6.0, "Use FSessionModificationHandleEpicGame instead.") = FSessionModificationHandleEpicGame;
using FSessionSearchHandleEOSGS UE_DEPRECATED(6.0, "Use FSessionSearchHandleEpicGame instead.") = FSessionSearchHandleEpicGame;
using FSessionDetailsHandleEOSGS UE_DEPRECATED(6.0, "Use FSessionDetailsHandleEpicGame instead.") = FSessionDetailsHandleEpicGame;
using FSessionEOSGS UE_DEPRECATED(6.0, "Use FSessionEpicGame instead.") = FSessionEpicGame;
using FUpdateSessionImplEOSGS UE_DEPRECATED(6.0, "Use FUpdateSessionImplEpicGame instead.") = FUpdateSessionImplEpicGame;
using FSessionsEOSGS UE_DEPRECATED(6.0, "Use FSessionsEpicGame instead.") = FSessionsEpicGame;

} /* namespace UE::Online */
