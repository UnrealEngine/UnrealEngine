// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Physics/PhysicsReplicationCache.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PBDRigidsSolver.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"

namespace ReplicationCacheCvars
{
	float LingerForSeconds = 1.0f;
	FAutoConsoleVariableRef CVar_ReplicationCacheLingerForSeconds(TEXT("np2.ReplicationCache.LingerForNSeconds"), LingerForSeconds, TEXT("How long to keep data in the replication cache without the actor accessing it, after this we stop caching the actors state until it tries to access it again."));

	float PendingTeleportLingerForSeconds = 1.0f;
	FAutoConsoleVariableRef CVar_ReplicationCachePendingTeleportLingerForSeconds(TEXT("np2.ReplicationCache.Teleport.PendingLingerForNSeconds"), PendingTeleportLingerForSeconds, TEXT("How long to hold a teleport registered for a physics object that has no replication cache entry yet, waiting for the game thread to register it. Set to 0 to drop such teleports immediately."));

	bool bEnableTeleportRegistration = true;
	FAutoConsoleVariableRef CVar_ReplicationCacheEnableTeleportRegistration(TEXT("np2.ReplicationCache.EnableTeleportRegistration"), bEnableTeleportRegistration, TEXT("Whether teleport registration is enabled for the replication cache."));

#if !UE_BUILD_SHIPPING
	int32 LogTeleportSequence = 0;
	FAutoConsoleVariableRef CVar_LogTeleportSequence(TEXT("np2.ReplicationCache.Teleport.LogVerbose"), LogTeleportSequence, TEXT("Log teleport-sequence bumps on the server-side cache."));
#endif
}



// -------------- Game Thread --------------

FPhysicsReplicationCache::FPhysicsReplicationCache(FPhysScene_Chaos* InPhysicsScene)
{
	using namespace Chaos;

	PhysicsScene = InPhysicsScene;
	check(PhysicsScene);

	// The replication cache is only consumed by server
	if (const UWorld* World = PhysicsScene->GetOwningWorld())
	{
		bIsServer = !World->IsNetMode(NM_Client);
	}

	// Create and register the async flow
	AsyncPhysicsReplicationCache = nullptr;
	if (Chaos::FPhysicsSolver* Solver = PhysicsScene->GetSolver())
	{
		AsyncPhysicsReplicationCache = Solver->CreateAndRegisterSimCallbackObject_External<FPhysicsReplicationCacheAsync>();
		if (AsyncPhysicsReplicationCache)
		{
			AsyncPhysicsReplicationCache->SetIsServer(bIsServer);
		}
	}
}

FPhysicsReplicationCache::~FPhysicsReplicationCache()
{
	// Unregister and free the async flow
	if (AsyncPhysicsReplicationCache && PhysicsScene)
	{
		if (Chaos::FPhysicsSolver* Solver = PhysicsScene->GetSolver())
		{
			Solver->UnregisterAndFreeSimCallbackObject_External(AsyncPhysicsReplicationCache);
		}
	}
}

const FRigidBodyState* FPhysicsReplicationCache::GetStateFromReplicationCache(UPrimitiveComponent* RootComponent, int32& OutSolverFrame)
{
	OutSolverFrame = 0;

	if (!RootComponent)
	{
		return nullptr;
	}

	if (Chaos::FPhysicsObjectHandle PhysicsObject = RootComponent->GetPhysicsObjectByName(NAME_None))
	{
		return GetStateFromReplicationCache(PhysicsObject, OutSolverFrame);
	}

	return nullptr;
}

const FRigidBodyState* FPhysicsReplicationCache::GetStateFromReplicationCache(Chaos::FPhysicsObjectHandle PhysicsObject, int32& OutSolverFrame)
{
	FRigidBodyState* ReplicationState = nullptr;
	OutSolverFrame = 0;

	if (!AsyncPhysicsReplicationCache)
	{
		return ReplicationState;
	}

	// Process async output to get the latest cache update
	ProcessAsyncOutput();

	// Get the state for specified component or register for replication cache
	if (PhysicsObject)
	{
		if (FPhysicsReplicationCacheAsyncInput* AsyncInput = AsyncPhysicsReplicationCache->GetProducerInputData_External())
		{
			// Register physics object in internal replication cache
			AsyncInput->AccessedObjects.Add(PhysicsObject);
		}

		// Get the cached state if there is one, returns nullptr if no state is cached, which mainly happens on the first call since we haven't started caching this particles state yet at that point.
		ReplicationState = ReplicationCache_External.Find(PhysicsObject);
		
		if (ReplicationState)
		{
			// Return the solver frame through the out parameter
			OutSolverFrame = SolverFrame;
		}
	}

	return ReplicationState;
}

/** Process async output to populate the replication cache on the game thread */
void FPhysicsReplicationCache::ProcessAsyncOutput()
{
	if (!AsyncPhysicsReplicationCache)
	{
		return;
	}

	// Receive state from Physics Thread
	while (Chaos::TSimCallbackOutputHandle<FPhysicsReplicationCacheAsyncOutput> AsyncOutput = AsyncPhysicsReplicationCache->PopFutureOutputData_External())
	{
		// We only care about the latest data from the physics thread
		if (!AsyncPhysicsReplicationCache->IsOutputQueueEmpty_External())
		{
			continue;
		}

		if (AsyncOutput->SolverFrame <= SolverFrame)
		{
			continue;
		}

		// The key array and value array should always be populated with the same count
		check(AsyncOutput->ReplicationCache_Key_Marshal.Num() == AsyncOutput->ReplicationCache_Value_Marshal.Num());

		const int32 CacheSize = AsyncOutput->ReplicationCache_Key_Marshal.Num();

		SolverFrame = AsyncOutput->SolverFrame;
		ReplicationCache_External.Empty(CacheSize);

		for (int32 Idx = 0; Idx < CacheSize; Idx++)
		{
			Chaos::FConstPhysicsObjectHandle PhysicsObject = AsyncOutput->ReplicationCache_Key_Marshal[Idx];
			ReplicationCache_External.Emplace(PhysicsObject, AsyncOutput->ReplicationCache_Value_Marshal[Idx]);
		}
	}
}

void FPhysicsReplicationCache::RegisterForReplicationCache(UPrimitiveComponent* RootComponent)
{
	if (!RootComponent || !AsyncPhysicsReplicationCache)
	{
		return;
	}

	ProcessAsyncOutput();

	if (Chaos::FPhysicsObjectHandle PhysicsObject = RootComponent->GetPhysicsObjectByName(NAME_None))
	{
		if (FPhysicsReplicationCacheAsyncInput* AsyncInput = AsyncPhysicsReplicationCache->GetProducerInputData_External())
		{
			// Register physics object in internal replication cache
			AsyncInput->AccessedObjects.Add(PhysicsObject);
		}
	}
}

void FPhysicsReplicationCache::UnregisterForReplicationCache(UPrimitiveComponent* RootComponent)
{
	if (!RootComponent || !AsyncPhysicsReplicationCache)
	{
		return;
	}

	if (Chaos::FPhysicsObjectHandle PhysicsObject = RootComponent->GetPhysicsObjectByName(NAME_None))
	{
		// Clear physics object from external replication cache
		ReplicationCache_External.Remove(PhysicsObject);

		// Clear physics object from internal replication cache
		if (FPhysicsReplicationCacheAsyncInput* AsyncInput = AsyncPhysicsReplicationCache->GetProducerInputData_External())
		{
			AsyncInput->UnregisterObjects.Add(PhysicsObject);
		}
	}
}

/* static */ void FPhysicsReplicationCache::RegisterTeleport(UPrimitiveComponent* RootComponent, FPhysScene* Scene)
{
	check(IsInGameThread());

	if (!RootComponent || !Scene)
	{
		return;
	}

	// Walk to the weld root so a teleport on a welded child stamps the replicated parent's PhysicsObject.
	FBodyInstance* BI = RootComponent->GetBodyInstance();
	while (BI && BI->WeldParent)
	{
		BI = BI->WeldParent;
	}
	UPrimitiveComponent* WeldRoot = (BI && BI->OwnerComponent.IsValid()) ? BI->OwnerComponent.Get() : RootComponent;
	if (!WeldRoot)
	{
		return;
	}

	if (Chaos::FPhysicsObjectHandle PhysicsObject = WeldRoot->GetPhysicsObjectByName(NAME_None))
	{
		RegisterTeleportInternal(PhysicsObject, Scene);
	}
}

