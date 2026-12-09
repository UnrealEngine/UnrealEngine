// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AsyncPreloadStallSimulator.h"

#include "AsyncPreloadStallSimulatorInternal.h"

#if WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG

#include "Component.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Entity.h"
#include "EntityReplicationUtil.h"
#include "Misc/Optional.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::SceneGraphUtil::Private
{
	static bool bForceAsyncPreloadStall = false;

	/** One preload request whose completion is held by FAsyncPreloadStallSimulator. */
	struct FStalledPreloadRequest
	{
		TWeakObjectPtr<verse::entity> Entity;

		/**
		 * The entity's replicated handle, captured when the request was queued.
		 * Detaching the entity from replication clears its handle, so resolving it again at release time would no longer match the registration.
		 */
		UE::Net::FNetRefHandle EntityHandle;

		/** Classes of the components in the stalled discovery batch. Empty for a whole-entity preload. */
		TArray<TWeakObjectPtr<UClass>> BatchComponentClasses;

		verse::Assets::FPreloadAssetsAsyncDelegate Callback;

		/** Set when the real async load finished while the completion was held. */
		TOptional<EAsyncLoadingResult::Type> CompletedResult;

		bool bReleased = false;
	};

	static TSet<UE::Net::FNetRefHandle> StalledPreloadEntityHandles;
	static TMap<TWeakObjectPtr<verse::entity>, TArray<TWeakObjectPtr<UClass>>> StalledPreloadComponentClasses;
	static TArray<TSharedPtr<FStalledPreloadRequest>> PendingStalledPreloadRequests;

	/** True when a currently registered stall still applies to the request. The Excluded* parameters pretend that one registration is absent. */
	static bool IsRequestStillHeld(const FStalledPreloadRequest& Request, UE::Net::FNetRefHandle ExcludedEntityHandle, const UClass* ExcludedComponentClass)
	{
		verse::entity* RequestEntity = Request.Entity.Get();
		if (!RequestEntity)
		{
			return false;
		}

		if (Request.EntityHandle.IsValid() && Request.EntityHandle != ExcludedEntityHandle && StalledPreloadEntityHandles.Contains(Request.EntityHandle))
		{
			return true;
		}

		const TArray<TWeakObjectPtr<UClass>>* StalledClasses = StalledPreloadComponentClasses.Find(RequestEntity);
		if (!StalledClasses)
		{
			return false;
		}

		for (const TWeakObjectPtr<UClass>& BatchClassWeak : Request.BatchComponentClasses)
		{
			const UClass* BatchClass = BatchClassWeak.Get();
			if (!BatchClass)
			{
				continue;
			}

			for (const TWeakObjectPtr<UClass>& StalledClassWeak : *StalledClasses)
			{
				const UClass* StalledClass = StalledClassWeak.Get();
				if (StalledClass && StalledClass != ExcludedComponentClass && BatchClass->IsChildOf(StalledClass))
				{
					return true;
				}
			}
		}

		return false;
	}

	/**
	 * Fire the held completions of the entity's requests (all entities when null) that no stall registration covers anymore,
	 * evaluated against the current registries with the given exclusions; completions still in flight pass through when their load finishes.
	 */
	static void ReleaseStalledPreloadRequests(const verse::entity* EntityFilter, UE::Net::FNetRefHandle ExcludedEntityHandle, const UClass* ExcludedComponentClass)
	{
		TArray<TSharedPtr<FStalledPreloadRequest>> RequestsToFinish;

		for (const TSharedPtr<FStalledPreloadRequest>& Request : PendingStalledPreloadRequests)
		{
			if (EntityFilter && Request->Entity != EntityFilter)
			{
				continue;
			}

			if (IsRequestStillHeld(*Request, ExcludedEntityHandle, ExcludedComponentClass))
			{
				continue;
			}

			Request->bReleased = true;
			if (Request->CompletedResult.IsSet())
			{
				RequestsToFinish.Add(Request);
			}
		}

		// Remove before executing: a callback can re-enter and queue new stalled requests.
		PendingStalledPreloadRequests.RemoveAll([](const TSharedPtr<FStalledPreloadRequest>& Request)
		{
			return Request->bReleased && Request->CompletedResult.IsSet();
		});

		for (const TSharedPtr<FStalledPreloadRequest>& Request : RequestsToFinish)
		{
			Request->Callback.ExecuteIfBound(Request->CompletedResult.GetValue());

			// One-shot: a real load completion landing after this synthetic release must not fire the callback a second time.
			Request->Callback.Unbind();
		}
	}

	/** Register the held request and return the completion delegate to pass to the real preload, which parks the result until the request is released. */
	static verse::Assets::FPreloadAssetsAsyncDelegate QueueStalledPreloadRequest(TSharedPtr<FStalledPreloadRequest> Request)
	{
		PendingStalledPreloadRequests.Add(Request);

		return verse::Assets::FPreloadAssetsAsyncDelegate::CreateLambda([Request](const EAsyncLoadingResult::Type InResult)
		{
			if (Request->bReleased)
			{
				PendingStalledPreloadRequests.Remove(Request);
				Request->Callback.ExecuteIfBound(InResult);
				Request->Callback.Unbind();
			}
			else
			{
				// Overwriting a parked synthetic success keeps the real result when the load lands before the release.
				Request->CompletedResult = InResult;
			}
		});
	}

	bool ShouldStallPreload(const verse::entity* Entity)
	{
		return bForceAsyncPreloadStall && verse::FAsyncPreloadStallSimulator::IsEntityStalled(Entity);
	}

	bool ShouldStallPreload(const verse::entity* Entity, TArrayView<const TNotNull<verse::component*>> BatchComponents)
	{
		if (!bForceAsyncPreloadStall)
		{
			return false;
		}

		if (verse::FAsyncPreloadStallSimulator::IsEntityStalled(Entity))
		{
			return true;
		}

		for (verse::component* Component : BatchComponents)
		{
			if (verse::FAsyncPreloadStallSimulator::IsComponentClassStalled(Entity, Component->GetClass()))
			{
				return true;
			}
		}

		return false;
	}

	void RunStalledPreload(verse::entity* Entity, TArrayView<const TNotNull<verse::component*>> BatchComponents, const verse::Assets::FPreloadAssetsAsyncDelegate& FinishedLoadingCallback, TFunctionRef<bool(const verse::Assets::FPreloadAssetsAsyncDelegate&)> StartPreload)
	{
		TSharedPtr<FStalledPreloadRequest> Request = MakeShared<FStalledPreloadRequest>();
		Request->Entity = Entity;
		Request->EntityHandle = verse::FAsyncPreloadStallSimulator::GetEntityNetRefHandle(Entity);
		Request->Callback = FinishedLoadingCallback;
		for (verse::component* Component : BatchComponents)
		{
			Request->BatchComponentClasses.Add(Component->GetClass());
		}

		// With no load started, park a success so releasing the request still fires the callback.
		if (!StartPreload(QueueStalledPreloadRequest(Request)) && !Request->CompletedResult.IsSet())
		{
			Request->CompletedResult = EAsyncLoadingResult::Succeeded;
		}
	}
} // end namespace UE::SceneGraphUtil::Private

