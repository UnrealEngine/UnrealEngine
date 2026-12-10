// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Queue.h"
#include "VerseVM/VVMCoroutine.h"

/** Maintains a queue of refcounted Verse calls that are pending execution on a future tick. */
class FTickQueue
{
public:
	~FTickQueue()
	{
		Empty();
	}

    void Enqueue(TVerseCall<void>&& Call)
    {
        Call.AddRef();
        Queue.Enqueue(MoveTemp(Call));
    }

    bool Dequeue(TVerseCall<void>& Call)
    {
        if (Queue.Dequeue(Call))
        {
            Call.ReleaseRef();
            return true;
        }
        return false;
    }

    void Empty()
    {
        TVerseCall<void> Call;
        while (Queue.Dequeue(Call))
        {
            Call.ReleaseRef();
        }
    }

private:
    TQueue<TVerseCall<void>, EQueueMode::SingleThreaded> Queue;
};