/* static */ void FPhysicsReplicationCache::RegisterTeleport(Chaos::FPhysicsObjectHandle PhysicsObject, FPhysScene* Scene)
{
	check(IsInGameThread());
	RegisterTeleportInternal(PhysicsObject, Scene);
}


/* static */ void FPhysicsReplicationCache::RegisterTeleport(const FPhysicsActorHandle& ActorHandle, FPhysScene* Scene)
{
	check(IsInGameThread());

	if (!ActorHandle || !Scene)
	{
		return;
	}

	if (Chaos::FPhysicsObjectHandle PhysicsObject = ActorHandle->GetPhysicsObject())
	{
		RegisterTeleportInternal(PhysicsObject, Scene);
	}
}

/* static */ void FPhysicsReplicationCache::RegisterTeleportInternal(Chaos::FPhysicsObjectHandle PhysicsObject, FPhysScene* Scene)
{
	if (!PhysicsObject || !Scene || !ReplicationCacheCvars::bEnableTeleportRegistration)
	{
		return;
	}

	FPhysicsReplicationCache* Cache = Scene->GetPhysicsReplicationCache();
	if (!Cache || !Cache->bIsServer || !Cache->AsyncPhysicsReplicationCache)
	{
		// Client-side scenes never consume this cache
		return;
	}

	if (FPhysicsReplicationCacheAsyncInput* AsyncInput = Cache->AsyncPhysicsReplicationCache->GetProducerInputData_External())
	{
		AsyncInput->BumpTeleportSeq.Add(PhysicsObject);
	}
}

/* static */ void FPhysicsReplicationCache::RegisterTeleport_Internal(Chaos::FConstPhysicsObjectHandle Handle, FPhysicsReplicationCacheAsync* AsyncCache)
{
	if (!AsyncCache)
	{
		return;
	}
	AsyncCache->RegisterTeleport_Internal(Handle);
}



// -------------- Physics Thread --------------

static bool IsReplicationCacheEntryStale(const FPhysicsReplicationCacheData& CacheData, double SolverTime)
{
	return CacheData.GetAccessTime() < (SolverTime - ReplicationCacheCvars::LingerForSeconds);
}

void FPhysicsReplicationCacheAsync::OnPreSimulate_Internal()
{
	ProcessAsyncInputs();
}

void FPhysicsReplicationCacheAsync::OnPostSolve_Internal()
{
	PopulateReplicationCache_Internal();
}

void FPhysicsReplicationCacheAsync::OnPhysicsObjectUnregistered_Internal(Chaos::FConstPhysicsObjectHandle PhysicsObject)
{
	// Unregister physics object from caching state
	/** Only an object that was cached needs an async output after its removal, any other would produce outputs that the game thread never dequeues */
	if (ReplicationCache_Internal.Remove(PhysicsObject) > 0)
	{
		bUpdateAfterRemoval = true; // Ensure we produce an async output after this removal, even if the cache is empty
	}

	// Remove pending teleports for this physics object
	PendingTeleports_Internal.Remove(PhysicsObject);

	if (const FPhysicsReplicationCacheAsyncInput* AsyncInput = GetConsumerInput_Internal())
	{
		// Remove from AsyncInput->AccessedObjects so that we don't potentially add this back again in ProcessAsyncInputs()
		AsyncInput->AccessedObjects.Remove(PhysicsObject);
	}
}

void FPhysicsReplicationCacheAsync::ProcessAsyncInputs()
{
	const Chaos::FPBDRigidsSolver* RigidSolver = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver());
	const double SolverTime = RigidSolver ? RigidSolver->GetSolverTime() : 0.0;

	// Process async inputs from the game thread
	if (const FPhysicsReplicationCacheAsyncInput* AsyncInput = GetConsumerInput_Internal())
	{
		if (RigidSolver)
		{
			for (const Chaos::FConstPhysicsObjectHandle& PhysicsObject : AsyncInput->AccessedObjects)
			{
				// Register physics object to cache state
				FPhysicsReplicationCacheData* CacheData = ReplicationCache_Internal.Find(PhysicsObject);
				if (!CacheData)
				{
					CacheData = &ReplicationCache_Internal.Add(PhysicsObject);

					// A teleport can be registered before the game thread ever asks for this object's state, there is an entry to stamp it onto now
					ApplyPendingTeleport_Internal(PhysicsObject, *CacheData);
				}

				// Register time this data was accessed, used to stop caching data if the object stops getting accessed
				CacheData->SetAccessTime(SolverTime);
			}

			// Drain teleport bumps
			for (const Chaos::FConstPhysicsObjectHandle& PhysicsObject : AsyncInput->BumpTeleportSeq)
			{
				const FPhysicsReplicationCacheData* CacheData = ApplyOrDeferTeleport_Internal(PhysicsObject, SolverTime);

#if !UE_BUILD_SHIPPING
				if (ReplicationCacheCvars::LogTeleportSequence != 0 && CacheData)
				{
					UE_LOGF(LogChaos, Log, "[TeleportSeq] Cache GT-drain: OutboundTeleportSeq=%u for PhysicsObject=%p", CacheData->OutboundTeleportSeq & 0x07, PhysicsObject);
				}
#endif
			}
		}

		for (const Chaos::FConstPhysicsObjectHandle& PhysicsObject : AsyncInput->UnregisterObjects)
		{
			// Unregister physics object from caching state
			if (ReplicationCache_Internal.Remove(PhysicsObject) > 0)
			{
				bUpdateAfterRemoval = true; // Ensure we produce an async output after this removal, even if the cache is empty
			}
			PendingTeleports_Internal.Remove(PhysicsObject);
		}
	}

	ExpirePendingTeleports_Internal(SolverTime);
}

void FPhysicsReplicationCacheAsync::PopulateReplicationCache_Internal()
{
	// Early out if the cache is empty, unless we have recently removed an entry from the cache, then we need to send one last update even if the cache is empty to clear the game thread cache
	if (ReplicationCache_Internal.Num() == 0 && !bUpdateAfterRemoval)
	{
		return;
	}

	Chaos::FPBDRigidsSolver* RigidSolver = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver());
	if (!RigidSolver)
	{
		return;
	}

	FPhysicsReplicationCacheAsyncOutput& AsyncOutput = GetProducerOutputData_Internal();
	
	// +1 Because we cache this in PostSolve which has the end result of the physics solve which is equal to the starting state of next physics frame which is what this state correspond to
	AsyncOutput.SolverFrame = RigidSolver->GetCurrentFrame() + 1;

	// Setup the arrays to marshal replication cache with correct allocation size
	AsyncOutput.ReplicationCache_Key_Marshal.Reset(ReplicationCache_Internal.Num());
	AsyncOutput.ReplicationCache_Value_Marshal.Reset(ReplicationCache_Internal.Num());

	// Iterate over all physics objects in the cache and marshal their state back to the game thread
	for (auto It = ReplicationCache_Internal.CreateIterator(); It; ++It)
	{
		FPhysicsReplicationCacheData& ReplicationCacheData = It.Value();

		// Check if the object has lingered too long without being accessed
		if (IsReplicationCacheEntryStale(ReplicationCacheData, RigidSolver->GetSolverTime()))
		{
			// Unregister physics object from caching state
			PendingDeleteFromReplicationCache_Internal.Add(It.Key());
			continue;
		}

		// Get current state and marshal to game thread
		const Chaos::FConstPhysicsObjectHandle& PhysicsObject = It.Key();
		if (PhysicsObject)
		{
			Chaos::FReadPhysicsObjectInterface_Internal Interface = Chaos::FPhysicsObjectInternalInterface::GetRead();
			if (Chaos::FPBDRigidParticleHandle* Handle = Interface.GetRigidParticle(PhysicsObject))
			{
				FRigidBodyState& ReplicationState = ReplicationCacheData.GetState();
				ReplicationState.Position = Handle->GetP();
				ReplicationState.Quaternion = Handle->GetQ();
				ReplicationState.LinVel = Handle->GetV();
				ReplicationState.AngVel = FMath::RadiansToDegrees(Handle->GetW());
				ReplicationState.Flags = Handle->ObjectState() == Chaos::EObjectStateType::Sleeping ? ERigidBodyFlags::Sleeping : 0;
				ReplicationState.TeleportSeq = ReplicationCacheData.OutboundTeleportSeq & 0x07;

				// Marshal state
				AsyncOutput.ReplicationCache_Key_Marshal.Add(PhysicsObject);
				AsyncOutput.ReplicationCache_Value_Marshal.Add(ReplicationState);
			}
		}
	}

	for (Chaos::FConstPhysicsObjectHandle& PhysicsObject : PendingDeleteFromReplicationCache_Internal)
	{
		ReplicationCache_Internal.Remove(PhysicsObject);
	}
	PendingDeleteFromReplicationCache_Internal.Reset();

	bUpdateAfterRemoval = false;

	// Mark async output as final, meaning it can be read on the game thread instantly instead of at the end of the physics tick
	FinalizeOutputData_Internal();
}

void FPhysicsReplicationCacheAsync::RegisterTeleport_Internal(Chaos::FConstPhysicsObjectHandle Handle)
{
	if (!Handle || !bIsServer || !ReplicationCacheCvars::bEnableTeleportRegistration)
	{
		return;
	}

	const Chaos::FPBDRigidsSolver* RigidSolver = static_cast<Chaos::FPBDRigidsSolver*>(GetSolver());
	const FPhysicsReplicationCacheData* CacheData = ApplyOrDeferTeleport_Internal(Handle, RigidSolver ? RigidSolver->GetSolverTime() : 0.0);

#if !UE_BUILD_SHIPPING
	if (ReplicationCacheCvars::LogTeleportSequence != 0 && CacheData)
	{
		UE_LOGF(LogChaos, Log, "[TeleportSeq] Cache PT-direct: OutboundTeleportSeq=%u for PhysicsObject=%p", CacheData->OutboundTeleportSeq & 0x07, Handle);
	}
#endif
}

const FPhysicsReplicationCacheData* FPhysicsReplicationCacheAsync::ApplyOrDeferTeleport_Internal(Chaos::FConstPhysicsObjectHandle PhysicsObject, double SolverTime)
{
	// The access time is deliberately not refreshed here, a teleport that extended an entry the game thread stopped
	// reading would keep the cache non-empty and produce async output with nobody left to dequeue it.
	FPhysicsReplicationCacheData* CacheData = ReplicationCache_Internal.Find(PhysicsObject);
	if (CacheData && !IsReplicationCacheEntryStale(*CacheData, SolverTime))
	{
		++CacheData->OutboundTeleportSeq;
		return CacheData;
	}

	if (ReplicationCacheCvars::PendingTeleportLingerForSeconds > 0.0f)
	{
		FPhysicsReplicationCachePendingTeleport& PendingTeleport = PendingTeleports_Internal.FindOrAdd(PhysicsObject);
		if (PendingTeleport.NumBumps < 7)
		{
			++PendingTeleport.NumBumps;
		}
		PendingTeleport.RequestTime = SolverTime;

#if !UE_BUILD_SHIPPING
		if (ReplicationCacheCvars::LogTeleportSequence != 0)
		{
			UE_LOGF(LogChaos, Log, "[TeleportSeq] Cache deferred teleport: NumBumps=%u for unregistered PhysicsObject=%p", PendingTeleport.NumBumps, PhysicsObject);
		}
#endif
	}

	return nullptr;
}

void FPhysicsReplicationCacheAsync::ApplyPendingTeleport_Internal(Chaos::FConstPhysicsObjectHandle PhysicsObject, FPhysicsReplicationCacheData& CacheData)
{
	FPhysicsReplicationCachePendingTeleport PendingTeleport;
	if (!PendingTeleports_Internal.RemoveAndCopyValue(PhysicsObject, PendingTeleport))
	{
		return;
	}

	CacheData.OutboundTeleportSeq += PendingTeleport.NumBumps;

#if !UE_BUILD_SHIPPING
	if (ReplicationCacheCvars::LogTeleportSequence != 0)
	{
		UE_LOGF(LogChaos, Log, "[TeleportSeq] Cache applied pending teleport: OutboundTeleportSeq=%u for PhysicsObject=%p", CacheData.OutboundTeleportSeq & 0x07, PhysicsObject);
	}
#endif
}

void FPhysicsReplicationCacheAsync::ExpirePendingTeleports_Internal(double SolverTime)
{
	if (PendingTeleports_Internal.IsEmpty())
	{
		return;
	}

	const double ExpireIfBefore = SolverTime - ReplicationCacheCvars::PendingTeleportLingerForSeconds;
	for (FPendingTeleportMap::TIterator It(PendingTeleports_Internal); It; ++It)
	{
		if (It.Value().RequestTime < ExpireIfBefore)
		{
			It.RemoveCurrent();
		}
	}
}
