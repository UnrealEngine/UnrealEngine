// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncPreloadStallSimulator.h"

#include "AsyncPreloadStallSimulatorInternal.h"

#if WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG

#include "Component.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Entity.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::SceneGraphUtil::Private
{
	static bool bForceAsyncPreloadStall = false;
	static void OnForceAsyncPreloadStallChanged(IConsoleVariable* Variable)
	{
		if (!Variable->GetBool())
		{
			verse::FAsyncPreloadStallSimulator::RemoveAllStalledEntities();
		}
	}

	static FAutoConsoleVariableRef CVarForceAsyncPreloadStall(
		TEXT("Entity.Net.AsyncLoading.ForceStall"),
		bForceAsyncPreloadStall,
		TEXT("Hold the completion of replication_component asset preloads for the entities and component classes registered in verse::FAsyncPreloadStallSimulator until they are explicitly released. The assets are still async loaded normally, simulating a long loading delay. Clearing the cvar removes all registrations and fires the held completions."),
		FConsoleVariableDelegate::CreateStatic(&OnForceAsyncPreloadStallChanged));

	/** One preload request whose completion is held by FAsyncPreloadStallSimulator. */
	struct FStalledPreloadRequest
	{
		TWeakObjectPtr<verse::entity> Entity;

		/** Classes of the components in the stalled discovery batch. Empty for a whole-entity preload. */
		TArray<TWeakObjectPtr<UClass>> BatchComponentClasses;

		verse::Assets::FPreloadAssetsAsyncDelegate Callback;

		/** Set when the real async load finished while the completion was held. */
		TOptional<EAsyncLoadingResult::Type> CompletedResult;

		bool bReleased = false;
	};

	static TSet<TWeakObjectPtr<verse::entity>> StalledPreloadEntities;
	static TMap<TWeakObjectPtr<verse::entity>, TArray<TWeakObjectPtr<UClass>>> StalledPreloadComponentClasses;
	static TArray<TSharedPtr<FStalledPreloadRequest>> PendingStalledPreloadRequests;

	/** True when a currently registered stall still applies to the request. ExcludedClass pretends that one class registration is absent. */
	static bool IsRequestStillHeld(const FStalledPreloadRequest& Request, bool bIgnoreEntityStall, const UClass* ExcludedClass)
	{
		verse::entity* RequestEntity = Request.Entity.Get();
		if (!RequestEntity)
		{
			return false;
		}

		if (!bIgnoreEntityStall && verse::FAsyncPreloadStallSimulator::IsEntityStalled(RequestEntity))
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
				if (StalledClass && StalledClass != ExcludedClass && BatchClass->IsChildOf(StalledClass))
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
	static void ReleaseStalledPreloadRequests(const verse::entity* EntityFilter, bool bIgnoreEntityStall, const UClass* ExcludedClass)
	{
		TArray<TSharedPtr<FStalledPreloadRequest>> RequestsToFinish;

		for (const TSharedPtr<FStalledPreloadRequest>& Request : PendingStalledPreloadRequests)
		{
			if (EntityFilter && Request->Entity != EntityFilter)
			{
				continue;
			}

			if (IsRequestStillHeld(*Request, bIgnoreEntityStall, ExcludedClass))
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

void verse::FAsyncPreloadStallSimulator::AddStalledEntity(entity* Entity)
{
	StalledPreloadEntities.Add(Entity);
}

void verse::FAsyncPreloadStallSimulator::AddStalledComponentClass(entity* Entity, UClass* ComponentClass)
{
	StalledPreloadComponentClasses.FindOrAdd(Entity).AddUnique(ComponentClass);
}

void verse::FAsyncPreloadStallSimulator::RemoveStalledEntity(entity* Entity)
{
	StalledPreloadEntities.Remove(Entity);
	ReleaseStalledPreloadRequests(Entity, /*bIgnoreEntityStall*/ false, /*ExcludedClass*/ nullptr);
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

	ReleaseStalledPreloadRequests(Entity, /*bIgnoreEntityStall*/ false, /*ExcludedClass*/ nullptr);
}

void verse::FAsyncPreloadStallSimulator::RemoveAllStalledEntities()
{
	StalledPreloadEntities.Empty();
	StalledPreloadComponentClasses.Empty();
	ReleaseStalledPreloadRequests(nullptr, /*bIgnoreEntityStall*/ false, /*ExcludedClass*/ nullptr);
}

bool verse::FAsyncPreloadStallSimulator::IsEntityStalled(const entity* Entity)
{
	return StalledPreloadEntities.Contains(Entity);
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

void verse::FAsyncPreloadStallSimulator::ReleaseStalledEntity(entity* Entity)
{
	ReleaseStalledPreloadRequests(Entity, /*bIgnoreEntityStall*/ true, /*ExcludedClass*/ nullptr);
}

void verse::FAsyncPreloadStallSimulator::ReleaseStalledComponentClass(entity* Entity, UClass* ComponentClass)
{
	ReleaseStalledPreloadRequests(Entity, /*bIgnoreEntityStall*/ false, /*ExcludedClass*/ ComponentClass);
}

#endif // WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG
