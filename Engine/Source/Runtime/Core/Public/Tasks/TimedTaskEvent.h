// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/MonotonicTime.h"
#include "Misc/NotNull.h"
#include "Tasks/Task.h"

namespace UE::Tasks::Private
{

CORE_API void ScheduleTimedTaskEvent(TNotNull<FTaskBase*> Event, FMonotonicTimePoint Deadline);
CORE_API void ShutDownTimedTaskEvents();

} // UE::Tasks::Private

namespace UE::Tasks
{

/**
 * A task event that completes on its own once a point in time is reached, which makes time usable as a task
 * prerequisite. Use it to delay task execution without blocking a worker thread.
 *
 *     FTimedTaskEvent Delay(UE_SOURCE_LOCATION, FMonotonicTimeSpan::FromMilliseconds(250));
 *     Launch(UE_SOURCE_LOCATION, [] { DoLater(); }, Prerequisites(Delay));
 *
 * The deadline or delay define the earliest point that the event will be triggered under normal circumstances.
 * Scheduling subsequents is performed by a dedicated thread and exact timing depends on OS scheduling decisions
 * and the availability of worker threads to execute the subsequents.
 *
 * The event keeps itself alive until it fires. It is safe to drop the handle immediately after construction.
 *
 * All pending events are triggered during task system shutdown regardless of their deadline.
 */
class FTimedTaskEvent : public Private::FTaskHandle
{
public:
	/** Creates an event that completes once the deadline is reached, or immediately if it has already passed. */
	explicit FTimedTaskEvent(const TCHAR* DebugName, FMonotonicTimePoint InDeadline)
		: Private::FTaskHandle(Private::FTaskEventBase::Create(DebugName))
		, Deadline(InDeadline)
	{
		Private::ScheduleTimedTaskEvent(Pimpl.GetReference(), Deadline);
	}

	/** Creates an event that completes once the delay has elapsed, or immediately if it is not positive. */
	explicit FTimedTaskEvent(const TCHAR* DebugName, FMonotonicTimeSpan Delay)
		: FTimedTaskEvent(DebugName, FMonotonicTimePoint::Now() + Delay)
	{
	}

	/** Point in time at which the event completes on its own. */
	FMonotonicTimePoint GetDeadline() const
	{
		return Deadline;
	}

	/** Completes the event ahead of its deadline. Can be called multiple times and after the deadline elapsed. */
	void Trigger()
	{
		if (!IsCompleted())
		{
			Pimpl->Trigger(sizeof(*Pimpl));
		}
	}

private:
	FMonotonicTimePoint Deadline;
};

} // UE::Tasks
