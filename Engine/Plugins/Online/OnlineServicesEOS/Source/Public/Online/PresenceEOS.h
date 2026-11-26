// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use PresenceEpicAccount.h instead of PresenceEOS.h. PresenceEOS.h will be removed with OnlineServicesEOS.")

#include "Online/PresenceEpicAccount.h"

namespace UE::Online {

using FPresenceEOS UE_DEPRECATED(6.0, "Use FPresenceEpicAccount instead.") = FPresenceEpicAccount;

} /* namespace UE::Online */
