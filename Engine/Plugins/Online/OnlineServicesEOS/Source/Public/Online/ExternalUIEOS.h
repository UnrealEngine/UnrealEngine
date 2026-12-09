// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use ExternalUIEpicAccount.h instead of ExternalUIEOS.h. ExternalUIEOS.h will be removed with OnlineServicesEOS.")

#include "Online/ExternalUIEpicAccount.h"

namespace UE::Online {

using FExternalUIEOSConfig UE_DEPRECATED(6.0, "Use FExternalUIEpicAccountConfig instead.") = FExternalUIEpicAccountConfig;
using FExternalUIEOS UE_DEPRECATED(6.0, "Use FExternalUIEpicAccount instead.") = FExternalUIEpicAccount;

} /* namespace UE::Online */
