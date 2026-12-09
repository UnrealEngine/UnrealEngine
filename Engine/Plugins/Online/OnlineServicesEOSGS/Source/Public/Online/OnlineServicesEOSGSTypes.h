// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EOSSharedTypes.h"

#include "Online/OnlineErrorEpicCommon.h"
#include "Online/OnlineServicesEpicGameTypes.h"

#define LOBBIESEOSGS_LOBBY_ID_OVERRIDE_ATTRIBUTE_KEY UE_DEPRECATED_MACRO(6.0, "Use LOBBIESEPICGAMESERVICES_LOBBY_ID_OVERRIDE_ATTRIBUTE_KEY instead.") LOBBIESEPICGAMESERVICES_LOBBY_ID_OVERRIDE_ATTRIBUTE_KEY

namespace UE::Online {

UE_DEPRECATED(6.0, "Use EPICGAME_BUCKET_ID_ATTRIBUTE_KEY instead.") inline const FName EOSGS_BUCKET_ID_ATTRIBUTE_KEY = EPICGAME_BUCKET_ID_ATTRIBUTE_KEY;

/* UE::Online */ }
