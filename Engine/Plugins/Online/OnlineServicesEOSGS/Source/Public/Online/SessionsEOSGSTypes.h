// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use SessionsEpicGameTypes.h instead of SessionsEOSGSTypes.h. SessionsEOSGSTypes.h will be removed with OnlineServicesEOSGS.")

#include "Online/SessionsEpicGameTypes.h"

namespace UE::Online {

UE_DEPRECATED(6.0, "Use EPICGAME_ALLOW_NEW_MEMBERS_ATTRIBUTE_KEY instead.") static FName EOSGS_ALLOW_NEW_MEMBERS_ATTRIBUTE_KEY = EPICGAME_ALLOW_NEW_MEMBERS_ATTRIBUTE_KEY;
UE_DEPRECATED(6.0, "Use EPICGAME_ANTI_CHEAT_PROTECTED_ATTRIBUTE_KEY instead.") static FName EOSGS_ANTI_CHEAT_PROTECTED_ATTRIBUTE_KEY = EPICGAME_ANTI_CHEAT_PROTECTED_ATTRIBUTE_KEY;
UE_DEPRECATED(6.0, "Use EPICGAME_IS_DEDICATED_SERVER_SESSION_ATTRIBUTE_KEY instead.") static FName EOSGS_IS_DEDICATED_SERVER_SESSION_ATTRIBUTE_KEY = EPICGAME_IS_DEDICATED_SERVER_SESSION_ATTRIBUTE_KEY;
UE_DEPRECATED(6.0, "Use EPICGAME_SCHEMA_NAME_ATTRIBUTE_KEY instead.") static FName EOSGS_SCHEMA_NAME_ATTRIBUTE_KEY = EPICGAME_SCHEMA_NAME_ATTRIBUTE_KEY;
UE_DEPRECATED(6.0, "Use EPICGAME_HOST_ADDRESS_ATTRIBUTE_KEY instead.") static FName EOSGS_HOST_ADDRESS_ATTRIBUTE_KEY = EPICGAME_HOST_ADDRESS_ATTRIBUTE_KEY;

} /* namespace UE::Online */
