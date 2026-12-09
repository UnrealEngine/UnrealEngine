// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(6.0, "Use SocialEpicAccount.h instead of SocialEOS.h. SocialEOS.h will be removed with OnlineServicesEOS.")

#include "Online/SocialEpicAccount.h"

namespace UE::Online {

using FSocialEOS UE_DEPRECATED(6.0, "Use FSocialEpicAccount instead.") = FSocialEpicAccount;

} /* namespace UE::Online */
