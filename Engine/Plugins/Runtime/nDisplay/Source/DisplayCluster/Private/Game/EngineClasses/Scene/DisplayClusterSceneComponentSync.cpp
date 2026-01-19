// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/DisplayClusterSceneComponentSync.h"

#include "DisplayClusterEnums.h"

#include "GameFramework/Actor.h"
#include "Cluster/IDisplayClusterClusterManager.h"

#include "Misc/DisplayClusterGlobals.h"
#include "Misc/DisplayClusterLog.h"
#include "Misc/DisplayClusterTypesConverter.h"

#include "Serialization/Archive.h"


void UDisplayClusterSceneComponentSync::BeginPlay()
{
	Super::BeginPlay();

	const EDisplayClusterOperationMode OpMode = GDisplayCluster->GetOperationMode();
	if (OpMode == EDisplayClusterOperationMode::Cluster)
	{
		// Generate unique sync id
		SyncId = GenerateSyncId();

		// Register sync object
		if (IDisplayClusterClusterManager* ClusterMgr = GDisplayCluster->GetClusterMgr())
		{
			UE_LOG(LogDisplayClusterGame, Log, TEXT("Registering sync object %s..."), *SyncId);
			ClusterMgr->RegisterSyncObject(this, EDisplayClusterSyncGroup::Tick);
		}
		else
		{
			UE_LOG(LogDisplayClusterGame, Warning, TEXT("Couldn't register %s scene component sync."), *SyncId);
		}
	}
}

void UDisplayClusterSceneComponentSync::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	const EDisplayClusterOperationMode OpMode = GDisplayCluster->GetOperationMode();
	if (OpMode == EDisplayClusterOperationMode::Cluster)
	{
		// Unregister sync object
		if (IDisplayClusterClusterManager* ClusterMgr = GDisplayCluster->GetClusterMgr())
		{
			UE_LOG(LogDisplayClusterGame, Log, TEXT("Unregistering sync object %s..."), *SyncId);
			ClusterMgr->UnregisterSyncObject(this);
		}
	}

	Super::EndPlay(EndPlayReason);
}

bool UDisplayClusterSceneComponentSync::IsActive() const
{
	return IsValidChecked(this);
}

FString UDisplayClusterSceneComponentSync::GenerateSyncId()
{
	return FString::Printf(TEXT("S_%s"), *GetFullName());
}

void UDisplayClusterSceneComponentSync::SerializeDC(FArchive& Ar)
{
	FTransform Transform;

	if (Ar.IsLoading())
	{
		Ar << Transform;
		UE_LOG(LogDisplayClusterGame, Verbose, TEXT("%s: applying transform data <%s>"), *SyncId, *Transform.ToHumanReadableString());
		SetSyncTransform(Transform);
	}
	else
	{
		Transform = GetSyncTransform();
		Ar << Transform;
	}
}
