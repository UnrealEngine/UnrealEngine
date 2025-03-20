// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoStreamingManager.h"
#include "FastGeoAsyncRenderStateJobQueue.h"
#include "FastGeoContainer.h"
#include "FastGeoComponentCluster.h"
#include "Engine/World.h"
#include "Physics/Experimental/PhysScene_Chaos.h"

TUniquePtr<FFastGeoAsyncRenderStateJobQueue> FFastGeoStreamingManager::AsyncRenderStateJobQueue;

void FFastGeoStreamingManager::PushAsyncCreateRenderStateJob(UFastGeoContainer* FastGeo)
{
	check(IsInGameThread());
	if (!AsyncRenderStateJobQueue.IsValid())
	{
		AsyncRenderStateJobQueue = MakeUnique<FFastGeoAsyncRenderStateJobQueue>(FastGeo->GetWorld()->Scene);
	}
	AsyncRenderStateJobQueue->AddJob({ FastGeo, FFastGeoAsyncRenderStateJobQueue::EJobType::CreateRenderState });
}

void FFastGeoStreamingManager::PushAsyncDestroyRenderStateJob(UFastGeoContainer* FastGeo)
{
	check(IsInGameThread());
	if (!AsyncRenderStateJobQueue.IsValid())
	{
		AsyncRenderStateJobQueue = MakeUnique<FFastGeoAsyncRenderStateJobQueue>(FastGeo->GetWorld()->Scene);
	}
	AsyncRenderStateJobQueue->AddJob({ FastGeo, FFastGeoAsyncRenderStateJobQueue::EJobType::DestroyRenderState });
}

void FFastGeoStreamingManager::ProcessAsyncRenderStateJobs(bool bWaitForCompletion)
{
	check(IsInGameThread());
	if (AsyncRenderStateJobQueue.IsValid())
	{
		AsyncRenderStateJobQueue->Tick(bWaitForCompletion);
		if (AsyncRenderStateJobQueue->IsCompleted())
		{
			AsyncRenderStateJobQueue.Reset();
		}
	}
}

void FFastGeoStreamingManager::PushAsyncCreatePhysicsStateJobs(UFastGeoContainer* FastGeo)
{
	check(FPhysScene::SupportsAsyncPhysicsStateCreation());
	FastGeo->OnCreatePhysicsStateBegin_GameThread();
}

void FFastGeoStreamingManager::PushAsyncDestroyPhysicsStateJobs(UFastGeoContainer* FastGeo)
{
	check(FPhysScene::SupportsAsyncPhysicsStateDestruction());
	FastGeo->OnDestroyPhysicsStateBegin_GameThread();
}