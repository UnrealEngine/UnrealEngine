// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::Net::Private
{

/** ReplicationSystems that can hold replicated state, as IrisCore counts them: one being created is counted once its creation broadcast is done. */
int32 GetActiveReplicationSystemCount();

}
