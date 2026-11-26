// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Online/OnlineIdEpicAccount.h"

namespace UE::Online {

ONLINESERVICESEOS_API FAccountId CreateAccountId(const EOS_EpicAccountId EpicAccountId, const EOS_ProductUserId ProductUserId);

} /* namespace UE::Online */
