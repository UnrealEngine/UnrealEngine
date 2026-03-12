// Copyright Epic Games, Inc. All Rights Reserved.

#include "Iris/ReplicationSystem/InternalNetRefIndexManager.h"

#include "Iris/ReplicationSystem/NetRefHandleManager.h"

namespace UE::Net
{

FInternalNetRefIndexManager::FInternalNetRefIndexManager(const UE::Net::Private::FNetRefHandleManager& InNetRefHandleManager)
	: NetRefHandleManager(InNetRefHandleManager)
{

}


} // end namespace UE::Net