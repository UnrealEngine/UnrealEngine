// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "IO/IoAllocators.h"
#include "IO/IoContainers.h"
#include "IO/IoChunkEncoding.h"
#include "Tasks/Task.h"

#include <atomic>

namespace UE
{

class FIoDispatcherChunkBlockDecoder
	: public IIoChunkBlockDecoder
{
	struct FQueueEntry
		: public TIntrusiveListElement<FQueueEntry>
	{
		FQueueEntry(FIoChunkBlockDecodeRequest&& InRequest)
			: Request(MoveTemp(InRequest))
		{ }

		FIoChunkBlockDecodeRequest	Request;
		FQueueEntry*				Next = nullptr;
	};

	using FQueueEntryAllocator	= TSingleThreadedSlabAllocator<FQueueEntry, 512>;
	using FQueue				= TIntrusiveList<FQueueEntry>;

public:
								FIoDispatcherChunkBlockDecoder() = default;
	virtual						~FIoDispatcherChunkBlockDecoder() = default;

	// IIoChunkBlockDecoder
	virtual void				Enqueue(FIoChunkBlockDecodeRequest&& DecodeRequest) override;
	virtual bool				TryExecuteDecodeRequest() override;

	void						Initialize(int32 MaxWorkerCount, int32 MaxConsecutiveDecodeJobs, UE::Tasks::ETaskPriority TaskPriority);
	void						ExecuteDecodeRequestsWhileOversubscribed();
	bool						WaitForIdle(double TimeoutSeconds);

private:
	bool						IsOversubscribed() const;
	bool						TryDequeueDecodeRequest(FIoChunkBlockDecodeRequest& OutDecodeRequest);
	static void					ProcessDecodeRequest(FIoChunkBlockDecodeRequest&& DecodeRequest);
	void						LaunchWorker();
	void						RunWorker();
	void						ReleaseWorker();

	FQueueEntryAllocator		QueueEntryAllocator;
	FQueue						QueueEntries;
	int32						ActiveWorkerCount = 0;
	int32						MaxWorkerCount = 0;
	int32						MaxConsecutiveDecodeJobs = 0;
	std::atomic<int32>			RunningTaskCount{0};
	UE::FMutex					Mutex;
	UE::Tasks::ETaskPriority	TaskPriority = UE::Tasks::ETaskPriority::BackgroundNormal;
	bool						bShuttingDown = false;
};

} // namespace UE
