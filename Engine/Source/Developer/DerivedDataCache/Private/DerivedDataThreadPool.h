// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "DerivedDataCacheStore.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "Templates/FunctionFwd.h"
#include "Templates/UnrealTemplate.h"

namespace UE::DerivedData::Private
{

// Implemented in DerivedDataCacheModule.cpp

/**
 * Creates the cache thread pool used by LaunchTaskInCacheThreadPool, if it has not been created.
 *
 * The thread pool is created on demand to avoid the cost of its threads in sessions that use no
 * cache store that needs it. Cache stores that launch requests or tasks in the cache thread pool
 * must call this from their constructor. Tasks execute inline on the calling thread when no pool
 * exists, which means that omitting this call turns asynchronous requests into synchronous ones.
 */
void CreateCacheThreadPoolOnce();

void LaunchTaskInCacheThreadPool(IRequestOwner& Owner, TUniqueFunction<void ()>&& TaskBody);

template <typename RequestType, typename OnCompleteType, typename ExecuteType>
inline void LaunchRequestsInCacheThreadPool(
	TConstArrayView<RequestType> Requests,
	IRequestOwner& Owner,
	OnCompleteType&& OnComplete,
	ExecuteType&& Execute)
{
	if (Owner.GetPriority() == EPriority::Blocking)
	{
		Execute(Requests, Owner, MoveTemp(OnComplete));
		return;
	}
	LaunchTaskInCacheThreadPool(Owner,
		[&Owner, Requests = TArray<RequestType>(Requests), OnComplete = MoveTemp(OnComplete), Execute = Forward<ExecuteType>(Execute)]() mutable
		{
			if (Owner.IsCanceled())
			{
				CompleteWithStatus(MakeArrayView(Requests), MoveTemp(OnComplete), EStatus::Canceled);
				return;
			}
			Execute(MakeArrayView(Requests), Owner, MoveTemp(OnComplete));
		});
}

} // UE::DerivedData::Private
