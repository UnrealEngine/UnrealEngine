// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use ExternalUIEpicAccount.h instead of ExternalUIEOS.h. ExternalUIEOS.h will be removed with OnlineServicesEOS.")

#include "Online/ExternalUIEpicAccount.h"

namespace UE::Online {

using FExternalUIEOSConfig UE_DEPRECATED(6.0, "Use FExternalUIEpicAccountConfig instead.") = FExternalUIEpicAccountConfig;
using FExternalUIEOS UE_DEPRECATED(6.0, "Use FExternalUIEpicAccount instead.") = FExternalUIEpicAccount;

} /* namespace UE::Online */