using namespace UE::SceneGraphUtil::Private;

void verse::FAsyncPreloadStallSimulator::SetForceStall(bool bEnabled)
{
	if (bForceAsyncPreloadStall == bEnabled)
	{
		return;
	}

	bForceAsyncPreloadStall = bEnabled;

	if (!bEnabled)
	{
		RemoveAllStalledEntities();
	}
}

bool verse::FAsyncPreloadStallSimulator::IsForceStallEnabled()
{
	return bForceAsyncPreloadStall;
}

verse::FScopedAsyncPreloadStall::FScopedAsyncPreloadStall()
{
	FAsyncPreloadStallSimulator::SetForceStall(true);
}

verse::FScopedAsyncPreloadStall::~FScopedAsyncPreloadStall()
{
	FAsyncPreloadStallSimulator::SetForceStall(false);
}

UE::Net::FNetRefHandle verse::FAsyncPreloadStallSimulator::GetEntityNetRefHandle(const entity* Entity)
{
	using namespace UE::Net;

	if (!Entity)
	{
		return FNetRefHandle::GetInvalid();
	}

	// entity::GetWorld only answers once the entity is in a scene, which a preloading entity is not.
	const UWorld* World = EntityReplicationUtil::GetAnyWorld(const_cast<entity*>(Entity));

	UEngineReplicationBridge* Bridge = FReplicationSystemUtil::GetEngineReplicationBridge(World);

	return Bridge ? Bridge->GetReplicatedRefHandle(Entity) : FNetRefHandle::GetInvalid();
}

