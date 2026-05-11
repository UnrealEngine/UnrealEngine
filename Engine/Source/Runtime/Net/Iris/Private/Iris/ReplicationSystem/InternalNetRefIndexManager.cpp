// Copyright Epic Games, Inc. All Rights Reserved.

#include "Iris/ReplicationSystem/InternalNetRefIndexManager.h"

#include "Iris/ReplicationSystem/NetRefHandleManager.h"

namespace UE::Net
{

FInternalNetRefIndexManager::FInternalNetRefIndexManager(const UE::Net::Private::FNetRefHandleManager& InNetRefHandleManager)
	: NetRefHandleManager(InNetRefHandleManager)
{
	// nothing
}

TConstArrayView<FInternalNetRefIndex> FInternalNetRefIndexManager::GetCreationDependencies(FInternalNetRefIndex ObjectIndex) const
{
	return NetRefHandleManager.GetCreationDependencies(ObjectIndex);
}

const FNetBitArrayView FInternalNetRefIndexManager::GetObjectsWithCreationDependencies() const
{
	return NetRefHandleManager.GetObjectsWithCreationDependencies();
}

FString FInternalNetRefIndexManager::PrintObjectFromIndex(FInternalNetRefIndex ObjectIndex) const
{
	return NetRefHandleManager.PrintObjectFromIndex(ObjectIndex);
}

} // end namespace UE::Net