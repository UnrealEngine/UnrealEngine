// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use CommerceEpicAccount.h instead of CommerceEOS.h. CommerceEOS.h will be removed with OnlineServicesEOS.")

#include "Online/CommerceEpicAccount.h"

namespace UE::Online {

using FCommerceEOS UE_DEPRECATED(6.0, "Use FCommerceEpicAccount instead.") = FCommerceEpicAccount;

} /* namespace UE::Online */