void verse::FAsyncPreloadStallSimulator::AddStalledEntity(UE::Net::FNetRefHandle EntityHandle)
{
	if (ensureMsgf(EntityHandle.IsValid(), TEXT("FAsyncPreloadStallSimulator::AddStalledEntity was given an invalid handle. Register the entity once it started replicating.")))
	{
		StalledPreloadEntityHandles.Add(EntityHandle);
	}
}

void verse::FAsyncPreloadStallSimulator::AddStalledComponentClass(entity* Entity, UClass* ComponentClass)
{
	StalledPreloadComponentClasses.FindOrAdd(Entity).AddUnique(ComponentClass);
}

void verse::FAsyncPreloadStallSimulator::RemoveStalledEntity(UE::Net::FNetRefHandle EntityHandle)
{
	StalledPreloadEntityHandles.Remove(EntityHandle);
	ReleaseStalledPreloadRequests(nullptr, UE::Net::FNetRefHandle::GetInvalid(), /*ExcludedComponentClass*/ nullptr);
}

void verse::FAsyncPreloadStallSimulator::RemoveStalledComponentClass(entity* Entity, UClass* ComponentClass)
{
	if (TArray<TWeakObjectPtr<UClass>>* StalledClasses = StalledPreloadComponentClasses.Find(Entity))
	{
		StalledClasses->Remove(ComponentClass);
		if (StalledClasses->IsEmpty())
		{
			StalledPreloadComponentClasses.Remove(Entity);
		}
	}

	ReleaseStalledPreloadRequests(Entity, UE::Net::FNetRefHandle::GetInvalid(), /*ExcludedComponentClass*/ nullptr);
}

void verse::FAsyncPreloadStallSimulator::RemoveAllStalledEntities()
{
	StalledPreloadEntityHandles.Empty();
	StalledPreloadComponentClasses.Empty();
	ReleaseStalledPreloadRequests(nullptr, UE::Net::FNetRefHandle::GetInvalid(), /*ExcludedComponentClass*/ nullptr);
}

bool verse::FAsyncPreloadStallSimulator::IsEntityStalled(const entity* Entity)
{
	if (StalledPreloadEntityHandles.IsEmpty())
	{
		return false;
	}

	const UE::Net::FNetRefHandle EntityHandle = GetEntityNetRefHandle(Entity);
	return EntityHandle.IsValid() && StalledPreloadEntityHandles.Contains(EntityHandle);
}

bool verse::FAsyncPreloadStallSimulator::IsComponentClassStalled(const entity* Entity, const UClass* ComponentClass)
{
	const TArray<TWeakObjectPtr<UClass>>* StalledClasses = StalledPreloadComponentClasses.Find(Entity);
	if (!StalledClasses || !ComponentClass)
	{
		return false;
	}

	for (const TWeakObjectPtr<UClass>& StalledClass : *StalledClasses)
	{
		const UClass* ResolvedClass = StalledClass.Get();
		if (ResolvedClass && ComponentClass->IsChildOf(ResolvedClass))
		{
			return true;
		}
	}

	return false;
}

void verse::FAsyncPreloadStallSimulator::ReleaseStalledEntity(UE::Net::FNetRefHandle EntityHandle)
{
	ReleaseStalledPreloadRequests(nullptr, /*ExcludedEntityHandle*/ EntityHandle, /*ExcludedComponentClass*/ nullptr);
}

void verse::FAsyncPreloadStallSimulator::ReleaseStalledComponentClass(entity* Entity, UClass* ComponentClass)
{
	ReleaseStalledPreloadRequests(Entity, UE::Net::FNetRefHandle::GetInvalid(), /*ExcludedComponentClass*/ ComponentClass);
}

#endif // WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG
