// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::Net::Private
{

/** ReplicationSystems that can hold replicated state, as IrisCore counts them: one being created is counted once its creation broadcast is done. */
int32 GetActiveReplicationSystemCount();

}
