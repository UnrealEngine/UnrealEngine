// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/EntityElementTypes.h"
#include "Mass/ExternalSubsystemTraits.h"
#include "UAF/UAFTaskQueueNode.h"
#include "UObject/StructOpsTypeTraits.h"

#include "EntitySkeletonModifierTaskQueueFragment.generated.h"

namespace UE::UAF
{
	struct FUAFTaskQueue;
}

// Fragment holding a shared UAF task queue reference 
USTRUCT()
struct FEntitySkeletonModifierTaskQueueFragment : public FMassFragment
{
	GENERATED_BODY()

	FEntitySkeletonModifierTaskQueueFragment()
		: Queue(MakeShared<UE::UAF::FUAFTaskQueue>())
	{}

	void QueueTask(UE::UAF::FUAFTaskQueue::FTask&& InTaskType)
	{
		Queue->QueueTask(MoveTemp(InTaskType));
	}

	TSharedRef<UE::UAF::FUAFTaskQueue> GetQueue() const
	{
		return Queue;
	}

private:
	TSharedRef<UE::UAF::FUAFTaskQueue> Queue;
};

template<>
struct TStructOpsTypeTraits<FEntitySkeletonModifierTaskQueueFragment> : public TStructOpsTypeTraitsBase2<FEntitySkeletonModifierTaskQueueFragment>
{
	enum
	{
		WithCopy = false
	};
};

template<>
struct TMassFragmentTraits<FEntitySkeletonModifierTaskQueueFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};
