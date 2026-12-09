// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetServerSubsystem.h"
#include "MassNetClientSubsystem.h"
#include "MassNetObjectFactory.h"
#include "MassNetProxy.h"
#include "MassNetExampleTransformSerializer.h"
#include "MassNetTypes.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
// Include the neutral MassNetwork header directly so this companion compiles without a
// MassReplication dependency in its build graph.
#include "MassNetworkFragments.h"
#include "Engine/World.h"
#include "Modules/ModuleManager.h"
#include "UObject/ObjectKey.h"

/**
 * Subscribes to MassIrisReplication core's three extension delegates so the actor-binding
 * concerns (UMassReplicationSubsystem registration, FMassNetworkIDFragment NetID flow) live
 * outside the fragment-rep core.
 *
 * Server-side and client-side hookups bind to the appropriate sided subsystem. A
 * listen-server world has BOTH subsystems and binds both sides from the same call; a pure
 * NM_Client world binds only the client side; a pure NM_DedicatedServer world binds only
 * the server side.
 *
 * Bindings are per-world: hooked in `FWorldDelegates::OnPostWorldInitialization` once the
 * world's subsystems are up; cleared in `OnWorldBeginTearDown` so reused worlds don't
 * accumulate dangling handlers.
 */
class FMassIrisRepresentationReplicationModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Core must be loaded first - its subsystems are what we subscribe to,
		// and its factory IDs are sequenced via the same-phase LoadModuleChecked dance.
		FModuleManager::Get().LoadModuleChecked(TEXT("MassIrisReplication"));

		PostWorldInitHandle = FWorldDelegates::OnPostWorldInitialization.AddRaw(
			this
			, &FMassIrisRepresentationReplicationModule::OnPostWorldInit);
		WorldTearDownHandle = FWorldDelegates::OnWorldBeginTearDown.AddRaw(
			this
			, &FMassIrisRepresentationReplicationModule::OnWorldTearDown);
	}

	virtual void ShutdownModule() override
	{
		// Drop our example serializer from the core registry before this module's code is unloaded,
		// so the process-wide registry never holds a pointer into freed module memory.
		FMassNetExampleTransformSerializer::UnregisterIfActive();

		FWorldDelegates::OnPostWorldInitialization.Remove(PostWorldInitHandle);
		FWorldDelegates::OnWorldBeginTearDown.Remove(WorldTearDownHandle);

		// Iterate and Remove() each subscribed handle before clearing the map. PerWorldHandles
		// holds delegate handles bound via AddStatic to static member functions in this DLL.
		// If we drop the map without unbinding and the module unloads while a subsystem is
		// still live (hot-reload, explicit plugin disable mid-session), the next broadcast
		// invokes a function pointer into unmapped memory → AV.
		for (TPair<FObjectKey, FBoundHandles>& Kvp : PerWorldHandles)
		{
			UnbindOne(Kvp.Value);
		}
		PerWorldHandles.Empty();
	}

private:
	struct FBoundHandles
	{
		// Both subsystems can be live on a listen-server world; on pure NM_Client /
		// NM_DedicatedServer worlds only one side is set.
		TWeakObjectPtr<UMassNetServerSubsystem> ServerSubsystem;
		TWeakObjectPtr<UMassNetClientSubsystem> ClientSubsystem;
		FDelegateHandle ServerAllocated;
		FDelegateHandle ClientAttached;
		FDelegateHandle ClientDetached;
	};

	void OnPostWorldInit(UWorld* World, const UWorld::InitializationValues /*InitValues*/)
	{
		if (!World)
		{
			return;
		}

		UMassNetServerSubsystem* ServerSub = UWorld::GetSubsystem<UMassNetServerSubsystem>(World);
		UMassNetClientSubsystem* ClientSub = UWorld::GetSubsystem<UMassNetClientSubsystem>(World);
		if (!ServerSub && !ClientSub)
		{
			// Neither subsystem is created for this world (e.g. NM_Standalone).
			return;
		}

		FBoundHandles Handles;
		if (ServerSub)
		{
			Handles.ServerSubsystem = ServerSub;
			Handles.ServerAllocated = ServerSub->OnServerProxyAllocated.AddStatic(
				&FMassIrisRepresentationReplicationModule::HandleServerProxyAllocated);
		}
		if (ClientSub)
		{
			Handles.ClientSubsystem = ClientSub;
			Handles.ClientAttached = ClientSub->OnClientProxyAttached.AddStatic(
				&FMassIrisRepresentationReplicationModule::HandleClientProxyAttached);
			Handles.ClientDetached = ClientSub->OnClientProxyDetached.AddStatic(
				&FMassIrisRepresentationReplicationModule::HandleClientProxyDetached);
		}

		// Key by FObjectKey(World) so OnWorldTearDown can prune even if a subsystem has
		// already been Deinitialize()'d by the time the world tears down. The bound
		// subsystems are held in the value (as TWeakObjectPtr) so we can still Remove() the
		// delegates when they're still live.
		// If the same UWorld ever re-inits, an existing entry under this key would be
		// overwritten by the Add below, orphaning the earlier bindings (the old subsystems
		// would keep our handlers bound). Unbind any prior entry first, then let the Add
		// overwrite it.
		if (FBoundHandles* Existing = PerWorldHandles.Find(FObjectKey(World)))
		{
			UnbindOne(*Existing);
		}
		PerWorldHandles.Add(FObjectKey(World), MoveTemp(Handles));
	}

	void OnWorldTearDown(UWorld* World)
	{
		if (!World)
		{
			return;
		}

		const FObjectKey Key(World);
		if (FBoundHandles* Handles = PerWorldHandles.Find(Key))
		{
			UnbindOne(*Handles);
			PerWorldHandles.Remove(Key);
		}
	}

	static void UnbindOne(FBoundHandles& Handles)
	{
		if (UMassNetServerSubsystem* ServerSub = Handles.ServerSubsystem.Get())
		{
			ServerSub->OnServerProxyAllocated.Remove(Handles.ServerAllocated);
		}
		if (UMassNetClientSubsystem* ClientSub = Handles.ClientSubsystem.Get())
		{
			ClientSub->OnClientProxyAttached.Remove(Handles.ClientAttached);
			ClientSub->OnClientProxyDetached.Remove(Handles.ClientDetached);
		}
	}

	// Server: a freshly allocated proxy needs Proxy->EntityNetID populated from the entity's
	// FMassNetworkIDFragment (added by UMassNetActorReplicationTrait). The core processor
	// fires this delegate from inside ForEachEntityChunk - read-only fragment access only.
	static void HandleServerProxyAllocated(FMassEntityHandle EntityHandle, UMassNetGenericProxy* Proxy)
	{
		if (!Proxy)
		{
			return;
		}
		UWorld* World = Proxy->GetWorld();
		if (!World)
		{
			return;
		}
		UMassEntitySubsystem* MassSub = World->GetSubsystem<UMassEntitySubsystem>();
		if (!MassSub)
		{
			return;
		}
		const FMassEntityManager& EM = MassSub->GetEntityManager();
		if (const FMassNetworkIDFragment* NetIDFrag = EM.GetFragmentDataPtr<FMassNetworkIDFragment>(EntityHandle))
		{
			if (NetIDFrag->NetID.IsValid())
			{
				Proxy->EntityNetID = NetIDFrag->NetID;
			}
		}
	}

	// Client: bind the freshly-attached client entity to its NetID via UMassNetClientSubsystem.
	// The subsystem routes the bind notification through UMassNetworkSubsystem so
	// UMassAgentSubsystem can pair the entity with the replicated actor's UMassAgentComponent
	// when OnRep_NetID fires. Also writes NetID into the client entity's FMassNetworkIDFragment.
	static void HandleClientProxyAttached(UMassNetGenericProxy* Proxy)
	{
		if (!Proxy || !Proxy->EntityNetID.IsValid() || !Proxy->ClientEntityHandle.IsValid())
		{
			return;
		}
		UWorld* World = Proxy->GetWorld();
		if (!World)
		{
			return;
		}

		UMassNetClientSubsystem* ClientSub = UWorld::GetSubsystem<UMassNetClientSubsystem>(World);
		if (!ClientSub)
		{
			return;
		}

		// Gate registration on the client entity actually carrying FMassNetworkIDFragment.
		// If absent (entity template doesn't include UMassNetActorReplicationTrait), the
		// downstream UMassAgentComponent::OnRep_NetID would never find the entity through the
		// fragment-based lookup. Skip and warn so the trait-config asymmetry surfaces.
		UMassEntitySubsystem* MassSub = World->GetSubsystem<UMassEntitySubsystem>();
		if (!MassSub)
		{
			return;
		}
		FMassEntityManager& EM = MassSub->GetMutableEntityManager();
		FMassNetworkIDFragment* NetIDFrag = EM.GetFragmentDataPtr<FMassNetworkIDFragment>(Proxy->ClientEntityHandle);
		if (!NetIDFrag)
		{
			UE_LOGF(LogMassIrisReplication, Warning
				, "[ActorRepModule] OnClientProxyAttached: Client entity %d has no "
					 "FMassNetworkIDFragment (template lacks UMassNetActorReplicationTrait?). "
					 "Skipping MassIrisReplication NetID registration for NetID=%u - actor binding via "
					 "UMassAgentComponent::OnRep_NetID will not resolve."
				, Proxy->ClientEntityHandle.Index, Proxy->EntityNetID.GetValue());
			return;
		}

		Proxy->BindingGeneration = ClientSub->AllocateNextBindingGeneration();
		NetIDFrag->NetID = Proxy->EntityNetID;

		// Write the binding through the MassIrisReplication client subsystem. UMassNetClientSubsystem fires
		// NotifyEntityBound through the neutral UMassNetworkSubsystem coordinator.
		ClientSub->BindEntityToNetID(Proxy->EntityNetID, Proxy->ClientEntityHandle);

		UE_LOGF(LogMassIrisReplication, Log
			, "[ActorRepModule] OnClientProxyAttached: Bound client entity %d via MassIrisReplication client "
				 "subsystem NetID=%u BindingGen=%d"
			, Proxy->ClientEntityHandle.Index
			, Proxy->EntityNetID.GetValue()
			, Proxy->BindingGeneration);
	}

	// Client: mirror cleanup. Drop the NetID binding in the MassIrisReplication client subsystem so re-relevancy
	// doesn't see a stale entity.
	static void HandleClientProxyDetached(UMassNetGenericProxy* Proxy)
	{
		if (!Proxy || !Proxy->EntityNetID.IsValid())
		{
			return;
		}
		UWorld* World = Proxy->GetWorld();
		UMassNetClientSubsystem* ClientSub = World ? UWorld::GetSubsystem<UMassNetClientSubsystem>(World) : nullptr;
		if (!ClientSub)
		{
			return;
		}
		// Pass the proxy's ClientEntityHandle so UnbindNetID can gate against a delayed detach
		// for an earlier proxy clobbering a re-bind to a fresh entity with the same NetID.
		ClientSub->UnbindNetID(Proxy->EntityNetID, Proxy->ClientEntityHandle);
		UE_LOGF(LogMassIrisReplication, Log
			, "[ActorRepModule] OnClientProxyDetached: Unbound NetID=%u BindingGen=%d"
			, Proxy->EntityNetID.GetValue(), Proxy->BindingGeneration);
	}

	FDelegateHandle PostWorldInitHandle;
	FDelegateHandle WorldTearDownHandle;
	TMap<FObjectKey, FBoundHandles> PerWorldHandles;
};

IMPLEMENT_MODULE(FMassIrisRepresentationReplicationModule, MassIrisRepresentationReplication)
